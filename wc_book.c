#include "wc_book.h"

#include <stdio.h>
#include <string.h>

#include "app_timer.h"
#include "nrf_log.h"

#include "wc_font.h"
#include "wc_store.h"

#define WC_BOOK_LEGACY      "book.bin"
#define WC_BOOK_HEADER      12U
#define WC_BOOK_VERSION_BASIC 1U
#define WC_BOOK_VERSION_TITLE 2U
#define WC_BOOK_TITLE_SCAN_MAX 256U

#define WC_STREAM_BUF_SIZE  64U
#define WC_GLYPH_MAX_BYTES  128U /* 32x32 1bpp */

typedef struct
{
    lfs_file_t file;
    uint8_t    buf[WC_STREAM_BUF_SIZE];
    uint32_t   buf_pos;
    uint32_t   buf_len;
    bool       open;
} book_stream_t;

typedef struct
{
    uint16_t word_count;
    uint16_t glyph_count;
} book_header_t;

typedef struct
{
    bool     active;
    uint16_t remaining;
    uint32_t cp;
    uint32_t prev_cp;
    uint8_t  width;
    uint8_t  height;
    uint8_t  advance;
    uint32_t bitmap_size;
} glyph_cursor_t;

static uint8_t m_package[WC_BOOK_MAX_PACKAGE];
static wc_word_t m_words[WC_BOOK_MAX_TOTAL_WORDS];
static wc_glyph_t m_glyphs[WC_BOOK_MAX_TOTAL_GLYPHS];
static wc_wordbook_t m_book;
static wc_font_t m_font;
static bool m_uploaded;

/* m_slot_mask contains every slot file currently stored on flash. */
static uint8_t m_slot_mask;
static char m_slot_titles[WC_BOOK_SLOT_COUNT][WC_BOOK_TITLE_MAX + 1U];

static bool m_upload_active;
static uint8_t m_upload_slot;
static uint16_t m_upload_expected;
static uint16_t m_upload_length;

static book_stream_t m_streams[WC_BOOK_SLOT_COUNT];


static uint16_t get_u16(const uint8_t * p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}


static uint32_t get_u32(const uint8_t * p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}


static void put_u16(uint8_t * p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}


static void put_u32(uint8_t * p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}


static void slot_name(uint8_t slot, bool temporary, char * name, size_t size)
{
    snprintf(name, size, "book%u.%s", (unsigned)slot, temporary ? "tmp" : "bin");
}


static uint8_t popcount4(uint8_t mask)
{
    uint8_t count = 0;

    for (uint8_t i = 0; i < WC_BOOK_SLOT_COUNT; i++)
    {
        if ((mask & (1U << i)) != 0U)
        {
            count++;
        }
    }
    return count;
}


static uint16_t utf8_copy_trunc(char * dst, uint16_t dst_size,
                                const char * src, uint32_t src_len)
{
    uint32_t i = 0;
    uint32_t o = 0;

    if ((dst == NULL) || (dst_size == 0U))
    {
        return 0U;
    }

    while (i < src_len)
    {
        uint8_t c = (uint8_t)src[i];
        uint32_t char_len;

        if (c < 0x80U)
        {
            char_len = 1U;
        }
        else if ((c & 0xE0U) == 0xC0U)
        {
            char_len = 2U;
        }
        else if ((c & 0xF0U) == 0xE0U)
        {
            char_len = 3U;
        }
        else if ((c & 0xF8U) == 0xF0U)
        {
            char_len = 4U;
        }
        else
        {
            char_len = 1U; /* Invalid lead byte: copy it alone. */
        }

        if (char_len > (src_len - i))
        {
            char_len = src_len - i;
        }

        if ((o + char_len) > (uint32_t)(dst_size - 1U))
        {
            break;
        }

        memcpy(&dst[o], &src[i], char_len);
        o += char_len;
        i += char_len;
    }

    dst[o] = '\0';
    return (uint16_t)o;
}


static bool parse_package(uint32_t length, uint16_t max_words,
                          uint16_t max_glyphs, char * title_out,
                          uint16_t title_out_size)
{
    if (title_out != NULL)
    {
        title_out[0] = '\0';
    }

    if (length < WC_BOOK_HEADER)
    {
        return false;
    }

    if ((m_package[0] != 'W') || (m_package[1] != 'C') ||
        (m_package[2] != 'B') || (m_package[3] != '1'))
    {
        return false;
    }

    uint16_t version = get_u16(&m_package[4]);

    if ((version != WC_BOOK_VERSION_BASIC) &&
        (version != WC_BOOK_VERSION_TITLE))
    {
        return false;
    }

    uint16_t word_count = get_u16(&m_package[6]);
    uint16_t glyph_count = get_u16(&m_package[8]);

    if ((word_count == 0U) || (word_count > max_words) ||
        (glyph_count > max_glyphs))
    {
        return false;
    }

    const uint8_t * p = &m_package[WC_BOOK_HEADER];
    const uint8_t * end = &m_package[length];

    if (version == WC_BOOK_VERSION_TITLE)
    {
        const uint8_t * nul = memchr(p, 0, (size_t)(end - p));

        if (nul == NULL)
        {
            return false;
        }

        if ((title_out != NULL) && (title_out_size > 0U))
        {
            (void)utf8_copy_trunc(title_out, title_out_size,
                                  (const char *)p,
                                  (uint32_t)(nul - p));
        }

        p = nul + 1;
    }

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


static void clear_book(void)
{
    m_uploaded = false;
    wc_font_set_cn16_overlay(NULL);
}


static void stream_close(book_stream_t * s)
{
    if (s->open)
    {
        (void)wc_store_file_close(&s->file);
        s->open = false;
    }
}


static void streams_close_all(void)
{
    for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
    {
        stream_close(&m_streams[slot]);
    }
}


static bool stream_open(book_stream_t * s, const char * name)
{
    memset(s, 0, sizeof(*s));

    if (!wc_store_file_open_read(name, &s->file))
    {
        return false;
    }

    if (wc_store_file_size(&s->file) <= 0)
    {
        (void)wc_store_file_close(&s->file);
        return false;
    }

    s->open = true;
    return true;
}


static bool stream_read(book_stream_t * s, void * dst, uint32_t len)
{
    uint8_t * out = (uint8_t *)dst;

    while (len > 0U)
    {
        if (s->buf_pos >= s->buf_len)
        {
            int got = wc_store_file_read(&s->file, s->buf, sizeof(s->buf));

            if (got <= 0)
            {
                return false;
            }

            s->buf_pos = 0U;
            s->buf_len = (uint32_t)got;
        }

        uint32_t avail = s->buf_len - s->buf_pos;
        uint32_t take = (len < avail) ? len : avail;

        memcpy(out, &s->buf[s->buf_pos], take);
        out += take;
        s->buf_pos += take;
        len -= take;
    }

    return true;
}


static bool read_book_header(book_stream_t * s, book_header_t * header)
{
    uint8_t hdr[WC_BOOK_HEADER];

    if (!stream_read(s, hdr, sizeof(hdr)))
    {
        return false;
    }

    if ((hdr[0] != 'W') || (hdr[1] != 'C') ||
        (hdr[2] != 'B') || (hdr[3] != '1'))
    {
        return false;
    }

    uint16_t version = get_u16(&hdr[4]);

    if ((version != WC_BOOK_VERSION_BASIC) &&
        (version != WC_BOOK_VERSION_TITLE))
    {
        return false;
    }

    if (version == WC_BOOK_VERSION_TITLE)
    {
        uint32_t title_len = 0;

        for (;;)
        {
            uint8_t byte;

            if (!stream_read(s, &byte, 1U) ||
                (++title_len > WC_BOOK_TITLE_SCAN_MAX))
            {
                return false;
            }

            if (byte == 0U)
            {
                break;
            }
        }
    }

    uint16_t words = get_u16(&hdr[6]);
    uint16_t glyphs = get_u16(&hdr[8]);

    if ((words == 0U) || (words > WC_BOOK_MAX_WORDS) ||
        (glyphs > WC_BOOK_MAX_GLYPHS))
    {
        return false;
    }

    header->word_count = words;
    header->glyph_count = glyphs;
    return true;
}


static bool copy_field_to_package(book_stream_t * s, uint32_t * out_pos,
                                  bool * nonempty)
{
    bool any = false;

    for (;;)
    {
        uint8_t byte;

        if (!stream_read(s, &byte, 1U))
        {
            return false;
        }

        if (*out_pos >= WC_BOOK_MAX_PACKAGE)
        {
            return false;
        }

        m_package[(*out_pos)++] = byte;

        if (byte == 0U)
        {
            break;
        }

        any = true;
    }

    if (nonempty != NULL)
    {
        *nonempty = any;
    }
    return true;
}


static bool skip_field(book_stream_t * s)
{
    for (;;)
    {
        uint8_t byte;

        if (!stream_read(s, &byte, 1U))
        {
            return false;
        }

        if (byte == 0U)
        {
            return true;
        }
    }
}


static bool read_glyph_header(book_stream_t * s, glyph_cursor_t * cursor)
{
    uint8_t hdr[8];

    if (!stream_read(s, hdr, sizeof(hdr)))
    {
        return false;
    }

    uint32_t cp = get_u32(hdr);
    uint8_t width = hdr[4];
    uint8_t height = hdr[5];
    uint8_t advance = hdr[6];

    if ((cp == 0U) || (width == 0U) || (height == 0U) ||
        (width > 32U) || (height > 32U) || (advance == 0U))
    {
        return false;
    }

    cursor->cp = cp;
    cursor->width = width;
    cursor->height = height;
    cursor->advance = advance;
    cursor->bitmap_size = (uint32_t)((width + 7U) / 8U) * height;

    return cursor->bitmap_size <= WC_GLYPH_MAX_BYTES;
}


static bool build_merged_package(uint8_t mask, uint32_t * out_len)
{
    uint32_t pos = WC_BOOK_HEADER;
    uint16_t total_words = 0;
    uint16_t total_glyphs = 0;

    streams_close_all();

    /* Pass 1: append all words, in slot order. */
    for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
    {
        if ((mask & (1U << slot)) == 0U)
        {
            continue;
        }

        char name[16];
        slot_name(slot, false, name, sizeof(name));

        book_stream_t * s = &m_streams[slot];
        book_header_t header;

        if (!stream_open(s, name) || !read_book_header(s, &header))
        {
            streams_close_all();
            return false;
        }

        for (uint16_t w = 0; w < header.word_count; w++)
        {
            bool nonempty[3] = { false, false, false };

            for (uint8_t field = 0; field < 3U; field++)
            {
                if (!copy_field_to_package(s, &pos, &nonempty[field]))
                {
                    streams_close_all();
                    return false;
                }
            }

            if (!nonempty[0] || !nonempty[2])
            {
                streams_close_all();
                return false;
            }

            total_words++;
            if (total_words > WC_BOOK_MAX_TOTAL_WORDS)
            {
                streams_close_all();
                return false;
            }
        }

        stream_close(s);
    }

    if (total_words == 0U)
    {
        streams_close_all();
        return false;
    }

    /* Pass 2: merge per-slot sorted glyph tables into one sorted table. */
    glyph_cursor_t cursors[WC_BOOK_SLOT_COUNT];
    memset(cursors, 0, sizeof(cursors));

    for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
    {
        if ((mask & (1U << slot)) == 0U)
        {
            continue;
        }

        char name[16];
        slot_name(slot, false, name, sizeof(name));

        book_stream_t * s = &m_streams[slot];
        book_header_t header;

        if (!stream_open(s, name) || !read_book_header(s, &header))
        {
            streams_close_all();
            return false;
        }

        if (header.glyph_count == 0U)
        {
            stream_close(s);
            continue;
        }

        bool ok = true;

        for (uint16_t w = 0; ok && (w < header.word_count); w++)
        {
            for (uint8_t field = 0; ok && (field < 3U); field++)
            {
                ok = skip_field(s);
            }
        }

        if (!ok || !read_glyph_header(s, &cursors[slot]))
        {
            streams_close_all();
            return false;
        }

        cursors[slot].remaining = header.glyph_count;
        cursors[slot].prev_cp = cursors[slot].cp;
        cursors[slot].active = true;
    }

    uint8_t bitmap[WC_GLYPH_MAX_BYTES];

    for (;;)
    {
        bool found = false;
        uint32_t min_cp = 0;

        for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
        {
            if (!cursors[slot].active)
            {
                continue;
            }

            if (!found || (cursors[slot].cp < min_cp))
            {
                min_cp = cursors[slot].cp;
                found = true;
            }
        }

        if (!found)
        {
            break;
        }

        uint8_t owner = 0;

        for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
        {
            if (cursors[slot].active && (cursors[slot].cp == min_cp))
            {
                owner = slot;
                break;
            }
        }

        glyph_cursor_t * oc = &cursors[owner];

        if (!stream_read(&m_streams[owner], bitmap, oc->bitmap_size))
        {
            streams_close_all();
            return false;
        }

        if (((uint32_t)pos + 8U + oc->bitmap_size > WC_BOOK_MAX_PACKAGE) ||
            (total_glyphs >= WC_BOOK_MAX_TOTAL_GLYPHS))
        {
            streams_close_all();
            return false;
        }

        put_u32(&m_package[pos], min_cp);
        m_package[pos + 4U] = oc->width;
        m_package[pos + 5U] = oc->height;
        m_package[pos + 6U] = oc->advance;
        m_package[pos + 7U] = 0U;
        memcpy(&m_package[pos + 8U], bitmap, oc->bitmap_size);
        pos += 8U + oc->bitmap_size;
        total_glyphs++;

        for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
        {
            glyph_cursor_t * c = &cursors[slot];

            if (!c->active || (c->cp != min_cp))
            {
                continue;
            }

            if (slot != owner)
            {
                if (!stream_read(&m_streams[slot], bitmap, c->bitmap_size))
                {
                    streams_close_all();
                    return false;
                }
            }

            c->remaining--;

            if (c->remaining == 0U)
            {
                c->active = false;
                stream_close(&m_streams[slot]);
            }
            else
            {
                if (!read_glyph_header(&m_streams[slot], c) ||
                    (c->cp <= c->prev_cp))
                {
                    streams_close_all();
                    return false;
                }
                c->prev_cp = c->cp;
            }
        }
    }

    streams_close_all();

    m_package[0] = 'W';
    m_package[1] = 'C';
    m_package[2] = 'B';
    m_package[3] = '1';
    put_u16(&m_package[4], WC_BOOK_VERSION_BASIC);
    put_u16(&m_package[6], total_words);
    put_u16(&m_package[8], total_glyphs);
    put_u16(&m_package[10], 0U);

    *out_len = pos;
    return true;
}


static bool rebuild_deck(uint8_t mask)
{
    uint32_t length = 0;

    if (!build_merged_package(mask, &length))
    {
        return false;
    }

    if (!parse_package(length, (uint16_t)WC_BOOK_MAX_TOTAL_WORDS,
                       (uint16_t)WC_BOOK_MAX_TOTAL_GLYPHS, NULL, 0U))
    {
        return false;
    }

    m_uploaded = true;
    wc_font_set_cn16_overlay((m_font.count > 0U) ? &m_font : NULL);
    return true;
}


static bool file_nonempty(const char * name)
{
    lfs_file_t file;

    if (!wc_store_file_open_read(name, &file))
    {
        return false;
    }

    int32_t size = wc_store_file_size(&file);

    (void)wc_store_file_close(&file);

    return size > 0;
}


static bool slot_file_exists(uint8_t slot)
{
    char name[16];

    slot_name(slot, false, name, sizeof(name));
    return file_nonempty(name);
}


static uint8_t read_slot_word_count(uint8_t slot)
{
    char name[16];
    uint8_t hdr[WC_BOOK_HEADER];
    lfs_file_t file;

    slot_name(slot, false, name, sizeof(name));

    if (!wc_store_file_open_read(name, &file))
    {
        return 0U;
    }

    int got = wc_store_file_read(&file, hdr, sizeof(hdr));
    (void)wc_store_file_close(&file);

    if (got != (int)sizeof(hdr))
    {
        return 0U;
    }

    if ((hdr[0] != 'W') || (hdr[1] != 'C') ||
        (hdr[2] != 'B') || (hdr[3] != '1'))
    {
        return 0U;
    }

    uint16_t version = get_u16(&hdr[4]);

    if ((version != WC_BOOK_VERSION_BASIC) &&
        (version != WC_BOOK_VERSION_TITLE))
    {
        return 0U;
    }

    uint16_t count = get_u16(&hdr[6]);

    if ((count == 0U) || (count > WC_BOOK_MAX_WORDS))
    {
        return 0U;
    }

    return (uint8_t)count;
}


static void read_slot_title(uint8_t slot, char * out, uint16_t out_size)
{
    char name[16];
    uint8_t buf[WC_BOOK_HEADER + WC_BOOK_TITLE_SCAN_MAX + 1U];
    lfs_file_t file;

    if (out_size > 0U)
    {
        out[0] = '\0';
    }

    slot_name(slot, false, name, sizeof(name));

    if (!wc_store_file_open_read(name, &file))
    {
        return;
    }

    int got = wc_store_file_read(&file, buf, sizeof(buf));
    (void)wc_store_file_close(&file);

    if ((got < (int)WC_BOOK_HEADER) ||
        (buf[0] != 'W') || (buf[1] != 'C') ||
        (buf[2] != 'B') || (buf[3] != '1') ||
        (get_u16(&buf[4]) != WC_BOOK_VERSION_TITLE))
    {
        return;
    }

    const uint8_t * title = &buf[WC_BOOK_HEADER];
    const uint8_t * end = &buf[got];
    const uint8_t * nul = memchr(title, 0, (size_t)(end - title));

    if ((nul != NULL) && (out_size > 0U))
    {
        (void)utf8_copy_trunc(out, out_size, (const char *)title,
                              (uint32_t)(nul - title));
    }
}


void wc_book_init(void)
{
    clear_book();
    m_upload_active = false;
    m_slot_mask = 0U;
    memset(m_slot_titles, 0, sizeof(m_slot_titles));

    if (!wc_store_ready())
    {
        NRF_LOG_INFO("BOOK: no filesystem, using demo book.");
        return;
    }

    /* Migrate the legacy single-book file to slot 0. */
    if (file_nonempty(WC_BOOK_LEGACY) && !slot_file_exists(0U))
    {
        if (wc_store_rename_file(WC_BOOK_LEGACY, "book0.bin"))
        {
            NRF_LOG_INFO("BOOK: migrated single-book file to slot 0.");
        }
    }

    uint8_t mask = 0U;

    for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
    {
        if (!slot_file_exists(slot))
        {
            continue;
        }

        uint8_t candidate = (uint8_t)(mask | (1U << slot));

        if (rebuild_deck(candidate))
        {
            mask = candidate;
        }
        else
        {
            NRF_LOG_WARNING("BOOK: slot %u skipped (invalid or capacity).",
                            (unsigned)slot);
        }
    }

    m_slot_mask = mask;

    if (mask == 0U)
    {
        clear_book();
        NRF_LOG_INFO("BOOK: no uploaded books, using demo.");
        return;
    }

    if (!rebuild_deck(mask))
    {
        clear_book();
        m_slot_mask = 0U;
        NRF_LOG_ERROR("BOOK: failed to build merged deck, using demo.");
        return;
    }

    for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
    {
        if ((mask & (1U << slot)) != 0U)
        {
            read_slot_title(slot, m_slot_titles[slot],
                            (uint16_t)sizeof(m_slot_titles[slot]));
        }
    }

    NRF_LOG_INFO("BOOK: merged %u book(s): %u words, %u glyphs.",
                 (unsigned)popcount4(mask),
                 (unsigned)m_book.count, (unsigned)m_font.count);
}


const wc_wordbook_t * wc_book_active(void)
{
    return m_uploaded ? &m_book : &wc_demo_book;
}


const wc_font_t * wc_book_cn16_font(void)
{
    return m_uploaded ? &m_font : NULL;
}


bool wc_book_begin_upload(uint16_t total_len)
{
    if ((total_len < WC_BOOK_HEADER) || (total_len > WC_BOOK_MAX_PACKAGE))
    {
        return false;
    }

    uint8_t slot = 0U;

    while ((slot < WC_BOOK_SLOT_COUNT) &&
           ((m_slot_mask & (1U << slot)) != 0U))
    {
        slot++;
    }

    if (slot >= WC_BOOK_SLOT_COUNT)
    {
        NRF_LOG_WARNING("BOOK: no free slot for upload.");
        return false;
    }

    m_upload_slot = slot;
    m_upload_expected = total_len;
    m_upload_length = 0U;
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
    m_upload_length = 0U;
    m_upload_expected = 0U;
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
    char title[WC_BOOK_TITLE_MAX + 1U];

    if (!parse_package(m_upload_length, (uint16_t)WC_BOOK_MAX_WORDS,
                       (uint16_t)WC_BOOK_MAX_GLYPHS,
                       title, (uint16_t)sizeof(title)))
    {
        NRF_LOG_ERROR("BOOK: package parse failed.");
        if (m_slot_mask != 0U)
        {
            (void)rebuild_deck(m_slot_mask);
        }
        else
        {
            clear_book();
        }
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
        if (m_slot_mask != 0U)
        {
            (void)rebuild_deck(m_slot_mask);
        }
        else
        {
            clear_book();
        }
        return false;
    }

    uint8_t new_mask = (uint8_t)(m_slot_mask | (1U << m_upload_slot));

    if (!rebuild_deck(new_mask))
    {
        NRF_LOG_ERROR("BOOK: merged capacity exceeded, rejecting upload.");
        (void)wc_store_remove_file(slot_file);
        if (m_slot_mask != 0U)
        {
            (void)rebuild_deck(m_slot_mask);
        }
        else
        {
            clear_book();
        }
        return false;
    }

    m_slot_mask = new_mask;
    memcpy(m_slot_titles[m_upload_slot], title, sizeof(title));

    uint32_t elapsed = app_timer_cnt_diff_compute(app_timer_cnt_get(), started);
    NRF_LOG_INFO("BOOK: uploaded slot %u \"%s\", total %u words, %u glyphs (%u ms).",
                 (unsigned)m_upload_slot, m_slot_titles[m_upload_slot],
                 (unsigned)m_book.count, (unsigned)m_font.count,
                 (unsigned)(((uint64_t)elapsed * 1000U) / APP_TIMER_TICKS(1000)));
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

    if (!wc_store_remove_file(name))
    {
        NRF_LOG_ERROR("BOOK: delete slot %u failed.", (unsigned)slot);
        return false;
    }

    uint8_t new_mask = (uint8_t)(m_slot_mask & (uint8_t)~(1U << slot));
    m_slot_mask = new_mask;
    memset(m_slot_titles[slot], 0, sizeof(m_slot_titles[slot]));

    if (new_mask == 0U)
    {
        clear_book();
        NRF_LOG_INFO("BOOK: deleted slot %u, no books remain.", (unsigned)slot);
    }
    else if (!rebuild_deck(new_mask))
    {
        NRF_LOG_ERROR("BOOK: rebuild after delete failed.");
        clear_book();
    }
    else
    {
        NRF_LOG_INFO("BOOK: deleted slot %u, %u book(s), %u words.",
                     (unsigned)slot,
                     (unsigned)popcount4(new_mask),
                     (unsigned)m_book.count);
    }
    return true;
}


void wc_book_list(uint8_t * mask, uint8_t * word_counts)
{
    if (mask != NULL)
    {
        *mask = m_slot_mask;
    }

    if (word_counts != NULL)
    {
        memset(word_counts, 0, WC_BOOK_SLOT_COUNT);

        for (uint8_t slot = 0; slot < WC_BOOK_SLOT_COUNT; slot++)
        {
            if ((m_slot_mask & (1U << slot)) != 0U)
            {
                word_counts[slot] = read_slot_word_count(slot);
            }
        }
    }
}


uint16_t wc_book_copy_title(uint8_t slot, char * out, uint16_t out_size)
{
    if ((out == NULL) || (out_size == 0U))
    {
        return 0U;
    }

    out[0] = '\0';

    if ((slot >= WC_BOOK_SLOT_COUNT) ||
        ((m_slot_mask & (1U << slot)) == 0U))
    {
        return 0U;
    }

    return utf8_copy_trunc(out, out_size, m_slot_titles[slot],
                           (uint32_t)strlen(m_slot_titles[slot]));
}


bool wc_book_upload_active(void)
{
    return m_upload_active;
}


uint16_t wc_book_upload_received(void)
{
    return m_upload_length;
}
