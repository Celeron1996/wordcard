#ifndef WC_OTA_LAYOUT_H
#define WC_OTA_LAYOUT_H

#include <stdint.h>

/*
 * WordCard OTA flash layout (nRF52832, 512 KB internal flash).
 *
 * The SoftDevice (S112 7.2.0) occupies 0x00000000-0x00018FFF.
 * Applications are always linked for Bank 0 (0x00019000).
 * New firmware is streamed into Bank 1 by the running application. On reset,
 * the bare-metal bootloader verifies Bank 1, copies it to Bank 0, verifies the
 * copy, records the active image in the state page and boots the SoftDevice /
 * application from Bank 0.
 */
#define WC_OTA_PAGE_SIZE          0x1000UL

#define WC_OTA_BANK0_ADDR         0x00019000UL
#define WC_OTA_BANK0_SIZE         0x00028000UL   /* 160 KB, 40 pages */
#define WC_OTA_BANK0_END          (WC_OTA_BANK0_ADDR + WC_OTA_BANK0_SIZE)

#define WC_OTA_BANK1_ADDR         0x00041000UL
#define WC_OTA_BANK1_SIZE         0x00028000UL   /* 160 KB, 40 pages */
#define WC_OTA_BANK1_END          (WC_OTA_BANK1_ADDR + WC_OTA_BANK1_SIZE)

#define WC_OTA_BOOTLOADER_ADDR    0x00069000UL
#define WC_OTA_BOOTLOADER_SIZE    0x00016000UL   /* 88 KB max, code is small */
#define WC_OTA_STATE_ADDR         0x0007F000UL
#define WC_OTA_STATE_PAGE_SIZE    0x00001000UL

#define WC_OTA_MAX_IMAGE_SIZE     WC_OTA_BANK1_SIZE
#define WC_OTA_MIN_IMAGE_SIZE     64UL

/* Bootloader state page record. Keep this layout in sync with bootloader. */
#define WC_OTA_STATE_MAGIC        0x31544357UL   /* "WCT1" little-endian */
#define WC_OTA_MODE_ACTIVE        1UL            /* Bank 0 holds verified image */
#define WC_OTA_MODE_PENDING       2UL            /* Bank 1 holds image to copy   */

typedef struct
{
    uint32_t magic;
    uint32_t seq;
    uint32_t mode;
    uint32_t image_size;
    uint32_t image_crc;
    uint32_t reserved[2];
    uint32_t state_crc;      /* CRC32 over the first 28 bytes of this struct */
} wc_ota_state_t;

/* Standard CRC-32 (IEEE 802.3 / zlib). Running value starts at 0xFFFFFFFF. */
static inline uint32_t wc_crc32_update(uint32_t crc,
                                       const uint8_t * data,
                                       uint32_t len)
{
    uint32_t i;
    uint32_t j;

    for (i = 0U; i < len; i++)
    {
        crc ^= (uint32_t)data[i];
        for (j = 0U; j < 8U; j++)
        {
            crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
        }
    }
    return crc;
}

static inline uint32_t wc_crc32_finish(uint32_t crc)
{
    return ~crc;
}

#endif /* WC_OTA_LAYOUT_H */
