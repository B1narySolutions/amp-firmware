#pragma once
// Every ESP32-S3 pin the firmware assigns on the Waveshare ESP32-S3-Touch-LCD-7B, except the Seed
// link's UART pins, which are menuconfig options (SEED_LINK_TX_GPIO and SEED_LINK_RX_GPIO in
// Kconfig.projbuild). The IO expander's pins (touch reset, backlight, SD chip select, ...) are in
// io_expander.h.
#include "driver/gpio.h"

// The shared I2C bus: GT911 touch, IO expander and the H1 "I2C" header.
#define PIN_I2C_SDA   GPIO_NUM_8
#define PIN_I2C_SCL   GPIO_NUM_9
#define PIN_TP_INT    GPIO_NUM_4

// RGB panel: sync and clock, then the RGB565 data lines, lowest bit first.
#define PIN_HSYNC     GPIO_NUM_46
#define PIN_VSYNC     GPIO_NUM_3
#define PIN_DE        GPIO_NUM_5
#define PIN_PCLK      GPIO_NUM_7
#define PINS_LCD_BLUE   14, 38, 18, 17, 10     // D0-D4
#define PINS_LCD_GREEN  39, 0, 45, 48, 47, 21  // D5-D10
#define PINS_LCD_RED    1, 2, 42, 41, 40       // D11-D15

// microSD over SPI.
#define PIN_SD_MOSI   GPIO_NUM_11
#define PIN_SD_SCK    GPIO_NUM_12
#define PIN_SD_MISO   GPIO_NUM_13

// J8 "GPIO" header, the only spare pin on the board: a volume pot or the encoders' INT line.
#define PIN_KNOB      GPIO_NUM_6
