#include "wc_media.h"

#include <stdio.h>
#include <string.h>

#include "nrf_log.h"

#include "epd_mono.h"
#include "wc_store.h"

#define WC_MEDIA_IMAGE_FILE     "screen.bin"
#define WC_MEDIA_IMAGE_TMP      "screen.tmp"
#define WC_LEGACY_MEMO_PAGES    8U
#define WC_MEDIA_ROW_BYTES      (WC_MEDIA_WIDTH / 8U)

static uint8_t m_upload_buf[WC_MEDIA_PAGE_BYTES];
static bool m_upload_active;
static uint16_t m_upload_expected;
static uint16_t m_upload_received;
static bool m_has_image;


static bool file_has_page_size(const char * name)
{
    lfs_file_t file;

    if (!wc_store_file_open_read(name, &file))
    {
        return false;
    }

    int32_t size = wc_store_file_size(&file);
    (void)wc_store_file_close(&file);

    return size == (int32_t)WC_MEDIA_PAGE_BYTES;
}


static void cleanup_legacy_memos(void)
{
    for (uint8_t page = 0; page < WC_LEGACY_MEMO_PAGES; page++)
    {
        char name[16];
        snprintf(name, sizeof(name), "memo%u.bin", (unsigned)page);
        (void)wc_store_remove_file(name);
        snprintf(name, sizeof(name), "memo%u.tmp", (unsigned)page);
        (void)wc_store_remove_file(name);
    }
}


void wc_media_init(void)
{
    m_upload_active = false;
    m_upload_expected = 0U;
    m_upload_received = 0U;
    m_has_image = false;

    if (!wc_store_ready())
    {
        NRF_LOG_WARNING("MEDIA: filesystem not ready.");
        return;
    }

    cleanup_legacy_memos();
    m_has_image = file_has_page_size(WC_MEDIA_IMAGE_FILE);

    NRF_LOG_INFO("MEDIA: custom screensaver image=%u.",
                 (unsigned)(m_has_image ? 1U : 0U));
}


bool wc_media_upload_active(void)
{
    return m_upload_active;
}


bool wc_media_begin_image(uint16_t length)
{
    if (m_upload_active || (length != (uint16_t)WC_MEDIA_PAGE_BYTES))
    {
        return false;
    }

    m_upload_active = true;
    m_upload_expected = length;
    m_upload_received = 0U;
    NRF_LOG_INFO("MEDIA: image upload begin, %u bytes.", (unsigned)length);
    return true;
}


bool wc_media_append_chunk(const uint8_t * data, uint16_t len)
{
    if (!m_upload_active || (data == NULL) || (len == 0U) ||
        ((uint32_t)m_upload_received + len > m_upload_expected))
    {
        return false;
    }

    memcpy(&m_upload_buf[m_upload_received], data, len);
    m_upload_received = (uint16_t)(m_upload_received + len);
    return true;
}


bool wc_media_finish_image(void)
{
    if (!m_upload_active || (m_upload_received != m_upload_expected))
    {
        return false;
    }

    m_upload_active = false;

    if (!wc_store_write_file(WC_MEDIA_IMAGE_TMP, m_upload_buf,
                             WC_MEDIA_PAGE_BYTES))
    {
        (void)wc_store_remove_file(WC_MEDIA_IMAGE_TMP);
        NRF_LOG_ERROR("MEDIA: save screensaver image failed.");
        return false;
    }

    if (!wc_store_rename_file(WC_MEDIA_IMAGE_TMP, WC_MEDIA_IMAGE_FILE))
    {
        (void)wc_store_remove_file(WC_MEDIA_IMAGE_TMP);
        NRF_LOG_ERROR("MEDIA: rename screensaver image failed.");
        return false;
    }

    m_has_image = true;
    NRF_LOG_INFO("MEDIA: screensaver image saved.");
    return true;
}


void wc_media_abort_upload(void)
{
    if (m_upload_active)
    {
        m_upload_active = false;
        m_upload_received = 0U;
        m_upload_expected = 0U;
        NRF_LOG_WARNING("MEDIA: upload aborted.");
    }
}


bool wc_media_delete_image(void)
{
    (void)wc_store_remove_file(WC_MEDIA_IMAGE_TMP);

    if (!wc_store_remove_file(WC_MEDIA_IMAGE_FILE))
    {
        NRF_LOG_ERROR("MEDIA: delete screensaver image failed.");
        return false;
    }

    m_has_image = false;
    NRF_LOG_INFO("MEDIA: screensaver image deleted.");
    return true;
}


bool wc_media_has_image(void)
{
    return m_has_image;
}


void wc_media_draw_bitmap(const uint8_t * data)
{
    if (data == NULL)
    {
        return;
    }

    for (uint16_t y = 0; y < WC_MEDIA_HEIGHT; y++)
    {
        const uint8_t * row = &data[(uint32_t)y * WC_MEDIA_ROW_BYTES];

        for (uint16_t x = 0; x < WC_MEDIA_WIDTH; x++)
        {
            if ((row[x >> 3] & (uint8_t)(0x80U >> (x & 7U))) != 0U)
            {
                epd_mono_set_pixel(x, y, EPD_MONO_BLACK);
            }
        }
    }
}


bool wc_media_draw_image(void)
{
    lfs_file_t file;

    if (!m_has_image || !wc_store_ready() ||
        !wc_store_file_open_read(WC_MEDIA_IMAGE_FILE, &file))
    {
        return false;
    }

    if (wc_store_file_size(&file) != (int32_t)WC_MEDIA_PAGE_BYTES)
    {
        (void)wc_store_file_close(&file);
        return false;
    }

    uint8_t row[WC_MEDIA_ROW_BYTES];
    bool ok = true;

    for (uint16_t y = 0; (y < WC_MEDIA_HEIGHT) && ok; y++)
    {
        if (wc_store_file_read(&file, row, sizeof(row)) != (int)sizeof(row))
        {
            ok = false;
            break;
        }

        for (uint16_t x = 0; x < WC_MEDIA_WIDTH; x++)
        {
            if ((row[x >> 3] & (uint8_t)(0x80U >> (x & 7U))) != 0U)
            {
                epd_mono_set_pixel(x, y, EPD_MONO_BLACK);
            }
        }
    }

    (void)wc_store_file_close(&file);
    return ok;
}
