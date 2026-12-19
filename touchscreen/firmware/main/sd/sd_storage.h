#pragma once
#include <stdbool.h>

// Chip select is on the IO expander, held low while
// mounted: the card is the only device on its SPI bus.
#define SD_MOUNT_POINT "/sdcard"

// Blocking: call from a worker task, never the LVGL task.
bool sd_mount(void);
bool sd_is_mounted(void);
const char *sd_status(void);
