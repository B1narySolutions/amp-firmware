#pragma once
// The Seed link's UART pins are menuconfig options (Kconfig.projbuild),
// and the IO expander's pins are in io_expander.h.
#include "driver/gpio.h"

#define PIN_I2C_SDA   GPIO_NUM_8
#define PIN_I2C_SCL   GPIO_NUM_9
#define PIN_TP_INT    GPIO_NUM_4

// The data lines are RGB565, lowest bit first.
#define PIN_HSYNC     GPIO_NUM_46
#define PIN_VSYNC     GPIO_NUM_3
#define PIN_DE        GPIO_NUM_5
#define PIN_PCLK      GPIO_NUM_7
#define PINS_LCD_BLUE   14, 38, 18, 17, 10
#define PINS_LCD_GREEN  39, 0, 45, 48, 47, 21
#define PINS_LCD_RED    1, 2, 42, 41, 40

#define PIN_SD_MOSI   GPIO_NUM_11
#define PIN_SD_SCK    GPIO_NUM_12
#define PIN_SD_MISO   GPIO_NUM_13

// J8 "GPIO" header, the only spare pin on the board.
#define PIN_KNOB      GPIO_NUM_6
