#include "nfc.h"
#include "events.h"

#include <inttypes.h>
#include <driver/gpio.h>
#include <esp_rom_sys.h>

static const char *TAG = "nfc";

pn532_io_t pn532_io;
esp_err_t err;

static void i2c_bus_recover(gpio_num_t sda, gpio_num_t scl) {
  gpio_reset_pin(sda);
  gpio_reset_pin(scl);

  gpio_config_t io_conf = {
      .pin_bit_mask = (1ULL << sda) | (1ULL << scl),
      .mode = GPIO_MODE_INPUT_OUTPUT_OD,
      .pull_up_en = GPIO_PULLUP_ENABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  gpio_config(&io_conf);

  // Release both lines and check if a slave is holding SDA low
  gpio_set_level(sda, 1);
  gpio_set_level(scl, 1);
  esp_rom_delay_us(10);

  if (gpio_get_level(sda) == 0) {
    ESP_LOGW(TAG, "I2C SDA stuck low, clocking SCL to recover bus");
    for (int i = 0; i < 16 && gpio_get_level(sda) == 0; i++) {
      gpio_set_level(scl, 0);
      esp_rom_delay_us(10);
      gpio_set_level(scl, 1);
      esp_rom_delay_us(10);
    }
    if (gpio_get_level(sda) == 0) {
      ESP_LOGE(TAG, "I2C SDA still low after bus recovery");
    }
  }

  // Send a STOP condition (SDA low -> high while SCL is high)
  gpio_set_level(scl, 0);
  esp_rom_delay_us(10);
  gpio_set_level(sda, 0);
  esp_rom_delay_us(10);
  gpio_set_level(scl, 1);
  esp_rom_delay_us(10);
  gpio_set_level(sda, 1);
  esp_rom_delay_us(10);

  gpio_reset_pin(sda);
  gpio_reset_pin(scl);
}

static void nfc_init_with_recovery(void) {
  uint32_t version_data = 0;

  while (1) {
    i2c_bus_recover(NFC_SDA_PIN, NFC_SCL_PIN);

    err = pn532_init(&pn532_io);
    if (err != ESP_OK) {
      ESP_LOGW(TAG, "failed to initialize PN532 (%s), retrying...", esp_err_to_name(err));
      pn532_release(&pn532_io);
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }

    err = pn532_get_firmware_version(&pn532_io, &version_data);
    if (err != ESP_OK) {
      ESP_LOGW(TAG, "failed to fetch PN53x firmware version (%s), retrying...", esp_err_to_name(err));
      pn532_reset(&pn532_io);
      pn532_release(&pn532_io);
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }

    ESP_LOGI(TAG, "PN532 initialized, firmware version: 0x%08" PRIx32, version_data);
    break;
  }
}


void nfc_control_task(void *args) {
  ESP_LOGI(TAG, "waiting for a tag");

  nfc_event_t nfc_event;
  int consecutive_errors = 0;

  while (1) {
    err = pn532_read_passive_target_id(&pn532_io, PN532_BRTY_ISO14443A_106KBPS, nfc_event.uid, &(nfc_event.uid_len), 0);

    if (ESP_OK == err)
    {
      consecutive_errors = 0;
      // Display some basic information about the card
      ESP_LOGI(TAG, "tag found with UID Length: %d bytes", nfc_event.uid_len);
      ESP_LOGI(TAG, "UID value:");
      ESP_LOG_BUFFER_HEX_LEVEL(TAG, nfc_event.uid, nfc_event.uid_len, ESP_LOG_INFO);
      

      app_event_t app_ev = {
        .type = EVT_NFC_TAG,
        .data.nfc = nfc_event,
      };
      events_post(&app_ev);


      err = pn532_in_list_passive_target(&pn532_io);
      if (err != ESP_OK) {
        ESP_LOGI(TAG, "Failed to inList passive target");
        continue;
      }

      NTAG2XX_MODEL ntag_model = NTAG2XX_UNKNOWN;
      err = ntag2xx_get_model(&pn532_io, &ntag_model);
      if (err != ESP_OK)
        continue;

      int page_max;
      switch (ntag_model) {
        case NTAG2XX_NTAG213:
          page_max = 45;
          ESP_LOGI(TAG, "found NTAG213 target (or maybe NTAG203)");
          break;

        case NTAG2XX_NTAG215:
          page_max = 135;
          ESP_LOGI(TAG, "found NTAG215 target");
          break;

        case NTAG2XX_NTAG216:
          page_max = 231;
          ESP_LOGI(TAG, "found NTAG216 target");
          break;

        default:
          ESP_LOGI(TAG, "Found unknown NTAG target!");
          continue;
      }

      for(int page=0; page < page_max; page+=4) {
        uint8_t buf[16];
        err = ntag2xx_read_page(&pn532_io, page, buf, 16);
        if (err == ESP_OK) {
          ESP_LOG_BUFFER_HEXDUMP(TAG, buf, 16, ESP_LOG_INFO);
        }
        else {
          ESP_LOGI(TAG, "Failed to read page %d", page);
          break;
        }
      }
      vTaskDelay(1000 / portTICK_PERIOD_MS);
    } else {
      consecutive_errors++;
      ESP_LOGW(TAG, "pn532_read_passive_target_id failed (%s), error count=%d", esp_err_to_name(err), consecutive_errors);
      vTaskDelay(pdMS_TO_TICKS(200));
      if (consecutive_errors >= 5) {
        ESP_LOGW(TAG, "re-initializing PN532 after repeated I2C errors");
        pn532_release(&pn532_io);
        nfc_init_with_recovery();
        consecutive_errors = 0;
      }
    }

  }
}

void nfc_setup(void) {
  ESP_LOGI(TAG, "init PN532 in I2C mode");

  vTaskDelay(1000 / portTICK_PERIOD_MS); // TODO presunout do mainu

  ESP_ERROR_CHECK(pn532_new_driver_i2c(NFC_SDA_PIN, NFC_SCL_PIN, NFC_RESET_PIN, NFC_IRQ_PIN, 0, &pn532_io));

  nfc_init_with_recovery();

  xTaskCreate(nfc_control_task, "nfc_control_task", 4096, NULL, 1, NULL);
}
