#include "lcd.h"

#include <esp_log.h>

static const char *TAG = "lcd";

static u8g2_t s_lcd;

u8g2_t *lcd_handle(void) {
    return &s_lcd;
}

void lcd_setup(void) {
    u8g2_esp32_hal_t u8g2_esp32_hal = U8G2_ESP32_HAL_DEFAULT;
    u8g2_esp32_hal.bus.spi.clk  = PIN_LCD_CLK;
    u8g2_esp32_hal.bus.spi.mosi = PIN_LCD_MOSI;
    u8g2_esp32_hal.bus.spi.cs   = PIN_LCD_CS;
    u8g2_esp32_hal.dc           = GPIO_NUM_NC;
    u8g2_esp32_hal.reset        = GPIO_NUM_NC;
    u8g2_esp32_hal_init(u8g2_esp32_hal);

    u8g2_Setup_st7920_s_128x64_f(
        &s_lcd,
        U8G2_R0,
        u8x8_byte_esp32_sw_spi,
        u8g2_esp32_gpio_and_delay_cb);

    u8g2_InitDisplay(&s_lcd);
    u8g2_SetPowerSave(&s_lcd, 0);
    u8g2_ClearBuffer(&s_lcd);
    u8g2_SendBuffer(&s_lcd);

    ESP_LOGI(TAG, "lcd setup finished");
}
