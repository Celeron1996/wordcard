#include "wc_ota.h"

#include <string.h>

#include "app_timer.h"
#include "nrf.h"
#include "nrf_fstorage.h"
#include "nrf_fstorage_sd.h"
#include "nrf_log.h"
#include "nrf_log_ctrl.h"

#define WC_OTA_RING_SIZE       1024U
#define WC_OTA_RING_MASK       (WC_OTA_RING_SIZE - 1U)
#define WC_OTA_WRITE_BUF_SIZE  256U
#define WC_OTA_RESET_DELAY_MS  600U
#define WC_OTA_FLASH_TIMEOUT_MS 5000U

#define WC_OTA_STATE_IDLE      0U
#define WC_OTA_STATE_ERASING   1U
#define WC_OTA_STATE_RECEIVING 2U
#define WC_OTA_STATE_RESETTING 3U

static uint8_t m_ring[WC_OTA_RING_SIZE];
static volatile uint16_t m_ring_head;
static volatile uint16_t m_ring_tail;
static volatile bool m_abort_req;

static uint32_t m_write_buf[WC_OTA_WRITE_BUF_SIZE / 4U];
static uint16_t m_write_buf_len;

static uint8_t  m_state;
static uint32_t m_expected;
static uint32_t m_expected_crc;
static uint32_t m_accepted;
static uint32_t m_written;
static uint32_t m_crc_running;
static uint32_t m_log_next;
static uint32_t m_reset_start;
static bool     m_error;

static volatile bool     m_op_done;
static volatile uint32_t m_op_result;

NRF_FSTORAGE_DEF(nrf_fstorage_t m_bank1_fs) =
{
    .evt_handler = NULL,
    .start_addr  = WC_OTA_BANK1_ADDR,
    .end_addr    = WC_OTA_BANK1_END,
};

NRF_FSTORAGE_DEF(nrf_fstorage_t m_state_fs) =
{
    .evt_handler = NULL,
    .start_addr  = WC_OTA_STATE_ADDR,
    .end_addr    = WC_OTA_STATE_ADDR + WC_OTA_STATE_PAGE_SIZE,
};


static void fstorage_evt_handler(nrf_fstorage_evt_t * p_evt)
{
    m_op_result = p_evt->result;
    m_op_done = true;
}

static bool wait_flash_done(uint32_t timeout_ms)
{
    uint32_t start = app_timer_cnt_get();
    uint32_t limit = APP_TIMER_TICKS(timeout_ms);

    while (!m_op_done)
    {
        if ((uint32_t)(app_timer_cnt_get() - start) > limit)
        {
            NRF_LOG_ERROR("OTA: flash op timeout.");
            return false;
        }
    }

    return (m_op_result == 0U);
}

static bool flash_erase_pages(nrf_fstorage_t * p_fs, uint32_t address,
                              uint32_t pages)
{
    uint32_t err;

    m_op_done = false;
    m_op_result = 0xFFFFFFFFUL;
    err = nrf_fstorage_erase(p_fs, address, pages, NULL);
    if (err != 0U)
    {
        NRF_LOG_ERROR("OTA: fstorage erase failed 0x%08X.", (unsigned)err);
        return false;
    }
    return wait_flash_done(WC_OTA_FLASH_TIMEOUT_MS);
}

static bool flash_write(nrf_fstorage_t * p_fs, uint32_t address,
                        const void * data, uint32_t len)
{
    uint32_t err;

    m_op_done = false;
    m_op_result = 0xFFFFFFFFUL;
    err = nrf_fstorage_write(p_fs, address, data, len, NULL);
    if (err != 0U)
    {
        NRF_LOG_ERROR("OTA: fstorage write failed 0x%08X.", (unsigned)err);
        return false;
    }
    return wait_flash_done(WC_OTA_FLASH_TIMEOUT_MS);
}

static uint32_t state_crc(const wc_ota_state_t * state)
{
    return wc_crc32_finish(
        wc_crc32_update(0xFFFFFFFFUL, (const uint8_t *)state,
                        (uint32_t)(sizeof(wc_ota_state_t) - sizeof(uint32_t))));
}

static bool ota_write_state(uint32_t mode, uint32_t size, uint32_t crc)
{
    wc_ota_state_t state;

    memset(&state, 0, sizeof(state));
    state.magic      = WC_OTA_STATE_MAGIC;
    state.seq        = 0UL;
    state.mode       = mode;
    state.image_size = size;
    state.image_crc  = crc;
    state.state_crc  = state_crc(&state);

    if (!flash_erase_pages(&m_state_fs, WC_OTA_STATE_ADDR, 1U))
    {
        return false;
    }
    return flash_write(&m_state_fs, WC_OTA_STATE_ADDR, &state, sizeof(state));
}

static bool image_vector_valid(uint32_t storage_addr, uint32_t size)
{
    uint32_t sp;
    uint32_t reset;
    uint32_t reset_addr;

    if ((size < WC_OTA_MIN_IMAGE_SIZE) || (size > WC_OTA_MAX_IMAGE_SIZE))
    {
        return false;
    }

    sp    = *(volatile uint32_t *)(storage_addr);
    reset = *(volatile uint32_t *)(storage_addr + 4U);

    if ((sp & 0x3UL) != 0UL ||
        (sp < 0x20000000UL) || (sp > 0x20010000UL))
    {
        return false;
    }
    if ((reset & 1UL) == 0UL)
    {
        return false;
    }

    reset_addr = reset & ~1UL;
    return (reset_addr >= WC_OTA_BANK0_ADDR) &&
           (reset_addr < (WC_OTA_BANK0_ADDR + size));
}

static void reset_ram_state(void)
{
    m_ring_head = 0U;
    m_ring_tail = 0U;
    m_write_buf_len = 0U;
    m_expected = 0UL;
    m_expected_crc = 0UL;
    m_accepted = 0UL;
    m_written = 0UL;
    m_crc_running = 0xFFFFFFFFUL;
    m_log_next = 4096UL;
    m_error = false;
    m_abort_req = false;
    m_state = WC_OTA_STATE_IDLE;
}

static bool ota_write_buffer(void)
{
    uint32_t remaining;
    uint32_t actual;
    uint32_t aligned;
    uint16_t i;

    if (m_write_buf_len == 0U)
    {
        return true;
    }

    remaining = (m_written < m_expected) ? (m_expected - m_written) : 0UL;
    actual = (uint32_t)m_write_buf_len;
    if (actual > remaining)
    {
        actual = remaining;
    }
    if (actual == 0UL)
    {
        NRF_LOG_ERROR("OTA: data exceeds declared size.");
        m_error = true;
        return false;
    }

    m_crc_running = wc_crc32_update(m_crc_running,
                                     (const uint8_t *)m_write_buf, actual);
    aligned = (actual + 3UL) & ~3UL;

    if (aligned > actual)
    {
        uint8_t * bytes = (uint8_t *)m_write_buf;

        for (i = (uint16_t)actual; i < (uint16_t)aligned; i++)
        {
            bytes[i] = 0xFFU;
        }
    }

    if (!flash_write(&m_bank1_fs, WC_OTA_BANK1_ADDR + m_written,
                     m_write_buf, aligned))
    {
        NRF_LOG_ERROR("OTA: bank1 write failed at offset %u.",
                      (unsigned)m_written);
        m_error = true;
        return false;
    }

    m_written += actual;
    m_write_buf_len = 0U;
    return true;
}

static void ota_drain_ring(bool flush_all)
{
    while (!m_error)
    {
        if (m_abort_req)
        {
            return;
        }

        while ((m_write_buf_len < WC_OTA_WRITE_BUF_SIZE) &&
               (m_ring_tail != m_ring_head))
        {
            uint16_t tail = m_ring_tail;
            uint16_t count = (uint16_t)(m_ring_head - tail);
            uint16_t tail_pos = (uint16_t)(tail & WC_OTA_RING_MASK);
            uint16_t contig = (uint16_t)(WC_OTA_RING_SIZE - tail_pos);
            uint16_t space = (uint16_t)(WC_OTA_WRITE_BUF_SIZE - m_write_buf_len);
            uint16_t chunk = count;

            if (chunk > contig)
            {
                chunk = contig;
            }
            if (chunk > space)
            {
                chunk = space;
            }
            if (chunk == 0U)
            {
                break;
            }

            memcpy((uint8_t *)m_write_buf + m_write_buf_len,
                   &m_ring[tail_pos], chunk);
            m_write_buf_len = (uint16_t)(m_write_buf_len + chunk);
            m_ring_tail = (uint16_t)(tail + chunk);
        }

        if (m_write_buf_len == WC_OTA_WRITE_BUF_SIZE)
        {
            if (!ota_write_buffer())
            {
                return;
            }
        }
        else if (flush_all && (m_ring_tail == m_ring_head) &&
                 (m_write_buf_len > 0U))
        {
            if (!ota_write_buffer())
            {
                return;
            }
        }
        else
        {
            return;
        }
    }
}

void wc_ota_init(void)
{
    uint32_t err;

    m_bank1_fs.evt_handler = fstorage_evt_handler;
    m_state_fs.evt_handler = fstorage_evt_handler;
    reset_ram_state();

    err = nrf_fstorage_init(&m_bank1_fs, &nrf_fstorage_sd, NULL);
    if (err != 0U)
    {
        NRF_LOG_ERROR("OTA: fstorage init (bank1) failed 0x%08X.",
                      (unsigned)err);
    }
    err = nrf_fstorage_init(&m_state_fs, &nrf_fstorage_sd, NULL);
    if (err != 0U)
    {
        NRF_LOG_ERROR("OTA: fstorage init (state) failed 0x%08X.",
                      (unsigned)err);
    }

    NRF_LOG_INFO("OTA: ready, bank1 0x%08X..0x%08X, max %u bytes.",
                 (unsigned)WC_OTA_BANK1_ADDR, (unsigned)WC_OTA_BANK1_END,
                 (unsigned)WC_OTA_MAX_IMAGE_SIZE);
}

bool wc_ota_begin(uint32_t size, uint32_t expected_crc)
{
    uint32_t pages;

    if (m_state != WC_OTA_STATE_IDLE)
    {
        return false;
    }
    if ((size < WC_OTA_MIN_IMAGE_SIZE) || (size > WC_OTA_MAX_IMAGE_SIZE))
    {
        NRF_LOG_WARNING("OTA: invalid size %u.", (unsigned)size);
        return false;
    }

    pages = (size + WC_OTA_PAGE_SIZE - 1UL) / WC_OTA_PAGE_SIZE;
    m_state = WC_OTA_STATE_ERASING;
    m_abort_req = false;
    m_expected = size;
    m_expected_crc = expected_crc;

    NRF_LOG_INFO("OTA: begin %u bytes, crc=0x%08X, erasing %u pages.",
                 (unsigned)size, (unsigned)expected_crc, (unsigned)pages);

    if (!flash_erase_pages(&m_bank1_fs, WC_OTA_BANK1_ADDR, pages))
    {
        NRF_LOG_ERROR("OTA: erase bank1 failed.");
        reset_ram_state();
        return false;
    }

    if (m_abort_req)
    {
        reset_ram_state();
        return false;
    }

    m_ring_head = 0U;
    m_ring_tail = 0U;
    m_write_buf_len = 0U;
    m_accepted = 0UL;
    m_written = 0UL;
    m_crc_running = 0xFFFFFFFFUL;
    m_log_next = 4096UL;
    m_error = false;
    m_state = WC_OTA_STATE_RECEIVING;
    NRF_LOG_INFO("OTA: bank1 erased, receiving.");
    return true;
}

bool wc_ota_append_chunk(const uint8_t * data, uint16_t len)
{
    uint16_t in_ring;
    uint16_t head;
    uint16_t head_pos;
    uint16_t first;

    if ((m_state != WC_OTA_STATE_RECEIVING) || m_error || m_abort_req ||
        (data == NULL) || (len == 0U))
    {
        return false;
    }

    in_ring = (uint16_t)(m_ring_head - m_ring_tail);
    if (((uint32_t)in_ring + len > WC_OTA_RING_SIZE) ||
        ((uint32_t)m_accepted + len > m_expected))
    {
        return false;
    }

    head = m_ring_head;
    head_pos = (uint16_t)(head & WC_OTA_RING_MASK);
    first = (uint16_t)(WC_OTA_RING_SIZE - head_pos);
    if (first > len)
    {
        first = len;
    }

    memcpy(&m_ring[head_pos], data, first);
    if (len > first)
    {
        memcpy(&m_ring[0], &data[first], (size_t)(len - first));
    }

    m_accepted += len;
    m_ring_head = (uint16_t)(head + len);
    return true;
}

bool wc_ota_finish(void)
{
    uint32_t crc;

    if ((m_state != WC_OTA_STATE_RECEIVING) || m_error)
    {
        NRF_LOG_WARNING("OTA: finish without active upload.");
        reset_ram_state();
        return false;
    }

    ota_drain_ring(true);

    if (m_error || m_abort_req ||
        (m_ring_tail != m_ring_head) ||
        (m_write_buf_len != 0U) ||
        (m_accepted != m_expected) ||
        (m_written != m_expected))
    {
        NRF_LOG_ERROR("OTA: size mismatch accepted=%u written=%u expected=%u.",
                      (unsigned)m_accepted, (unsigned)m_written,
                      (unsigned)m_expected);
        reset_ram_state();
        return false;
    }

    crc = wc_crc32_finish(m_crc_running);
    if (crc != m_expected_crc)
    {
        NRF_LOG_ERROR("OTA: crc mismatch got=0x%08X expected=0x%08X.",
                      (unsigned)crc, (unsigned)m_expected_crc);
        reset_ram_state();
        return false;
    }

    if (!image_vector_valid(WC_OTA_BANK1_ADDR, m_expected))
    {
        NRF_LOG_ERROR("OTA: invalid application vector table.");
        reset_ram_state();
        return false;
    }

    if (!ota_write_state(WC_OTA_MODE_PENDING, m_expected, m_expected_crc))
    {
        NRF_LOG_ERROR("OTA: failed to write pending state.");
        reset_ram_state();
        return false;
    }

    NRF_LOG_INFO("OTA: image verified (%u bytes, crc=0x%08X), resetting.",
                 (unsigned)m_expected, (unsigned)m_expected_crc);
    m_state = WC_OTA_STATE_RESETTING;
    m_reset_start = app_timer_cnt_get();
    return true;
}

void wc_ota_abort(void)
{
    if (m_state == WC_OTA_STATE_RESETTING)
    {
        return;
    }
    if (m_state != WC_OTA_STATE_IDLE)
    {
        NRF_LOG_WARNING("OTA: upload aborted.");
    }
    reset_ram_state();
}

void wc_ota_request_abort(void)
{
    if (m_state != WC_OTA_STATE_IDLE)
    {
        m_abort_req = true;
    }
}

void wc_ota_process(void)
{
    if (m_abort_req && (m_state != WC_OTA_STATE_IDLE) &&
        (m_state != WC_OTA_STATE_RESETTING))
    {
        wc_ota_abort();
        return;
    }

    if (m_state == WC_OTA_STATE_RECEIVING)
    {
        ota_drain_ring(false);

        if (!m_error && (m_written >= m_log_next))
        {
            NRF_LOG_INFO("OTA: data %u/%u bytes.",
                         (unsigned)m_written, (unsigned)m_expected);
            m_log_next += 4096UL;
        }
    }
    else if (m_state == WC_OTA_STATE_RESETTING)
    {
        if ((uint32_t)(app_timer_cnt_get() - m_reset_start) >=
            APP_TIMER_TICKS(WC_OTA_RESET_DELAY_MS))
        {
            NRF_LOG_INFO("OTA: rebooting to bootloader.");
            NRF_LOG_FINAL_FLUSH();
            NVIC_SystemReset();
        }
    }
}

bool wc_ota_active(void)
{
    return (m_state != WC_OTA_STATE_IDLE);
}

uint32_t wc_ota_received(void)
{
    return m_accepted;
}

uint32_t wc_ota_expected(void)
{
    return m_expected;
}
