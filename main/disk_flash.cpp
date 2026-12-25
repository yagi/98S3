// Boards without an SD slot keep the disk images in a FAT volume in their own flash, mounted at /sd like the card
// (hostfile_sd.cpp and the menu open everything through that prefix). USB Mode serves the same sectors to a PC.
//
// The volume has 512-byte sectors, which every PC reads; the flash erases 4096 at a time. One erase block is held
// in memory and written back when another block is written, on a sync, or after a moment without writes. A block that
// did not change is not written, and one that only clears bits is not erased.
#include "board_pins.h"
#if BRD_FLASH_DISK
#include <string.h>
#include "disk_flash.h"
#include "diskio_impl.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

extern "C" int  ets_printf(const char *fmt, ...);
extern "C" void hf_term(void);
extern "C" void fdd_media_flush_all(void);
extern "C" void fdd_ext_shutdown(void);

#define BLK      4096u
#define SPB      (BLK / FLASHDISK_SECTOR)
#define IDLE_US  500000
#define MOUNT_AT "/sd"

static const esp_partition_t *s_part;
static SemaphoreHandle_t s_mux;
static uint8_t *s_cache, *s_old;        // the held block, and what the flash has there
static uint32_t s_held = UINT32_MAX;    // its number
static bool     s_dirty;
static int64_t  s_written_at;

extern "C" bool flashdisk_init(void) {
    if (s_part) return true;
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (!s_cache) s_cache = (uint8_t *)heap_caps_malloc(2 * BLK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_mux || !s_cache) return false;
    s_old = s_cache + BLK;
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, "disk");
    return s_part != nullptr;
}

extern "C" uint32_t flashdisk_sectors(void) { return s_part ? s_part->size / FLASHDISK_SECTOR : 0; }

static esp_err_t write_back(void) {
    if (!s_dirty) return ESP_OK;
    const size_t at = (size_t)s_held * BLK;
    esp_err_t e = esp_partition_read(s_part, at, s_old, BLK);
    if (e != ESP_OK) return e;
    if (memcmp(s_old, s_cache, BLK) != 0) {
        bool erase = false;
        for (uint32_t i = 0; i < BLK && !erase; i++) erase = (s_old[i] & s_cache[i]) != s_cache[i];
        if (erase && (e = esp_partition_erase_range(s_part, at, BLK)) != ESP_OK) return e;
        if ((e = esp_partition_write(s_part, at, s_cache, BLK)) != ESP_OK) return e;
    }
    s_dirty = false;
    return ESP_OK;
}

static bool in_range(uint32_t lba, uint32_t n) {
    const uint32_t all = flashdisk_sectors();
    return lba < all && n <= all - lba;
}

extern "C" esp_err_t flashdisk_read(void *buf, uint32_t lba, uint32_t n) {
    if (!in_range(lba, n)) return ESP_ERR_INVALID_SIZE;
    uint8_t *p = (uint8_t *)buf;
    esp_err_t e = ESP_OK;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    while (n && e == ESP_OK) {
        const uint32_t b = lba / SPB, o = lba % SPB;
        const uint32_t k = n < SPB - o ? n : SPB - o;
        if (b == s_held) memcpy(p, s_cache + o * FLASHDISK_SECTOR, k * FLASHDISK_SECTOR);
        else e = esp_partition_read(s_part, (size_t)lba * FLASHDISK_SECTOR, p, k * FLASHDISK_SECTOR);
        p += k * FLASHDISK_SECTOR; lba += k; n -= k;
    }
    xSemaphoreGive(s_mux);
    return e;
}

extern "C" esp_err_t flashdisk_write(const void *buf, uint32_t lba, uint32_t n) {
    if (!in_range(lba, n)) return ESP_ERR_INVALID_SIZE;
    const uint8_t *p = (const uint8_t *)buf;
    esp_err_t e = ESP_OK;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    while (n) {
        const uint32_t b = lba / SPB, o = lba % SPB;
        const uint32_t k = n < SPB - o ? n : SPB - o;
        if (b != s_held) {
            if ((e = write_back()) != ESP_OK) break;      // still held and dirty: nothing is lost
            s_held = UINT32_MAX;
            if (k < SPB && (e = esp_partition_read(s_part, (size_t)b * BLK, s_cache, BLK)) != ESP_OK) break;
            s_held = b;
        }
        memcpy(s_cache + o * FLASHDISK_SECTOR, p, k * FLASHDISK_SECTOR);
        s_dirty = true;
        p += k * FLASHDISK_SECTOR; lba += k; n -= k;
    }
    s_written_at = esp_timer_get_time();
    xSemaphoreGive(s_mux);
    return e;
}

extern "C" esp_err_t flashdisk_sync(void) {
    if (!s_part) return ESP_OK;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const esp_err_t e = write_back();
    xSemaphoreGive(s_mux);
    return e;
}

extern "C" void flashdisk_tick(void) {
    if (s_dirty && esp_timer_get_time() - s_written_at > IDLE_US) flashdisk_sync();
}

// ---- FatFs ------------------------------------------------------------------------------------------------------
static DSTATUS d_status(BYTE) { return s_part ? 0 : STA_NOINIT; }
static DRESULT d_read(BYTE, BYTE *b, uint32_t s, UINT n) { return flashdisk_read(b, s, n) == ESP_OK ? RES_OK : RES_ERROR; }
static DRESULT d_write(BYTE, const BYTE *b, uint32_t s, UINT n) { return flashdisk_write(b, s, n) == ESP_OK ? RES_OK : RES_ERROR; }
static DRESULT d_ioctl(BYTE, BYTE cmd, void *out) {
    switch (cmd) {
    case CTRL_SYNC:        return flashdisk_sync() == ESP_OK ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT: *(DWORD *)out = flashdisk_sectors(); return RES_OK;
    case GET_SECTOR_SIZE:  *(WORD *)out = FLASHDISK_SECTOR; return RES_OK;
    case GET_BLOCK_SIZE:   *(DWORD *)out = SPB; return RES_OK;
    default:               return RES_PARERR;
    }
}

static BYTE   s_drv = 0xff;
static char   s_drvname[3];
static bool   s_mounted;

extern "C" bool sd_mount(void) {
    if (s_mounted) return true;
    if (!flashdisk_init()) { ets_printf("disk: no partition\n"); return false; }
    if (ff_diskio_get_drive(&s_drv) != ESP_OK) return false;
    static const ff_diskio_impl_t impl = { d_status, d_status, d_read, d_write, d_ioctl };
    ff_diskio_register(s_drv, &impl);
    s_drvname[0] = (char)('0' + s_drv);
    s_drvname[1] = ':';
    esp_vfs_fat_conf_t conf = {};
    conf.base_path = MOUNT_AT;
    conf.fat_drive = s_drvname;
    conf.max_files = 12;
    FATFS *fs = nullptr;
    if (esp_vfs_fat_register_cfg(&conf, &fs) != ESP_OK) return false;
    FRESULT r = f_mount(fs, s_drvname, 1);
    if (r == FR_NO_FILESYSTEM) {
        // A new board: make the volume. A read error does not get here, so it never wipes the images.
        void *work = heap_caps_malloc(BLK, MALLOC_CAP_8BIT);
        MKFS_PARM opt = {};
        opt.fmt = FM_FAT | FM_SFD;
        opt.n_fat = 1;
        opt.align = SPB;
        opt.n_root = 512;
        opt.au_size = BLK;
        r = work ? f_mkfs(s_drvname, &opt, work, BLK) : FR_NOT_ENOUGH_CORE;
        free(work);
        if (r == FR_OK) r = f_mount(fs, s_drvname, 1);
        ets_printf("disk: formatted: %d\n", (int)r);
    }
    if (r != FR_OK) {
        ets_printf("disk: mount failed: %d\n", (int)r);
        esp_vfs_fat_unregister_path(MOUNT_AT);
        ff_diskio_unregister(s_drv);
        return false;
    }
    ets_printf("disk: %u KB in flash\n", (unsigned)(flashdisk_sectors() / 2));
    s_mounted = true;
    return true;
}

extern "C" void sd_unmount(void) {
    fdd_ext_shutdown();
    fdd_media_flush_all();
    hf_term();
    if (s_mounted) {
        f_mount(nullptr, s_drvname, 0);
        esp_vfs_fat_unregister_path(MOUNT_AT);
        ff_diskio_unregister(s_drv);
        s_mounted = false;
    }
    flashdisk_sync();
}

extern "C" void sd_set_clock_khz(int) { }
#endif
