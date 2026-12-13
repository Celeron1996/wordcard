#include "wc_book.h"

#include <stdio.h>
#include <string.h>

#include "app_timer.h"
#include "nrf_log.h"

#include "wc_font.h"
#include "wc_store.h"

#define WC_BOOK_LEGACY      "book.bin"
#define WC_BOOK_CFG         "bookcfg"
#define WC_BOOK_CFG_SIZE    6U
#define WC_BOOK_HEADER      12U
#define WC_BOOK_VERSION     1U

static uint8_t m_package[WC_BOOK_MAX_PACKAGE];
static wc_word_t m_words[WC_BOOK_MAX_WORDS];
static wc_glyph_t m_glyphs[WC_BOOK_MAX_GLYPHS];
static wc_wordbook_t m_book;
static wc_font_t m_font;
static bool m_uploaded;

static uint8_t m_slot_mask;
static uint8_t m_active_slot = 0xFFU;

static bool m_upload_active;
static uint8_t m_upload_slot;
static uint16_t m_upload_expected;
static uint16_t m_upload_length;


static uint16_t get_u16(const uint8_t * p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}


static uint32_t get_u32(const uint8_t * p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}


static void slot_name(uint8_t slot, bool temporary, char * name, size_t size)
{
    snprintf(name, size, "book%u.%s", (unsigned)slot, temporary ? "tmp" : "bin");
}


static bool parse_package(uint32_t length)
{
    if (length < WC_BOOK_HEADER)
    {
        return false;
    }

    if ((m_package[0] != 'W') || (m_package[1] != 'C') ||
        (m_package[2] != 'B') || (m_package[3] != '1'))
    {
        return false;
    }

    if (get_u16(&m_package[4]) != WC_BOOK_VERSION)
    {
        return false;
    }

    uint16_t word_count = get_u16(&m_package[6]);
    uint16_t glyph_count = get_u16(&m_package[8]);

    if ((word_count == 0U) || (word_count > WC_BOOK_MAX_WORDS) ||
        (glyph_count > WC_BOOK_MAX_GLYPHS))
    {
        return false;
    }

    const uint8_t * p = &m_package[WC_BOOK_HEADER];
    const uint8_t * end = &m_package[length];

    for (uint16_t i = 0; i < word_count; i++)
    {
        const char * fields[3];

        for (uint8_t field = 0; field < 3U; field++)
        {
            if (p >= end)
            {
                return false;
            }

            const uint8_t * nul = memchr(p, 0, (size_t)(end - p));

            if (nul == NULL)
            {
                return false;
            }

            fields[field] = (const char *)p;
            p = nul + 1;
        }

        if ((fields[0][0] == '\0') || (fields[2][0] == '\0'))
        {
            return false;
        }

        m_words[i].word = fields[0];
        m_words[i].phonetic = fields[1];
        m_words[i].meaning = fields[2];
    }

    uint32_t previous_cp = 0;

    for (uint16_t i = 0; i < glyph_count; i++)
    {
        if ((uint32_t)(end - p) < 8U)
        {
            return false;
        }

        uint32_t cp = get_u32(p);
        uint8_t width = p[4];
        uint8_t height = p[5];
        uint8_t advance = p[6];

        if ((cp == 0U) || (cp <= previous_cp) ||
            (width == 0U) || (height == 0U) ||
            (width > 32U) || (height > 32U) || (advance == 0U))
        {
            return false;
        }

        uint32_t bitmap_size = (uint32_t)((width + 7U) / 8U) * height;

        if ((uint32_t)(end - p - 8) < bitmap_size)
        {
            return false;
        }

        uint32_t offset = (uint32_t)((p + 8) - m_package);

        if (offset > 0xFFFFU)
        {
            return false;
        }

        m_glyphs[i].codepoint = cp;
        m_glyphs[i].width = width;
        m_glyphs[i].height = height;
        m_glyphs[i].advance = advance;
        m_glyphs[i].offset = (uint16_t)offset;
        previous_cp = cp;
        p += 8U + bitmap_size;
    }

    m_book.title = "Uploaded";
    m_book.words = m_words;
    m_book.count = word_count;

    m_font.glyphs = m_glyphs;
    m_font.count = glyph_count;
    m_font.bitmap = m_package;

    return true;
}


static void apply_book(void)
{
    m_uploaded = true;
    wc_font_set_cn16_overlay((m_font.count > 0U) ? &m_font : NULL);
}


static void clear_book(void)
{
    m_uploaded = false;
    wc_font_set_cn16_overlay(NULL);
}


static bool save_cfg(void)
{
    uint8_t cfg[WC_BOOK_CFG_SIZE];
    cfg[0] = 'W';
    cfg[1] = 'B';
    cfg[2] = 'K';
    cfg[3] = '1';
    cfg[4] = m_slot_mask;
    cfg[5] = m_active_slot;

    return wc_store_write_file(WC_BOOK_CFG, cfg, sizeof(cfg));
}


static bool load_cfg(void)
{
    uint8_t cfg[WC_BOOK_CFG_SIZE];
    uint32_t length = 0;

    if (!wc_store_read_file(WC_BOOK_CFG, cfg, sizeof(cfg), &length) ||
        (length != sizeof(cfg)) ||
        (cfg[0] != 'W') || (cfg[1] != 'B') || (cfg[2] != 'K') || (cfg[3] != '1'))
    {
        return false;
    }

    m_slot_mask = cfg[4] & 0x0FU;
    m_active_slot = cfg[5];

    return true;
}


static bool load_slot(uint8_t slot)
{
    if (slot >= WC_BOOK_SLOT_COUNT)
    {
        return false;
    }

    char name[16];
    uint32_t length = 0;
    slot_name(slot, false, name, sizeof(name));

    if (!wc_store_read_file(name, m_package, sizeof(m_package), &length) ||
        !parse_package(length))
    {
        return false;
    }

    apply_book();
    m_active_slot = slot;
    return true;
}


void wc_book_init(void)
{
    clear_book();
    m_upload_active = false;
    m_slot_mask = 0;
    m_active_slot = 0xFFU;

    if (!wc_store_ready())
    {
        NRF_LOG_INFO("BOOK: no filesystem, using demo book.");
        return;
    }

    /* Migrate the first single-book firmware file to slot 0. */
    uint32_t length = 0;

    if (wc_store_read_file(WC_BOOK_LEGACY, m_package, sizeof(m_package), &length) &&
        parse_package(length))
    {
        uint8_t probe;
        uint32_t probe_len = 0;
        bool slot0_exists = wc_store_read_file("book0.bin", &probe, 1, &probe_len);

        if (!slot0_exists)
        {
            (void)wc_store_rename_file(WC_BOOK_LEGACY, "book0.bin");
        }

        apply_book();
        m_slot_mask |= 1U;
        m_active_slot = 0;
        (void)save_cfg();
        NRF_LOG_INFO("BOOK: migrated single-book file to slot 0.");
        return;
    }

    if (load_cfg())
    {
        if ((m_active_slot < WC_BOOK_SLOT_COUNT) &&
            ((m_slot_mask & (1U << m_active_slot)) != 0U) &&
            load_slot(m_active_slot))
        {
            NRF_LOG_INFO("BOOK: loaded slot %u, %u words, %u glyphs.",
                         (unsigned)m_active_slot,
                         (unsigned)m_book.count, (unsigned)m_font.count);
            return;
        }

        for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
        {
            if ((m_slot_mask & (1U << slot)) != 0U)
            {
                if (load_slot(slot))
                {
                    (void)save_cfg();
                    NRF_LOG_INFO("BOOK: loaded fallback slot %u.", (unsigned)slot);
                    return;
                }

                m_slot_mask &= (uint8_t)~(1U << slot);
            }
        }
    }

    clear_book();
    m_slot_mask = 0;
    m_active_slot = 0xFFU;
    (void)save_cfg();
    NRF_LOG_INFO("BOOK: no uploaded book, using demo.");
}


const wc_wordbook_t * wc_book_active(void)
{
    return m_uploaded ? &m_book : &wc_demo_book;
}


const wc_font_t * wc_book_cn16_font(void)
{
    return m_uploaded ? &m_font : NULL;
}


bool wc_book_begin_upload(uint8_t slot, uint16_t total_len)
{
    if ((slot >= WC_BOOK_SLOT_COUNT) ||
        (total_len < WC_BOOK_HEADER) || (total_len > WC_BOOK_MAX_PACKAGE))
    {
        return false;
    }

    m_upload_slot = slot;
    m_upload_expected = total_len;
    m_upload_length = 0;
    m_upload_active = true;
    NRF_LOG_INFO("BOOK: upload slot %u begin, %u bytes.",
                 (unsigned)slot, (unsigned)total_len);
    return true;
}


bool wc_book_append_chunk(const uint8_t * data, uint16_t len)
{
    if (!m_upload_active || (data == NULL) || (len == 0U) ||
        ((uint32_t)m_upload_length + len > m_upload_expected))
    {
        return false;
    }

    memcpy(&m_package[m_upload_length], data, len);
    m_upload_length = (uint16_t)(m_upload_length + len);
    return true;
}


void wc_book_abort_upload(void)
{
    m_upload_active = false;
    m_upload_length = 0;
    m_upload_expected = 0;
    NRF_LOG_WARNING("BOOK: upload aborted.");
}


bool wc_book_finish_upload(void)
{
    if (!m_upload_active || (m_upload_length != m_upload_expected))
    {
        wc_book_abort_upload();
        return false;
    }

    uint32_t started = app_timer_cnt_get();
    m_upload_active = false;

    if (!parse_package(m_upload_length))
    {
        NRF_LOG_ERROR("BOOK: package parse failed.");
        wc_book_init();
        return false;
    }

    char tmp_name[16];
    char slot_file[16];
    slot_name(m_upload_slot, true, tmp_name, sizeof(tmp_name));
    slot_name(m_upload_slot, false, slot_file, sizeof(slot_file));

    if (!wc_store_write_file(tmp_name, m_package, m_upload_length) ||
        !wc_store_rename_file(tmp_name, slot_file))
    {
        NRF_LOG_ERROR("BOOK: save slot %u failed.", (unsigned)m_upload_slot);
        (void)wc_store_remove_file(tmp_name);
        wc_book_init();
        return false;
    }

    apply_book();
    m_active_slot = m_upload_slot;
    m_slot_mask |= (uint8_t)(1U << m_upload_slot);
    (void)save_cfg();

    uint32_t elapsed = app_timer_cnt_diff_compute(app_timer_cnt_get(), started);
    NRF_LOG_INFO("BOOK: uploaded slot %u, %u words, %u glyphs (%u ms).",
                 (unsigned)m_active_slot,
                 (unsigned)m_book.count, (unsigned)m_font.count,
                 (unsigned)(((uint64_t)elapsed * 1000U) / APP_TIMER_TICKS(1000)));
    return true;
}


bool wc_book_select(uint8_t slot)
{
    if ((slot >= WC_BOOK_SLOT_COUNT) ||
        ((m_slot_mask & (1U << slot)) == 0U) ||
        !load_slot(slot))
    {
        return false;
    }

    (void)save_cfg();
    NRF_LOG_INFO("BOOK: selected slot %u.", (unsigned)slot);
    return true;
}


bool wc_book_delete(uint8_t slot)
{
    if ((slot >= WC_BOOK_SLOT_COUNT) ||
        ((m_slot_mask & (1U << slot)) == 0U))
    {
        return false;
    }

    char name[16];
    slot_name(slot, false, name, sizeof(name));
    (void)wc_store_remove_file(name);
    m_slot_mask &= (uint8_t)~(1U << slot);

    if (m_active_slot == slot)
    {
        clear_book();
        m_active_slot = 0xFFU;

        for (uint8_t next = 0; next < WC_BOOK_SLOT_COUNT; next++)
        {
            if ((m_slot_mask & (1U << next)) != 0U)
            {
                if (load_slot(next))
                {
                    break;
                }
                m_slot_mask &= (uint8_t)~(1U << next);
            }
        }
    }

    (void)save_cfg();
    NRF_LOG_INFO("BOOK: deleted slot %u.", (unsigned)slot);
    return true;
}


void wc_book_list(uint8_t * mask, uint8_t * active_slot)
{
    if (mask != NULL)
    {
        *mask = m_slot_mask;
    }
    if (active_slot != NULL)
    {
        *active_slot = m_active_slot;
    }
}


bool wc_book_upload_active(void)
{
    return m_upload_active;
}


uint16_t wc_book_upload_received(void)
{
    return m_upload_length;
}
