#include "wc_store.h"

#include <string.h>

#include "app_timer.h"
#include "lfs.h"
#include "nrf_log.h"
#include "nrf_log_ctrl.h"

#include "wc_flash.h"

#define WC_STORE_BLOCK_SIZE     4096U
#define WC_STORE_CACHE_SIZE     256U
#define WC_STORE_LOOKAHEAD      32U
#define WC_STORE_BLOCK_CYCLES   500
#define WC_STORE_RESERVED_BLOCKS 3U

#define WC_STORE_MAGIC_0        'W'
#define WC_STORE_MAGIC_1        'C'
#define WC_STORE_MAGIC_2        'P'
#define WC_STORE_MAGIC_3        '1'
#define WC_STORE_VERSION        2U
#define WC_STORE_VERSION_LEGACY 1U
#define WC_STORE_HEADER_SIZE    12U
#define WC_STORE_LEGACY_FAMILIAR_BYTES 128U

#define WC_STORE_FILE           "progress.bin"
#define WC_STORE_TMP_FILE       "progress.tmp"
#define WC_STORE_SETTINGS_FILE  "settings.bin"
#define WC_STORE_SETTINGS_TMP   "settings.tmp"
#define WC_STORE_SETTINGS_SIZE  7U

static lfs_t m_lfs;
static bool m_ready;
static uint32_t m_block_count;

static uint8_t m_read_buffer[WC_STORE_CACHE_SIZE];
static uint8_t m_prog_buffer[WC_STORE_CACHE_SIZE];
static uint8_t m_lookahead_buffer[WC_STORE_LOOKAHEAD];


static int flash_read(const struct lfs_config * c, lfs_block_t block,
                      lfs_off_t off, void * buffer, lfs_size_t size)
{
    (void)c;
    uint32_t address = (uint32_t)block * WC_STORE_BLOCK_SIZE + (uint32_t)off;

    return wc_flash_read(address, buffer, size) ? 0 : LFS_ERR_IO;
}


static int flash_prog(const struct lfs_config * c, lfs_block_t block,
                      lfs_off_t off, const void * buffer, lfs_size_t size)
{
    (void)c;
    uint32_t address = (uint32_t)block * WC_STORE_BLOCK_SIZE + (uint32_t)off;

    return wc_flash_write(address, buffer, size) ? 0 : LFS_ERR_IO;
}


static int flash_erase(const struct lfs_config * c, lfs_block_t block)
{
    (void)c;
    uint32_t address = (uint32_t)block * WC_STORE_BLOCK_SIZE;

    return wc_flash_erase_sector(address) ? 0 : LFS_ERR_IO;
}


static int flash_sync(const struct lfs_config * c)
{
    (void)c;
    return wc_flash_wait_ready(1000) ? 0 : LFS_ERR_IO;
}


static const struct lfs_config m_cfg =
{
    .read  = flash_read,
    .prog  = flash_prog,
    .erase = flash_erase,
    .sync  = flash_sync,

    .read_size      = 256,
    .prog_size      = 256,
    .block_size     = WC_STORE_BLOCK_SIZE,
    .block_count    = 0, /* filled in wc_store_init */
    .cache_size     = WC_STORE_CACHE_SIZE,
    .lookahead_size = WC_STORE_LOOKAHEAD,
    .block_cycles   = WC_STORE_BLOCK_CYCLES,

    .read_buffer      = m_read_buffer,
    .prog_buffer      = m_prog_buffer,
    .lookahead_buffer = m_lookahead_buffer,

    .name_max = 32,
};


static void put_u16(uint8_t * p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}


static uint16_t get_u16(const uint8_t * p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}


static int open_progress_read(lfs_file_t * file)
{
    int err = lfs_file_open(&m_lfs, file, WC_STORE_FILE, LFS_O_RDONLY);

    if (err != LFS_ERR_OK)
    {
        err = lfs_file_open(&m_lfs, file, WC_STORE_TMP_FILE, LFS_O_RDONLY);
    }

    return err;
}


bool wc_store_init(void)
{
    m_ready = false;

    if (!wc_flash_is_present())
    {
        NRF_LOG_WARNING("STORE: external flash not found.");
        return false;
    }

    /* lfs_config is const, so keep the detected block count in a local copy. */
    static struct lfs_config cfg;
    cfg = m_cfg;
    cfg.block_count = wc_flash_block_count();

    int err = lfs_mount(&m_lfs, &cfg);

    if ((err == LFS_ERR_CORRUPT) || (err == LFS_ERR_INVAL))
    {
        NRF_LOG_WARNING("STORE: mount failed (%d), formatting %u KB...",
                        err, (unsigned)(wc_flash_size_bytes() / 1024U));
        NRF_LOG_FLUSH();
        err = lfs_format(&m_lfs, &cfg);
        if (err == LFS_ERR_OK)
        {
            err = lfs_mount(&m_lfs, &cfg);
        }
    }

    if (err != LFS_ERR_OK)
    {
        NRF_LOG_ERROR("STORE: mount error %d.", err);
        return false;
    }

    m_block_count = (uint32_t)cfg.block_count;
    m_ready = true;
    NRF_LOG_INFO("STORE: LittleFS mounted, %u blocks.",
                 (unsigned)cfg.block_count);
    return true;
}


bool wc_store_ready(void)
{
    return m_ready;
}


bool wc_store_load(uint8_t * familiar_bits,
                   uint16_t max_words,
                   uint16_t * count,
                   uint16_t * index,
                   uint8_t * mode)
{
    if (!m_ready || (familiar_bits == NULL) || (count == NULL) ||
        (index == NULL) || (mode == NULL) || (max_words == 0U))
    {
        return false;
    }

    lfs_file_t file;

    if (open_progress_read(&file) != LFS_ERR_OK)
    {
        return false;
    }

    uint8_t header[WC_STORE_HEADER_SIZE];
    lfs_ssize_t got = lfs_file_read(&m_lfs, &file, header, sizeof(header));

    if ((got != (lfs_ssize_t)sizeof(header)) ||
        (header[0] != WC_STORE_MAGIC_0) ||
        (header[1] != WC_STORE_MAGIC_1) ||
        (header[2] != WC_STORE_MAGIC_2) ||
        (header[3] != WC_STORE_MAGIC_3))
    {
        (void)lfs_file_close(&m_lfs, &file);
        return false;
    }

    uint16_t version = get_u16(&header[4]);
    uint16_t stored_count = get_u16(&header[6]);
    uint16_t stored_index = get_u16(&header[8]);
    uint8_t stored_mode = header[10];

    if ((stored_count == 0U) || (stored_count > max_words) ||
        (stored_count > WC_STORE_MAX_WORDS) ||
        (stored_index >= stored_count) || (stored_mode > 1U))
    {
        (void)lfs_file_close(&m_lfs, &file);
        return false;
    }

    memset(familiar_bits, 0, (uint32_t)((max_words + 7U) / 8U));

    if (version == WC_STORE_VERSION)
    {
        uint32_t familiar_bytes = ((uint32_t)stored_count + 7U) / 8U;
        got = lfs_file_read(&m_lfs, &file, familiar_bits, familiar_bytes);
        (void)lfs_file_close(&m_lfs, &file);

        if (got != (lfs_ssize_t)familiar_bytes)
        {
            return false;
        }
    }
    else if (version == WC_STORE_VERSION_LEGACY)
    {
        if (stored_count > WC_STORE_LEGACY_FAMILIAR_BYTES)
        {
            (void)lfs_file_close(&m_lfs, &file);
            return false;
        }

        uint8_t legacy[WC_STORE_LEGACY_FAMILIAR_BYTES];
        got = lfs_file_read(&m_lfs, &file, legacy, sizeof(legacy));
        (void)lfs_file_close(&m_lfs, &file);

        if (got != (lfs_ssize_t)sizeof(legacy))
        {
            return false;
        }

        for (uint16_t i = 0U; i < stored_count; i++)
        {
            if (legacy[i] != 0U)
            {
                familiar_bits[i >> 3] |= (uint8_t)(1U << (i & 7U));
            }
        }
    }
    else
    {
        (void)lfs_file_close(&m_lfs, &file);
        return false;
    }

    *count = stored_count;
    *index = stored_index;
    *mode = stored_mode;
    return true;
}


bool wc_store_save(const uint8_t * familiar_bits,
                   uint16_t count,
                   uint16_t index,
                   uint8_t mode)
{
    if (!m_ready || (familiar_bits == NULL) ||
        (count == 0U) || (count > WC_STORE_MAX_WORDS) ||
        (index >= count) || (mode > 1U))
    {
        return false;
    }

    uint32_t started = app_timer_cnt_get();
    uint8_t header[WC_STORE_HEADER_SIZE];
    memset(header, 0, sizeof(header));
    header[0] = WC_STORE_MAGIC_0;
    header[1] = WC_STORE_MAGIC_1;
    header[2] = WC_STORE_MAGIC_2;
    header[3] = WC_STORE_MAGIC_3;
    put_u16(&header[4], WC_STORE_VERSION);
    put_u16(&header[6], count);
    put_u16(&header[8], index);
    header[10] = mode;
    header[11] = 0;

    lfs_file_t file;
    int err = lfs_file_open(&m_lfs, &file, WC_STORE_TMP_FILE,
                            LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC);

    if (err != LFS_ERR_OK)
    {
        NRF_LOG_ERROR("STORE: open save failed %d.", err);
        return false;
    }

    uint32_t familiar_bytes = ((uint32_t)count + 7U) / 8U;
    lfs_ssize_t written = lfs_file_write(&m_lfs, &file, header,
                                         (lfs_size_t)sizeof(header));

    if (written == (lfs_ssize_t)sizeof(header))
    {
        written = lfs_file_write(&m_lfs, &file, familiar_bits,
                                 (lfs_size_t)familiar_bytes);
    }
    else
    {
        written = -1;
    }

    err = lfs_file_close(&m_lfs, &file);

    if ((err != LFS_ERR_OK) ||
        (written != (lfs_ssize_t)familiar_bytes))
    {
        NRF_LOG_ERROR("STORE: write failed %d (%d).", err, (int)written);
        return false;
    }

    err = lfs_rename(&m_lfs, WC_STORE_TMP_FILE, WC_STORE_FILE);
    if (err != LFS_ERR_OK)
    {
        /* Some littlefs versions do not replace an existing destination. */
        (void)lfs_remove(&m_lfs, WC_STORE_FILE);
        err = lfs_rename(&m_lfs, WC_STORE_TMP_FILE, WC_STORE_FILE);
    }

    if (err != LFS_ERR_OK)
    {
        NRF_LOG_ERROR("STORE: rename failed %d.", err);
        return false;
    }

    NRF_LOG_INFO("STORE: saved progress (%u/%u, mode %u).",
                 (unsigned)(index + 1U), (unsigned)count, (unsigned)mode);
    uint32_t elapsed = app_timer_cnt_diff_compute(app_timer_cnt_get(), started);
    NRF_LOG_INFO("STORE: progress save %u ms.",
                 (unsigned)(((uint64_t)elapsed * 1000U) / APP_TIMER_TICKS(1000)));
    return true;
}


static bool read_file_exact(const char * name, uint8_t * data, uint16_t length)
{
    lfs_file_t file;
    int err = lfs_file_open(&m_lfs, &file, name, LFS_O_RDONLY);

    if (err != LFS_ERR_OK)
    {
        return false;
    }

    lfs_ssize_t got = lfs_file_read(&m_lfs, &file, data, length);
    err = lfs_file_close(&m_lfs, &file);

    return (err == LFS_ERR_OK) && (got == (lfs_ssize_t)length);
}


bool wc_store_load_settings(bool * enabled, uint16_t * timeout_s)
{
    if (!m_ready || (enabled == NULL) || (timeout_s == NULL))
    {
        return false;
    }

    uint8_t record[WC_STORE_SETTINGS_SIZE];

    if (!read_file_exact(WC_STORE_SETTINGS_FILE, record, sizeof(record)) &&
        !read_file_exact(WC_STORE_SETTINGS_TMP, record, sizeof(record)))
    {
        return false;
    }

    if ((record[0] != 'W') || (record[1] != 'C') ||
        (record[2] != 'S') || (record[3] != '1'))
    {
        return false;
    }

    uint16_t timeout = get_u16(&record[5]);

    if ((record[4] > 1U) || (timeout < 10U) || (timeout > 86400U))
    {
        return false;
    }

    *enabled = (record[4] != 0U);
    *timeout_s = timeout;
    return true;
}


bool wc_store_save_settings(bool enabled, uint16_t timeout_s)
{
    if (!m_ready || (timeout_s < 10U) || (timeout_s > 86400U))
    {
        return false;
    }

    uint32_t started = app_timer_cnt_get();
    uint8_t record[WC_STORE_SETTINGS_SIZE];
    record[0] = 'W';
    record[1] = 'C';
    record[2] = 'S';
    record[3] = '1';
    record[4] = enabled ? 1U : 0U;
    put_u16(&record[5], timeout_s);

    lfs_file_t file;
    int err = lfs_file_open(&m_lfs, &file, WC_STORE_SETTINGS_TMP,
                            LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC);

    if (err != LFS_ERR_OK)
    {
        NRF_LOG_ERROR("STORE: open settings failed %d.", err);
        return false;
    }

    lfs_ssize_t written = lfs_file_write(&m_lfs, &file, record, sizeof(record));
    err = lfs_file_close(&m_lfs, &file);

    if ((err != LFS_ERR_OK) || (written != (lfs_ssize_t)sizeof(record)))
    {
        NRF_LOG_ERROR("STORE: settings write failed %d.", err);
        return false;
    }

    err = lfs_rename(&m_lfs, WC_STORE_SETTINGS_TMP, WC_STORE_SETTINGS_FILE);
    if (err != LFS_ERR_OK)
    {
        (void)lfs_remove(&m_lfs, WC_STORE_SETTINGS_FILE);
        err = lfs_rename(&m_lfs, WC_STORE_SETTINGS_TMP, WC_STORE_SETTINGS_FILE);
    }

    if (err != LFS_ERR_OK)
    {
        NRF_LOG_ERROR("STORE: settings rename failed %d.", err);
        return false;
    }

    NRF_LOG_INFO("STORE: saved screensaver enabled=%u timeout=%us.",
                 (unsigned)enabled, (unsigned)timeout_s);
    uint32_t elapsed = app_timer_cnt_diff_compute(app_timer_cnt_get(), started);
    NRF_LOG_INFO("STORE: settings save %u ms.",
                 (unsigned)(((uint64_t)elapsed * 1000U) / APP_TIMER_TICKS(1000)));
    return true;
}


bool wc_store_read_file(const char * name, void * data, uint32_t max_len,
                        uint32_t * out_len)
{
    if (!m_ready || (name == NULL) || (data == NULL) || (max_len == 0U))
    {
        return false;
    }

    lfs_file_t file;
    int err = lfs_file_open(&m_lfs, &file, name, LFS_O_RDONLY);

    if (err != LFS_ERR_OK)
    {
        return false;
    }

    lfs_ssize_t got = lfs_file_read(&m_lfs, &file, data, max_len);
    err = lfs_file_close(&m_lfs, &file);

    if ((err != LFS_ERR_OK) || (got < 0))
    {
        return false;
    }

    if (out_len != NULL)
    {
        *out_len = (uint32_t)got;
    }

    return true;
}


bool wc_store_write_file(const char * name, const void * data, uint32_t len)
{
    if (!m_ready || (name == NULL) || (data == NULL) || (len == 0U))
    {
        return false;
    }

    lfs_file_t file;
    int err = lfs_file_open(&m_lfs, &file, name,
                            LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC);

    if (err != LFS_ERR_OK)
    {
        NRF_LOG_ERROR("STORE: open %s failed %d.", name, err);
        return false;
    }

    lfs_ssize_t written = lfs_file_write(&m_lfs, &file, data, len);
    err = lfs_file_close(&m_lfs, &file);

    if ((err != LFS_ERR_OK) || (written != (lfs_ssize_t)len))
    {
        NRF_LOG_ERROR("STORE: write %s failed %d (%d).", name, err, (int)written);
        return false;
    }

    return true;
}


bool wc_store_rename_file(const char * from, const char * to)
{
    if (!m_ready || (from == NULL) || (to == NULL))
    {
        return false;
    }

    int err = lfs_rename(&m_lfs, from, to);

    if (err != LFS_ERR_OK)
    {
        (void)lfs_remove(&m_lfs, to);
        err = lfs_rename(&m_lfs, from, to);
    }

    return (err == LFS_ERR_OK);
}


bool wc_store_remove_file(const char * name)
{
    if (!m_ready || (name == NULL))
    {
        return false;
    }

    int err = lfs_remove(&m_lfs, name);

    return (err == LFS_ERR_OK) || (err == LFS_ERR_NOENT);
}


bool wc_store_file_open_read(const char * name, lfs_file_t * file)
{
    if (!m_ready || (name == NULL) || (file == NULL))
    {
        return false;
    }

    return lfs_file_open(&m_lfs, file, name, LFS_O_RDONLY) == LFS_ERR_OK;
}


bool wc_store_file_open_write(const char * name, lfs_file_t * file)
{
    if (!m_ready || (name == NULL) || (file == NULL))
    {
        return false;
    }

    return lfs_file_open(&m_lfs, file, name,
                         LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC) == LFS_ERR_OK;
}


int wc_store_file_write(lfs_file_t * file, const void * data, uint32_t len)
{
    if (!m_ready || (file == NULL) || (data == NULL))
    {
        return LFS_ERR_INVAL;
    }

    lfs_ssize_t written = lfs_file_write(&m_lfs, file, data, (lfs_size_t)len);

    if (written < 0)
    {
        return (int)written;
    }
    if (written > INT32_MAX)
    {
        return LFS_ERR_IO;
    }

    return (int)written;
}


bool wc_store_file_seek(lfs_file_t * file, uint32_t offset)
{
    if (!m_ready || (file == NULL))
    {
        return false;
    }

    lfs_soff_t pos = lfs_file_seek(&m_lfs, file, (lfs_soff_t)offset,
                                   LFS_SEEK_SET);

    return (pos >= 0) && ((uint32_t)pos == offset);
}


int32_t wc_store_file_size(lfs_file_t * file)
{
    if (!m_ready || (file == NULL))
    {
        return -1;
    }

    lfs_soff_t size = lfs_file_size(&m_lfs, file);

    if ((size < 0) || (size > INT32_MAX))
    {
        return -1;
    }

    return (int32_t)size;
}


int wc_store_file_read(lfs_file_t * file, void * data, uint32_t len)
{
    if (!m_ready || (file == NULL) || (data == NULL))
    {
        return LFS_ERR_INVAL;
    }

    lfs_ssize_t got = lfs_file_read(&m_lfs, file, data, len);

    if (got < 0)
    {
        return (int)got;
    }
    if (got > INT32_MAX)
    {
        return LFS_ERR_IO;
    }

    return (int)got;
}


int wc_store_file_close(lfs_file_t * file)
{
    if (!m_ready || (file == NULL))
    {
        return LFS_ERR_INVAL;
    }

    return lfs_file_close(&m_lfs, file);
}


bool wc_store_dir_foreach(wc_store_dir_cb_t cb, void * context)
{
    if (!m_ready || (cb == NULL))
    {
        return false;
    }

    lfs_dir_t dir;
    int err = lfs_dir_open(&m_lfs, &dir, "/");

    if (err != LFS_ERR_OK)
    {
        return false;
    }

    bool ok = true;

    for (;;)
    {
        struct lfs_info info;
        err = lfs_dir_read(&m_lfs, &dir, &info);

        if (err < 0)
        {
            ok = false;
            break;
        }
        if (err == 0)
        {
            break;
        }

        if (info.type == LFS_TYPE_REG)
        {
            cb(info.name, context);
        }
    }

    (void)lfs_dir_close(&m_lfs, &dir);
    return ok;
}


bool wc_store_get_info(uint32_t * total_bytes, uint32_t * used_bytes,
                       uint32_t * free_bytes)
{
    if (!m_ready || (m_block_count == 0U))
    {
        return false;
    }

    lfs_ssize_t used_blocks = lfs_fs_size(&m_lfs);

    if (used_blocks < 0)
    {
        return false;
    }

    uint32_t used = (uint32_t)used_blocks;
    uint32_t usable = 0U;

    if (used + WC_STORE_RESERVED_BLOCKS < m_block_count)
    {
        usable = m_block_count - used - WC_STORE_RESERVED_BLOCKS;
    }

    if (total_bytes != NULL)
    {
        *total_bytes = m_block_count * WC_STORE_BLOCK_SIZE;
    }
    if (used_bytes != NULL)
    {
        *used_bytes = used * WC_STORE_BLOCK_SIZE;
    }
    if (free_bytes != NULL)
    {
        *free_bytes = usable * WC_STORE_BLOCK_SIZE;
    }

    return true;
}


bool wc_store_can_store(uint32_t length)
{
    uint32_t free_bytes = 0U;

    if (!wc_store_get_info(NULL, NULL, &free_bytes))
    {
        return false;
    }

    return length <= free_bytes;
}
