#include "wc_book.h"

#include <stdio.h>
#include <string.h>

#include "app_timer.h"
#include "nrf_log.h"

#include "wc_font.h"
#include "wc_store.h"

#define WC_BOOK_LEGACY         "book.bin"
#define WC_BOOK_HEADER         12U
#define WC_BOOK_VERSION_BASIC  1U
#define WC_BOOK_VERSION_TITLE  2U
#define WC_BOOK_TITLE_SCAN_MAX 256U
#define WC_BOOK_ID_MAX         0xFFFEU

#define WC_STREAM_BUF_SIZE     64U
#define WC_GLYPH_MAX_BYTES     128U /* 32x32 1bpp */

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
    uint32_t cp;
    uint8_t  width;
    uint8_t  height;
    uint8_t  advance;
    uint32_t bitmap_size;
} glyph_cursor_t;

typedef struct
{
    uint32_t pos;
    uint16_t total_words;
    bool     ok;
} words_build_ctx_t;

typedef struct
{
    uint32_t pos;
    uint16_t total_glyphs;
    bool     ok;
} glyphs_build_ctx_t;

typedef struct
{
    uint16_t offset;
    uint8_t  max_entries;
    uint8_t  count;
    uint16_t total;
    uint16_t ids[WC_BOOK_LIST_PAGE_MAX];
} list_ctx_t;

typedef struct
{
    uint16_t count;
} count_ctx_t;

static uint8_t m_package[WC_BOOK_MAX_PACKAGE];
static wc_word_t m_words[WC_BOOK_MAX_TOTAL_WORDS];
static wc_glyph_t m_glyphs[WC_BOOK_MAX_TOTAL_GLYPHS];
static wc_wordbook_t m_book;
static wc_font_t m_font;
static bool m_uploaded;

static bool m_upload_active;
static uint16_t m_upload_id;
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


static void book_name(uint16_t id, bool temporary, char * name, size_t size)
{
    snprintf(name, size, "book%u.%s", (unsigned)id,
             temporary ? "tmp" : "bin");
}


static bool parse_book_name(const char * name, uint16_t * id_out,
                            bool * temporary_out)
{
    if ((name == NULL) || (strncmp(name, "book", 4U) != 0))
    {
        return false;
    }

    const char * p = &name[4];

    if ((*p < '0') || (*p > '9'))
    {
        return false;
    }

    uint32_t value = 0U;

    while ((*p >= '0') && (*p <= '9'))
    {
        value = value * 10U + (uint32_t)(*p - '0');

        if (value > 0xFFFFU)
        {
            return false;
        }
        p++;
    }

    if (*p != '.')
    {
        return false;
    }
    p++;

    bool temporary;

    if (strcmp(p, "bin") == 0)
    {
        temporary = false;
    }
    else if (strcmp(p, "tmp") == 0)
    {
        temporary = true;
    }
    else
    {
        return false;
    }

    if (id_out != NULL)
    {
        *id_out = (uint16_t)value;
    }
    if (temporary_out != NULL)
    {
        *temporary_out = temporary;
    }
    return true;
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
            char_len = 1U;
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


static void words_dir_cb(const char * name, void * context)
{
    words_build_ctx_t * ctx = (words_build_ctx_t *)context;
    uint16_t id;
    bool temporary;

    if (!ctx->ok || !parse_book_name(name, &id, &temporary) || temporary)
    {
        return;
    }

    book_stream_t stream;
    book_header_t header;

    if (!stream_open(&stream, name) ||
        !read_book_header(&stream, &header))
    {
        ctx->ok = false;
        stream_close(&stream);
        return;
    }

    for (uint16_t w = 0; (w < header.word_count) && ctx->ok; w++)
    {
        bool nonempty[3] = { false, false, false };

        for (uint8_t field = 0; field < 3U; field++)
        {
            if (!copy_field_to_package(&stream, &ctx->pos, &nonempty[field]))
            {
                ctx->ok = false;
                break;
            }
        }

        if (!nonempty[0] || !nonempty[2])
        {
            ctx->ok = false;
            break;
        }

        ctx->total_words++;

        if (ctx->total_words > WC_BOOK_MAX_TOTAL_WORDS)
        {
            ctx->ok = false;
            break;
        }
    }

    stream_close(&stream);
}


static void glyphs_dir_cb(const char * name, void * context)
{
    glyphs_build_ctx_t * ctx = (glyphs_build_ctx_t *)context;
    uint16_t id;
    bool temporary;

    if (!ctx->ok || !parse_book_name(name, &id, &temporary) || temporary)
    {
        return;
    }

    book_stream_t stream;
    book_header_t header;

    if (!stream_open(&stream, name) ||
        !read_book_header(&stream, &header))
    {
        ctx->ok = false;
        stream_close(&stream);
        return;
    }

    if (header.glyph_count == 0U)
    {
        stream_close(&stream);
        return;
    }

    bool ok = true;

    for (uint16_t w = 0; ok && (w < header.word_count); w++)
    {
        for (uint8_t field = 0; ok && (field < 3U); field++)
        {
            ok = skip_field(&stream);
        }
    }

    uint32_t previous_cp = 0;

    for (uint16_t g = 0; ok && (g < header.glyph_count); g++)
    {
        glyph_cursor_t cursor;

        if (!read_glyph_header(&stream, &cursor) ||
            (cursor.cp <= previous_cp))
        {
            ok = false;
            break;
        }
        previous_cp = cursor.cp;

        uint8_t bitmap[WC_GLYPH_MAX_BYTES];

        if (!stream_read(&stream, bitmap, cursor.bitmap_size))
        {
            ok = false;
            break;
        }

        uint16_t idx = 0U;

        while ((idx < ctx->total_glyphs) &&
               (m_glyphs[idx].codepoint < cursor.cp))
        {
            idx++;
        }

        if ((idx < ctx->total_glyphs) &&
            (m_glyphs[idx].codepoint == cursor.cp))
        {
            continue; /* Duplicate glyph: keep the first copy. */
        }

        uint32_t glyph_size = 8U + cursor.bitmap_size;

        if (((uint64_t)ctx->pos + glyph_size > WC_BOOK_MAX_PACKAGE) ||
            (ctx->total_glyphs >= WC_BOOK_MAX_TOTAL_GLYPHS))
        {
            ok = false;
            break;
        }

        uint32_t insert_offset = (idx < ctx->total_glyphs)
                                 ? (uint32_t)m_glyphs[idx].offset
                                 : ctx->pos;
        uint32_t tail = ctx->pos - insert_offset;

        if (tail > 0U)
        {
            memmove(&m_package[insert_offset + glyph_size],
                    &m_package[insert_offset], tail);
        }

        put_u32(&m_package[insert_offset], cursor.cp);
        m_package[insert_offset + 4U] = cursor.width;
        m_package[insert_offset + 5U] = cursor.height;
        m_package[insert_offset + 6U] = cursor.advance;
        m_package[insert_offset + 7U] = 0U;
        memcpy(&m_package[insert_offset + 8U], bitmap, cursor.bitmap_size);

        if (idx < ctx->total_glyphs)
        {
            memmove(&m_glyphs[idx + 1U], &m_glyphs[idx],
                    (size_t)(ctx->total_glyphs - idx) * sizeof(m_glyphs[0]));

            for (uint16_t j = (uint16_t)(idx + 1U);
                 j <= ctx->total_glyphs; j++)
            {
                m_glyphs[j].offset =
                    (uint16_t)(m_glyphs[j].offset + glyph_size);
            }
        }

        m_glyphs[idx].codepoint = cursor.cp;
        m_glyphs[idx].width = cursor.width;
        m_glyphs[idx].height = cursor.height;
        m_glyphs[idx].advance = cursor.advance;
        m_glyphs[idx].offset = (uint16_t)insert_offset;
        ctx->pos += glyph_size;
        ctx->total_glyphs++;
    }

    if (!ok)
    {
        ctx->ok = false;
    }
    stream_close(&stream);
}


static bool build_merged_package(uint32_t * out_len)
{
    words_build_ctx_t words_ctx;
    words_ctx.pos = WC_BOOK_HEADER;
    words_ctx.total_words = 0U;
    words_ctx.ok = true;

    if (!wc_store_dir_foreach(words_dir_cb, &words_ctx) ||
        !words_ctx.ok || (words_ctx.total_words == 0U))
    {
        return false;
    }

    glyphs_build_ctx_t glyphs_ctx;
    glyphs_ctx.pos = words_ctx.pos;
    glyphs_ctx.total_glyphs = 0U;
    glyphs_ctx.ok = true;

    if (!wc_store_dir_foreach(glyphs_dir_cb, &glyphs_ctx) ||
        !glyphs_ctx.ok)
    {
        return false;
    }

    m_package[0] = 'W';
    m_package[1] = 'C';
    m_package[2] = 'B';
    m_package[3] = '1';
    put_u16(&m_package[4], WC_BOOK_VERSION_BASIC);
    put_u16(&m_package[6], words_ctx.total_words);
    put_u16(&m_package[8], glyphs_ctx.total_glyphs);
    put_u16(&m_package[10], 0U);

    *out_len = glyphs_ctx.pos;
    return true;
}


static bool rebuild_deck(void)
{
    uint32_t length = 0;

    if (!build_merged_package(&length))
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


static void restore_deck_after_failure(void)
{
    if (!rebuild_deck())
    {
        clear_book();
    }
}


static bool file_exists(const char * name)
{
    lfs_file_t file;

    if (!wc_store_file_open_read(name, &file))
    {
        return false;
    }

    (void)wc_store_file_close(&file);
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


static bool book_file_exists(uint16_t id)
{
    char name[20];
    book_name(id, false, name, sizeof(name));
    return file_exists(name);
}


static uint16_t find_free_book_id(void)
{
    for (uint32_t id = 0U; id <= WC_BOOK_ID_MAX; id++)
    {
        if (!book_file_exists((uint16_t)id))
        {
            return (uint16_t)id;
        }
    }

    return 0xFFFFU;
}


static uint8_t read_book_word_count(uint16_t id)
{
    char name[20];
    uint8_t hdr[WC_BOOK_HEADER];
    lfs_file_t file;

    book_name(id, false, name, sizeof(name));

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


static void count_dir_cb(const char * name, void * context)
{
    count_ctx_t * ctx = (count_ctx_t *)context;
    uint16_t id;
    bool temporary;

    if (parse_book_name(name, &id, &temporary) && !temporary)
    {
        if (ctx->count < 0xFFFFU)
        {
            ctx->count++;
        }
    }
}


static uint16_t count_book_files(void)
{
    count_ctx_t ctx;
    ctx.count = 0U;

    if (!wc_store_dir_foreach(count_dir_cb, &ctx))
    {
        return 0U;
    }

    return ctx.count;
}


static void list_dir_cb(const char * name, void * context)
{
    list_ctx_t * ctx = (list_ctx_t *)context;
    uint16_t id;
    bool temporary;

    if (!parse_book_name(name, &id, &temporary) || temporary)
    {
        return;
    }

    if ((ctx->total >= ctx->offset) &&
        (ctx->count < ctx->max_entries) &&
        (ctx->count < WC_BOOK_LIST_PAGE_MAX))
    {
        ctx->ids[ctx->count++] = id;
    }

    if (ctx->total < 0xFFFFU)
    {
        ctx->total++;
    }
}


void wc_book_init(void)
{
    clear_book();
    m_upload_active = false;
    m_upload_id = 0U;
    m_upload_expected = 0U;
    m_upload_length = 0U;

    if (!wc_store_ready())
    {
        NRF_LOG_INFO("BOOK: no filesystem, using demo book.");
        return;
    }

    /* Migrate the legacy single-book file to book0.bin. */
    if (file_nonempty(WC_BOOK_LEGACY) && !book_file_exists(0U))
    {
        if (wc_store_rename_file(WC_BOOK_LEGACY, "book0.bin"))
        {
            NRF_LOG_INFO("BOOK: migrated single-book file to book0.");
        }
    }

    uint16_t book_count = count_book_files();

    if ((book_count == 0U) || !rebuild_deck())
    {
        clear_book();
        if (book_count == 0U)
        {
            NRF_LOG_INFO("BOOK: no uploaded books, using demo.");
        }
        else
        {
            NRF_LOG_ERROR("BOOK: failed to build merged deck, using demo.");
        }
        return;
    }

    NRF_LOG_INFO("BOOK: merged %u book(s): %u words, %u glyphs.",
                 (unsigned)count_book_files(),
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

    if (!wc_store_can_store(total_len))
    {
        NRF_LOG_WARNING("BOOK: insufficient filesystem space for %u bytes.",
                        (unsigned)total_len);
        return false;
    }

    uint16_t id = find_free_book_id();

    if (id > WC_BOOK_ID_MAX)
    {
        NRF_LOG_WARNING("BOOK: no free book id.");
        return false;
    }

    m_upload_id = id;
    m_upload_expected = total_len;
    m_upload_length = 0U;
    m_upload_active = true;
    NRF_LOG_INFO("BOOK: upload book%u begin, %u bytes.",
                 (unsigned)id, (unsigned)total_len);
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
    uint16_t book_id = m_upload_id;
    m_upload_active = false;
    char title[WC_BOOK_TITLE_MAX + 1U];

    if (!parse_package(m_upload_length, (uint16_t)WC_BOOK_MAX_WORDS,
                       (uint16_t)WC_BOOK_MAX_GLYPHS,
                       title, (uint16_t)sizeof(title)))
    {
        NRF_LOG_ERROR("BOOK: package parse failed.");
        restore_deck_after_failure();
        return false;
    }

    char tmp_name[20];
    char final_name[20];
    book_name(book_id, true, tmp_name, sizeof(tmp_name));
    book_name(book_id, false, final_name, sizeof(final_name));

    if (!wc_store_write_file(tmp_name, m_package, m_upload_length) ||
        !wc_store_rename_file(tmp_name, final_name))
    {
        NRF_LOG_ERROR("BOOK: save book%u failed.", (unsigned)book_id);
        (void)wc_store_remove_file(tmp_name);
        restore_deck_after_failure();
        return false;
    }

    if (!rebuild_deck())
    {
        NRF_LOG_ERROR("BOOK: merged capacity exceeded, rejecting upload.");
        (void)wc_store_remove_file(final_name);
        restore_deck_after_failure();
        return false;
    }

    uint32_t elapsed = app_timer_cnt_diff_compute(app_timer_cnt_get(), started);
    (void)title;
    NRF_LOG_INFO("BOOK: uploaded book%u, total %u words, %u glyphs (%u ms).",
                 (unsigned)book_id,
                 (unsigned)m_book.count, (unsigned)m_font.count,
                 (unsigned)(((uint64_t)elapsed * 1000U) / APP_TIMER_TICKS(1000)));
    return true;
}


bool wc_book_delete(uint16_t id)
{
    char name[20];
    book_name(id, false, name, sizeof(name));

    if (!file_exists(name))
    {
        return false;
    }

    if (!wc_store_remove_file(name))
    {
        NRF_LOG_ERROR("BOOK: delete book%u failed.", (unsigned)id);
        return false;
    }

    uint16_t remaining = count_book_files();

    if (remaining == 0U)
    {
        clear_book();
        NRF_LOG_INFO("BOOK: deleted book%u, no books remain.", (unsigned)id);
    }
    else if (!rebuild_deck())
    {
        NRF_LOG_ERROR("BOOK: rebuild after delete failed.");
        clear_book();
    }
    else
    {
        NRF_LOG_INFO("BOOK: deleted book%u, %u book(s), %u words.",
                     (unsigned)id, (unsigned)remaining,
                     (unsigned)m_book.count);
    }
    return true;
}


bool wc_book_list_page(uint16_t offset, uint8_t max_entries,
                       uint16_t * total_count, uint8_t * page_count,
                       wc_book_entry_t * entries)
{
    if (!wc_store_ready() || (entries == NULL))
    {
        return false;
    }

    if (max_entries > WC_BOOK_LIST_PAGE_MAX)
    {
        max_entries = (uint8_t)WC_BOOK_LIST_PAGE_MAX;
    }

    list_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.offset = offset;
    ctx.max_entries = max_entries;

    if (!wc_store_dir_foreach(list_dir_cb, &ctx))
    {
        return false;
    }

    if (total_count != NULL)
    {
        *total_count = ctx.total;
    }
    if (page_count != NULL)
    {
        *page_count = ctx.count;
    }

    for (uint8_t i = 0U; i < ctx.count; i++)
    {
        entries[i].id = ctx.ids[i];
        entries[i].word_count = read_book_word_count(ctx.ids[i]);
    }

    return true;
}


bool wc_book_has_id(uint16_t id)
{
    return book_file_exists(id);
}


uint16_t wc_book_copy_title(uint16_t id, char * out, uint16_t out_size)
{
    if ((out == NULL) || (out_size == 0U))
    {
        return 0U;
    }

    out[0] = '\0';

    char name[20];
    uint8_t buf[WC_BOOK_HEADER + WC_BOOK_TITLE_SCAN_MAX + 1U];
    lfs_file_t file;

    book_name(id, false, name, sizeof(name));

    if (!wc_store_file_open_read(name, &file))
    {
        return 0U;
    }

    int got = wc_store_file_read(&file, buf, sizeof(buf));
    (void)wc_store_file_close(&file);

    if ((got < (int)WC_BOOK_HEADER) ||
        (buf[0] != 'W') || (buf[1] != 'C') ||
        (buf[2] != 'B') || (buf[3] != '1') ||
        (get_u16(&buf[4]) != WC_BOOK_VERSION_TITLE))
    {
        return 0U;
    }

    const uint8_t * title = &buf[WC_BOOK_HEADER];
    const uint8_t * end = &buf[got];
    const uint8_t * nul = memchr(title, 0, (size_t)(end - title));

    if (nul == NULL)
    {
        return 0U;
    }

    return utf8_copy_trunc(out, out_size, (const char *)title,
                           (uint32_t)(nul - title));
}


bool wc_book_upload_active(void)
{
    return m_upload_active;
}


uint16_t wc_book_upload_received(void)
{
    return m_upload_length;
}
