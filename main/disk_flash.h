// The disk images' volume in the board's own flash (disk_flash.cpp), as 512-byte sectors.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#define FLASHDISK_SECTOR 512
#ifdef __cplusplus
extern "C" {
#endif
bool      flashdisk_init(void);
uint32_t  flashdisk_sectors(void);
esp_err_t flashdisk_read(void *buf, uint32_t lba, uint32_t n);
esp_err_t flashdisk_write(const void *buf, uint32_t lba, uint32_t n);
esp_err_t flashdisk_sync(void);
void      flashdisk_tick(void);     // writes back what has been waiting for a while; call now and then
#ifdef __cplusplus
}
#endif
