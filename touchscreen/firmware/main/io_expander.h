#pragma once
#include <stdint.h>
#include "driver/i2c_master.h"

// I2C address 0x24. Register map from Waveshare's 7B ESP-IDF examples (io_extension.c).
#define EXIO_TP_RST   1
#define EXIO_BL_EN    2
#define EXIO_LCD_RST  3
#define EXIO_SD_CS    4
#define EXIO_USB_CAN  5   // USB_SEL: low = native USB to the "USB" Type-C port, high = CAN
#define EXIO_LCD_VDD  6

// Thread-safe.

esp_err_t io_expander_init(i2c_master_bus_handle_t bus);
esp_err_t io_expander_write(uint8_t pin, uint8_t level);
esp_err_t io_expander_set_backlight(uint8_t pct);
// Raw 10 bits; see board_battery_volts().
esp_err_t io_expander_read_adc(uint16_t *out);

// If our output pins differ from io_expander_expected(), the expander has lost its configuration.
esp_err_t io_expander_read_pins(uint8_t *out);
uint8_t io_expander_expected(void);
esp_err_t io_expander_reassert(void);
