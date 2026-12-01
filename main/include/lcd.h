/*
 * Zde se inicializuje u8g2 a HAL.
 * Samotné vykreslování řeší pouze ui_draw.c přes lcd_handle().
 */

#ifndef LCD_H
#define LCD_H

#include "u8g2_esp32_hal.h"

#define PIN_LCD_CLK  18
#define PIN_LCD_MOSI 23
#define PIN_LCD_CS   5

void lcd_setup(void);
u8g2_t *lcd_handle(void);

#endif
