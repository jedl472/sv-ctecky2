# Edit following two lines to set component requirements (see docs)
set(COMPONENT_REQUIRES esp_wifi nvs_flash esp_event esp_netif esp_timer esp_http_client mbedtls)
set(COMPONENT_PRIV_REQUIRES )

set(COMPONENT_SRCS "main.c" "events.c" "input.c" "lcd.c" "ui.c" "ui_draw.c" "ui_assets.c" "nfc.c" "wifi.c" "http_json.c" "api.c")
set(COMPONENT_ADD_INCLUDEDIRS "." "include")

register_component()
