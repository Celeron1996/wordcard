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
#define WC_BOOK_VERSION_META   3U
#define WC_BOOK_TITLE_SCAN_MAX 256U
#define WC_BOOK_ID_MAX         0xFFFEU

#define WC_STREAM_BUF_SIZE     128U
#define WC_GLYPH_MAX_BYTES     128U /* 32x32 1bpp */

#define WC_BOOK_RING_SIZE      1024U
#define WC_BOOK_RING_MASK      (WC_BOOK_RING_SIZE - 1U)

typedef struct
{
    lfs_file_t file;
    uint8_t    buf[WC_STREAM_BUF_SIZE];
    uint32_t   buf_pos;
    uint32_t   buf_len;
    uint32_t   consumed;
    bool       open;
} book_stream_t;

typedef struct
{
    uint16_t version;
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

typedef struct
{
    bool          ok;
    uint16_t      total_words;
    uint16_t      glyph_count;
    book_stream_t stream;
} deck_build_ctx_t;

typedef struct
{
    uint16_t      target;
    uint16_t      base;
    bool          found;
    uint16_t      book_id;
    uint16_t      book_words;
    uint16_t      local_index;
    uint32_t      next_offset;
    book_stream_t stream;
} word_scan_ctx_t;

static wc_wordbook_t m_book;
static uint16_t m_total_words;
static uint16_t m_glyph_count;
static bool m_uploaded;

static uint32_t m_glyph_cp[WC_BOOK_MAX_TOTAL_GLYPHS];
static uint32_t m_glyph_off[WC_BOOK_MAX_TOTAL_GLYPHS];
static uint16_t m_glyph_book[WC_BOOK_MAX_TOTAL_GLYPHS];
static uint8_t  m_glyph_w[WC_BOOK_MAX_TOTAL_GLYPHS];
static uint8_t  m_glyph_h[WC_BOOK_MAX_TOTAL_GLYPHS];
static uint8_t  m_glyph_adv[WC_BOOK_MAX_TOTAL_GLYPHS];
static uint8_t  m_glyph_bitmap[WC_GLYPH_MAX_BYTES];

static char m_word_text[WC_BOOK_WORD_MAX_LEN + 1U];
static char m_phonetic_text[WC_BOOK_PHONETIC_MAX_LEN + 1U];
static char m_meaning_text[WC_BOOK_MEANING_MAX_LEN + 1U];
static wc_word_t m_word_cache;
static bool m_word_cache_valid;
static uint16_t m_cached_index;
static uint16_t m_cached_book_id;
static uint16_t m_cached_book_words;
static uint16_t m_cached_local_index;
static uint32_t m_cached_next_offset;

static uint8_t m_upload_ring[WC_BOOK_RING_SIZE];
static volatile uint16_t m_ring_head;
static volatile uint16_t m_ring_tail;
static volatile bool m_upload_abort_req;
static lfs_file_t m_upload_file;
static bool m_upload_file_open;
static bool m_upload_active;
static bool m_upload_error;
static uint16_t m_upload_id;
static uint32_t m_upload_expected;
static uint32_t m_upload_queued;
static uint32_t m_upload_written;
static char m_upload_tmp[20];
static char m_upload_final[20];


static uint16_t get_u16(const uint8_t * p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}


static uint32_t get_u32(const uint8_t * p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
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


static void clear_cache(void)
{
    m_word_cache_valid = false;
}


static void clear_book(void)
{
    m_uploaded = false;
    m_total_words = 0U;
    m_glyph_count = 0U;
    m_book.words = NULL;
    m_book.count = 0U;
    clear_cache();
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
        s->consumed += take;
        len -= take;
    }

    return true;
}


static bool stream_seek(book_stream_t * s, uint32_t offset)
{
    if (!s->open || !wc_store_file_seek(&s->file, offset))
    {
        return false;
    }

    s->buf_pos = 0U;
    s->buf_len = 0U;
    s->consumed = offset;
    return true;
}


static bool skip_cstr_limited(book_stream_t * s, uint32_t max_len)
{
    uint32_t len = 0U;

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

        if (len >= max_len)
        {
            return false;
        }
        len++;
    }
}


static bool copy_cstr_slice(book_stream_t * s, uint32_t max_len,
                            uint16_t offset, char * out, uint16_t out_size,
                            uint16_t * total_out)
{
    uint32_t len = 0U;
    uint32_t o = 0U;

    if ((out != NULL) && (out_size > 0U))
    {
        out[0] = '\0';
    }

    for (;;)
    {
        uint8_t byte;

        if (!stream_read(s, &byte, 1U))
        {
            return false;
        }

        if (byte == 0U)
        {
            break;
        }

        if (len >= max_len)
        {
            return false;
        }

        if ((out != NULL) && (out_size > 1U) &&
            (len >= (uint32_t)offset) && ((o + 1U) < (uint32_t)out_size))
        {
            out[o++] = (char)byte;
        }
        len++;
    }

    if ((out != NULL) && (out_size > 0U))
    {
        out[o] = '\0';
    }
    if (total_out != NULL)
    {
        *total_out = (uint16_t)len;
    }
    return true;
}


static bool read_header_raw(book_stream_t * s, book_header_t * header)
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
        (version != WC_BOOK_VERSION_TITLE) &&
        (version != WC_BOOK_VERSION_META))
    {
        return false;
    }

    uint16_t words = get_u16(&hdr[6]);
    uint16_t glyphs = get_u16(&hdr[8]);

    if ((words == 0U) || (words > WC_BOOK_MAX_TOTAL_WORDS) ||
        (glyphs > WC_BOOK_MAX_TOTAL_GLYPHS))
    {
        return false;
    }

    header->version = version;
    header->word_count = words;
    header->glyph_count = glyphs;
    return true;
}


static bool skip_book_meta(book_stream_t * s, const book_header_t * header)
{
    if ((header->version == WC_BOOK_VERSION_TITLE) ||
        (header->version == WC_BOOK_VERSION_META))
    {
        if (!skip_cstr_limited(s, WC_BOOK_TITLE_SCAN_MAX))
        {
            return false;
        }
    }

    if (header->version == WC_BOOK_VERSION_META)
    {
        if (!skip_cstr_limited(s, WC_BOOK_UID_MAX) ||
            !skip_cstr_limited(s, WC_BOOK_IMAGE_URL_MAX))
        {
            return false;
        }
    }

    return true;
}


static bool read_book_header(book_stream_t * s, book_header_t * header)
{
    if (!read_header_raw(s, header))
    {
        return false;
    }

    return skip_book_meta(s, header);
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


static bool stream_read_field(book_stream_t * s, char * dst,
                              uint32_t max_len, bool * nonempty)
{
    uint32_t len = 0U;
    bool any = false;

    for (;;)
    {
        uint8_t byte;

        if (!stream_read(s, &byte, 1U))
        {
            return false;
        }

        if (byte == 0U)
        {
            break;
        }

        if (len >= max_len)
        {
            return false;
        }

        dst[len++] = (char)byte;
        any = true;
    }

    dst[len] = '\0';
    if (nonempty != NULL)
    {
        *nonempty = any;
    }
    return true;
}


static bool stream_validate_field(book_stream_t * s, uint32_t max_len,
                                  bool * nonempty)
{
    uint32_t len = 0U;
    bool any = false;

    for (;;)
    {
        uint8_t byte;

        if (!stream_read(s, &byte, 1U))
        {
            return false;
        }

        if (byte == 0U)
        {
            break;
        }

        if (len >= max_len)
        {
            return false;
        }
        len++;
        any = true;
    }

    if (nonempty != NULL)
    {
        *nonempty = any;
    }
    return true;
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


static bool validate_book_file(const char * name, uint16_t * word_count_out,
                               uint16_t * glyph_count_out)
{
    book_stream_t stream;

    if (!stream_open(&stream, name))
    {
        return false;
    }

    int32_t file_size = wc_store_file_size(&stream.file);
    book_header_t header;

    if ((file_size < (int32_t)WC_BOOK_HEADER) ||
        !read_book_header(&stream, &header))
    {
        stream_close(&stream);
        return false;
    }

    for (uint16_t w = 0U; w < header.word_count; w++)
    {
        bool nonempty;

        if (!stream_validate_field(&stream, WC_BOOK_WORD_MAX_LEN, &nonempty) ||
            !nonempty)
        {
            stream_close(&stream);
            return false;
        }

        if (!stream_validate_field(&stream, WC_BOOK_PHONETIC_MAX_LEN,
                                   &nonempty))
        {
            stream_close(&stream);
            return false;
        }

        if (!stream_validate_field(&stream, WC_BOOK_MEANING_MAX_LEN, &nonempty) ||
            !nonempty)
        {
            stream_close(&stream);
            return false;
        }
    }

    uint32_t previous_cp = 0U;

    for (uint16_t g = 0U; g < header.glyph_count; g++)
    {
        glyph_cursor_t cursor;
        uint32_t header_offset = stream.consumed;

        if (!read_glyph_header(&stream, &cursor) ||
            (cursor.cp <= previous_cp) ||
            ((uint64_t)header_offset + 8U + cursor.bitmap_size >
             (uint64_t)file_size))
        {
            stream_close(&stream);
            return false;
        }

        previous_cp = cursor.cp;

        if (!stream_seek(&stream,
                         header_offset + 8U + cursor.bitmap_size))
        {
            stream_close(&stream);
            return false;
        }
    }

    stream_close(&stream);

    if (word_count_out != NULL)
    {
        *word_count_out = header.word_count;
    }
    if (glyph_count_out != NULL)
    {
        *glyph_count_out = header.glyph_count;
    }
    return true;
}


static void deck_dir_cb(const char * name, void * context)
{
    deck_build_ctx_t * ctx = (deck_build_ctx_t *)context;
    uint16_t id;
    bool temporary;

    if (!ctx->ok || !parse_book_name(name, &id, &temporary) || temporary)
    {
        return;
    }

    if (!stream_open(&ctx->stream, name))
    {
        return; /* Skip unreadable file. */
    }

    book_header_t header;

    if (!read_book_header(&ctx->stream, &header))
    {
        stream_close(&ctx->stream);
        return; /* Skip invalid file. */
    }

    if ((uint32_t)ctx->total_words + header.word_count >
        WC_BOOK_MAX_TOTAL_WORDS)
    {
        ctx->ok = false;
        stream_close(&ctx->stream);
        return;
    }
    ctx->total_words = (uint16_t)(ctx->total_words + header.word_count);

    if (header.glyph_count == 0U)
    {
        stream_close(&ctx->stream);
        return;
    }

    int32_t file_size = wc_store_file_size(&ctx->stream.file);
    bool ok = true;

    for (uint16_t w = 0U; ok && (w < header.word_count); w++)
    {
        for (uint8_t field = 0U; ok && (field < 3U); field++)
        {
            ok = skip_field(&ctx->stream);
        }
    }

    uint32_t previous_cp = 0U;

    for (uint16_t g = 0U; ok && (g < header.glyph_count); g++)
    {
        uint32_t header_offset = ctx->stream.consumed;
        glyph_cursor_t cursor;

        if (!read_glyph_header(&ctx->stream, &cursor) ||
            (cursor.cp <= previous_cp) ||
            ((uint64_t)header_offset + 8U + cursor.bitmap_size >
             (uint64_t)file_size))
        {
            ok = false;
            break;
        }
        previous_cp = cursor.cp;

        if (!stream_seek(&ctx->stream,
                         header_offset + 8U + cursor.bitmap_size))
        {
            ok = false;
            break;
        }

        uint16_t lo = 0U;
        uint16_t hi = ctx->glyph_count;

        while (lo < hi)
        {
            uint16_t mid = (uint16_t)(lo + (hi - lo) / 2U);

            if (m_glyph_cp[mid] < cursor.cp)
            {
                lo = (uint16_t)(mid + 1U);
            }
            else
            {
                hi = mid;
            }
        }

        if ((lo < ctx->glyph_count) && (m_glyph_cp[lo] == cursor.cp))
        {
            continue; /* Duplicate glyph: keep first copy. */
        }

        if (ctx->glyph_count >= WC_BOOK_MAX_TOTAL_GLYPHS)
        {
            ok = false;
            break;
        }

        for (uint16_t j = ctx->glyph_count; j > lo; j--)
        {
            m_glyph_cp[j] = m_glyph_cp[j - 1U];
            m_glyph_off[j] = m_glyph_off[j - 1U];
            m_glyph_book[j] = m_glyph_book[j - 1U];
            m_glyph_w[j] = m_glyph_w[j - 1U];
            m_glyph_h[j] = m_glyph_h[j - 1U];
            m_glyph_adv[j] = m_glyph_adv[j - 1U];
        }

        m_glyph_cp[lo] = cursor.cp;
        m_glyph_off[lo] = header_offset;
        m_glyph_book[lo] = id;
        m_glyph_w[lo] = cursor.width;
        m_glyph_h[lo] = cursor.height;
        m_glyph_adv[lo] = cursor.advance;
        ctx->glyph_count++;
    }

    if (!ok)
    {
        ctx->ok = false;
    }
    stream_close(&ctx->stream);
}


static bool build_deck(void)
{
    m_total_words = 0U;
    m_glyph_count = 0U;
    m_uploaded = false;
    m_book.words = NULL;
    m_book.count = 0U;
    clear_cache();

    deck_build_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ok = true;

    if (!wc_store_dir_foreach(deck_dir_cb, &ctx) ||
        !ctx.ok || (ctx.total_words == 0U))
    {
        clear_book();
        return false;
    }

    m_total_words = ctx.total_words;
    m_glyph_count = ctx.glyph_count;
    m_book.title = "Uploaded";
    m_book.words = NULL;
    m_book.count = m_total_words;
    m_uploaded = true;
    return true;
}


static bool load_glyph_bitmap(uint16_t book_id, uint32_t header_offset,
                              uint8_t width, uint8_t height)
{
    char name[20];
    book_name(book_id, false, name, sizeof(name));

    lfs_file_t file;

    if (!wc_store_file_open_read(name, &file))
    {
        return false;
    }

    uint32_t bitmap_size = (uint32_t)((width + 7U) / 8U) * height;
    bool ok = wc_store_file_seek(&file, header_offset + 8U) &&
              (wc_store_file_read(&file, m_glyph_bitmap, bitmap_size) ==
               (int)bitmap_size);

    (void)wc_store_file_close(&file);
    return ok;
}


static bool cn16_glyph_resolver(uint32_t cp, bool need_bitmap,
                                wc_glyph_t * glyph,
                                const uint8_t ** bitmap)
{
    uint16_t lo = 0U;
    uint16_t hi = m_glyph_count;

    while (lo < hi)
    {
        uint16_t mid = (uint16_t)(lo + (hi - lo) / 2U);

        if (m_glyph_cp[mid] < cp)
        {
            lo = (uint16_t)(mid + 1U);
        }
        else
        {
            hi = mid;
        }
    }

    if ((lo >= m_glyph_count) || (m_glyph_cp[lo] != cp))
    {
        return false;
    }

    glyph->codepoint = cp;
    glyph->width = m_glyph_w[lo];
    glyph->height = m_glyph_h[lo];
    glyph->advance = m_glyph_adv[lo];
    glyph->offset = 0U;

    if (bitmap != NULL)
    {
        *bitmap = NULL;
    }

    if (need_bitmap)
    {
        if (!load_glyph_bitmap(m_glyph_book[lo], m_glyph_off[lo],
                               m_glyph_w[lo], m_glyph_h[lo]))
        {
            return false;
        }

        if (bitmap != NULL)
        {
            *bitmap = m_glyph_bitmap;
        }
    }

    return true;
}


static void word_dir_cb(const char * name, void * context)
{
    word_scan_ctx_t * ctx = (word_scan_ctx_t *)context;
    uint16_t id;
    bool temporary;

    if (ctx->found || !parse_book_name(name, &id, &temporary) || temporary)
    {
        return;
    }

    if (!stream_open(&ctx->stream, name))
    {
        return;
    }

    book_header_t header;

    if (!read_book_header(&ctx->stream, &header))
    {
        stream_close(&ctx->stream);
        return;
    }

    if (ctx->target >= header.word_count)
    {
        ctx->target = (uint16_t)(ctx->target - header.word_count);
        ctx->base = (uint16_t)(ctx->base + header.word_count);
        stream_close(&ctx->stream);
        return;
    }

    bool ok = true;

    for (uint16_t w = 0U; ok && (w < ctx->target); w++)
    {
        for (uint8_t field = 0U; ok && (field < 3U); field++)
        {
            ok = skip_field(&ctx->stream);
        }
    }

    bool nonempty_word = false;
    bool nonempty_phonetic = false;
    bool nonempty_meaning = false;

    if (ok)
    {
        ok = stream_read_field(&ctx->stream, m_word_text,
                               WC_BOOK_WORD_MAX_LEN, &nonempty_word) &&
             stream_read_field(&ctx->stream, m_phonetic_text,
                               WC_BOOK_PHONETIC_MAX_LEN, &nonempty_phonetic) &&
             stream_read_field(&ctx->stream, m_meaning_text,
                               WC_BOOK_MEANING_MAX_LEN, &nonempty_meaning);
    }

    if (ok && nonempty_word && nonempty_meaning)
    {
        m_word_cache.word = m_word_text;
        m_word_cache.phonetic = m_phonetic_text;
        m_word_cache.meaning = m_meaning_text;
        ctx->found = true;
        ctx->book_id = id;
        ctx->book_words = header.word_count;
        ctx->local_index = ctx->target;
        ctx->next_offset = ctx->stream.consumed;
    }

    stream_close(&ctx->stream);
}


bool wc_book_get_word(uint16_t index, wc_word_t * out)
{
    if (out == NULL)
    {
        return false;
    }

    if (!m_uploaded)
    {
        if (index >= wc_demo_book.count)
        {
            return false;
        }

        *out = wc_demo_book.words[index];
        return true;
    }

    if (index >= m_total_words)
    {
        return false;
    }

    if (m_word_cache_valid && (m_cached_index == index))
    {
        *out = m_word_cache;
        return true;
    }

    if (m_word_cache_valid &&
        (index == (uint16_t)(m_cached_index + 1U)) &&
        ((uint32_t)m_cached_local_index + 1U < m_cached_book_words))
    {
        char name[20];
        book_name(m_cached_book_id, false, name, sizeof(name));

        book_stream_t stream;

        if (stream_open(&stream, name) &&
            stream_seek(&stream, m_cached_next_offset))
        {
            bool nonempty_word = false;
            bool nonempty_phonetic = false;
            bool nonempty_meaning = false;
            bool ok = stream_read_field(&stream, m_word_text,
                                        WC_BOOK_WORD_MAX_LEN,
                                        &nonempty_word) &&
                      stream_read_field(&stream, m_phonetic_text,
                                        WC_BOOK_PHONETIC_MAX_LEN,
                                        &nonempty_phonetic) &&
                      stream_read_field(&stream, m_meaning_text,
                                        WC_BOOK_MEANING_MAX_LEN,
                                        &nonempty_meaning);

            if (ok && nonempty_word && nonempty_meaning)
            {
                m_word_cache.word = m_word_text;
                m_word_cache.phonetic = m_phonetic_text;
                m_word_cache.meaning = m_meaning_text;
                m_cached_index = index;
                m_cached_local_index =
                    (uint16_t)(m_cached_local_index + 1U);
                m_cached_next_offset = stream.consumed;
                stream_close(&stream);
                *out = m_word_cache;
                return true;
            }
        }

        stream_close(&stream);
    }

    word_scan_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.target = index;
    ctx.base = 0U;

    if (!wc_store_dir_foreach(word_dir_cb, &ctx) || !ctx.found)
    {
        return false;
    }

    m_cached_index = index;
    m_cached_book_id = ctx.book_id;
    m_cached_book_words = ctx.book_words;
    m_cached_local_index = ctx.local_index;
    m_cached_next_offset = ctx.next_offset;
    m_word_cache_valid = true;
    *out = m_word_cache;
    return true;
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


static uint16_t read_book_word_count(uint16_t id)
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
        (version != WC_BOOK_VERSION_TITLE) &&
        (version != WC_BOOK_VERSION_META))
    {
        return 0U;
    }

    uint16_t count = get_u16(&hdr[6]);

    if ((count == 0U) || (count > WC_BOOK_MAX_TOTAL_WORDS))
    {
        return 0U;
    }

    return count;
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
    m_upload_file_open = false;
    m_upload_error = false;
    m_upload_abort_req = false;
    m_ring_head = 0U;
    m_ring_tail = 0U;
    m_upload_queued = 0U;
    m_upload_written = 0U;
    wc_font_set_cn16_resolver(cn16_glyph_resolver);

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

    if ((book_count == 0U) || !build_deck())
    {
        clear_book();
        if (book_count == 0U)
        {
            NRF_LOG_INFO("BOOK: no uploaded books, using demo.");
        }
        else
        {
            NRF_LOG_ERROR("BOOK: failed to build deck, using demo.");
        }
        return;
    }

    NRF_LOG_INFO("BOOK: merged %u book(s): %u words, %u glyphs.",
                 (unsigned)count_book_files(),
                 (unsigned)m_total_words, (unsigned)m_glyph_count);
}


const wc_wordbook_t * wc_book_active(void)
{
    return m_uploaded ? &m_book : &wc_demo_book;
}


bool wc_book_upload_active(void)
{
    return m_upload_active;
}


uint32_t wc_book_upload_received(void)
{
    return m_upload_queued;
}


void wc_book_request_abort(void)
{
    if (m_upload_active)
    {
        m_upload_abort_req = true;
    }
}


void wc_book_abort_upload(void)
{
    bool was_active = m_upload_active;

    if (m_upload_file_open)
    {
        (void)wc_store_file_close(&m_upload_file);
        m_upload_file_open = false;
    }

    if (was_active && (m_upload_tmp[0] != '\0'))
    {
        (void)wc_store_remove_file(m_upload_tmp);
    }

    m_upload_active = false;
    m_upload_error = false;
    m_upload_abort_req = false;
    m_ring_head = 0U;
    m_ring_tail = 0U;
    m_upload_queued = 0U;
    m_upload_written = 0U;
    m_upload_expected = 0U;
    m_upload_tmp[0] = '\0';
    m_upload_final[0] = '\0';

    if (was_active)
    {
        NRF_LOG_WARNING("BOOK: upload aborted.");
    }
}


bool wc_book_begin_upload(uint32_t total_len)
{
    if (m_upload_active || (total_len < WC_BOOK_HEADER))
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

    book_name(id, true, m_upload_tmp, sizeof(m_upload_tmp));

    if (!wc_store_file_open_write(m_upload_tmp, &m_upload_file))
    {
        NRF_LOG_ERROR("BOOK: open temp file failed.");
        return false;
    }

    book_name(id, false, m_upload_final, sizeof(m_upload_final));
    m_upload_id = id;
    m_upload_expected = total_len;
    m_upload_queued = 0U;
    m_upload_written = 0U;
    m_ring_head = 0U;
    m_ring_tail = 0U;
    m_upload_error = false;
    m_upload_abort_req = false;
    m_upload_file_open = true;
    m_upload_active = true;
    NRF_LOG_INFO("BOOK: upload book%u begin, %u bytes.",
                 (unsigned)id, (unsigned)total_len);
    return true;
}


bool wc_book_append_chunk(const uint8_t * data, uint16_t len)
{
    if (!m_upload_active || m_upload_error || m_upload_abort_req ||
        (data == NULL) || (len == 0U))
    {
        return false;
    }

    uint16_t in_ring = (uint16_t)(m_ring_head - m_ring_tail);

    if (((uint32_t)in_ring + len > WC_BOOK_RING_SIZE) ||
        ((uint32_t)m_upload_queued + len > m_upload_expected))
    {
        return false;
    }

    uint16_t head = m_ring_head;
    uint16_t head_pos = (uint16_t)(head & WC_BOOK_RING_MASK);
    uint16_t first = (uint16_t)(WC_BOOK_RING_SIZE - head_pos);

    if (first > len)
    {
        first = len;
    }

    memcpy(&m_upload_ring[head_pos], data, first);

    if (len > first)
    {
        memcpy(&m_upload_ring[0], &data[first], (size_t)(len - first));
    }

    m_upload_queued += len;
    m_ring_head = (uint16_t)(head + len);
    return true;
}


void wc_book_process_upload(void)
{
    if (!m_upload_active)
    {
        return;
    }

    if (m_upload_abort_req)
    {
        wc_book_abort_upload();
        return;
    }

    if (!m_upload_file_open)
    {
        return;
    }

    while (!m_upload_error && (m_ring_tail != m_ring_head))
    {
        uint16_t tail = m_ring_tail;
        uint16_t count = (uint16_t)(m_ring_head - tail);
        uint16_t tail_pos = (uint16_t)(tail & WC_BOOK_RING_MASK);
        uint16_t chunk = (uint16_t)(WC_BOOK_RING_SIZE - tail_pos);

        if (chunk > count)
        {
            chunk = count;
        }

        int written = wc_store_file_write(&m_upload_file,
                                          &m_upload_ring[tail_pos], chunk);

        if (written != (int)chunk)
        {
            NRF_LOG_ERROR("BOOK: stream write failed %d.", written);
            m_upload_error = true;
            break;
        }

        m_upload_written += chunk;
        m_ring_tail = (uint16_t)(tail + chunk);
    }

    if (m_upload_error)
    {
        wc_book_abort_upload();
    }
}


bool wc_book_finish_upload(void)
{
    if (!m_upload_active)
    {
        return false;
    }

    uint32_t started = app_timer_cnt_get();
    uint16_t book_id = m_upload_id;

    wc_book_process_upload();

    if (!m_upload_active || m_upload_error || m_upload_abort_req ||
        !m_upload_file_open ||
        (m_upload_queued != m_upload_expected) ||
        (m_upload_written != m_upload_expected))
    {
        wc_book_abort_upload();
        return false;
    }

    (void)wc_store_file_close(&m_upload_file);
    m_upload_file_open = false;

    uint16_t word_count = 0U;
    uint16_t glyph_count = 0U;

    if (!validate_book_file(m_upload_tmp, &word_count, &glyph_count))
    {
        NRF_LOG_ERROR("BOOK: package validation failed.");
        (void)wc_store_remove_file(m_upload_tmp);
        m_upload_active = false;
        m_upload_error = false;
        m_upload_abort_req = false;
        m_upload_tmp[0] = '\0';
        m_upload_final[0] = '\0';
        return false;
    }

    if (!wc_store_rename_file(m_upload_tmp, m_upload_final))
    {
        NRF_LOG_ERROR("BOOK: save book%u failed.", (unsigned)book_id);
        (void)wc_store_remove_file(m_upload_tmp);
        m_upload_active = false;
        m_upload_error = false;
        m_upload_abort_req = false;
        m_upload_tmp[0] = '\0';
        m_upload_final[0] = '\0';
        return false;
    }

    m_upload_active = false;
    m_upload_error = false;
    m_upload_abort_req = false;
    m_upload_tmp[0] = '\0';
    m_upload_final[0] = '\0';

    if (!build_deck())
    {
        NRF_LOG_ERROR("BOOK: deck capacity exceeded, rejecting upload.");
        char final_name[20];
        book_name(book_id, false, final_name, sizeof(final_name));
        (void)wc_store_remove_file(final_name);
        if (!build_deck())
        {
            clear_book();
        }
        return false;
    }

    uint32_t elapsed = app_timer_cnt_diff_compute(app_timer_cnt_get(), started);
    NRF_LOG_INFO("BOOK: uploaded book%u (%u words, %u glyphs), total %u words, %u glyphs (%u ms).",
                 (unsigned)book_id,
                 (unsigned)word_count, (unsigned)glyph_count,
                 (unsigned)m_total_words, (unsigned)m_glyph_count,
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
    else if (!build_deck())
    {
        NRF_LOG_ERROR("BOOK: rebuild after delete failed.");
        clear_book();
    }
    else
    {
        NRF_LOG_INFO("BOOK: deleted book%u, %u book(s), %u words.",
                     (unsigned)id, (unsigned)remaining,
                     (unsigned)m_total_words);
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

    if (got < (int)WC_BOOK_HEADER)
    {
        return 0U;
    }

    uint16_t version = get_u16(&buf[4]);

    if ((buf[0] != 'W') || (buf[1] != 'C') ||
        (buf[2] != 'B') || (buf[3] != '1') ||
        ((version != WC_BOOK_VERSION_TITLE) &&
         (version != WC_BOOK_VERSION_META)))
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


uint16_t wc_book_copy_meta(uint16_t id, uint8_t field, uint16_t offset,
                           char * out, uint16_t out_size)
{
    if ((out == NULL) || (out_size == 0U))
    {
        return 0U;
    }

    out[0] = '\0';

    char name[20];
    book_name(id, false, name, sizeof(name));

    book_stream_t stream;

    if (!stream_open(&stream, name))
    {
        return 0U;
    }

    book_header_t header;
    uint16_t total = 0U;
    bool ok = read_header_raw(&stream, &header);

    if (ok && (header.version != WC_BOOK_VERSION_META))
    {
        ok = false;
    }

    if (ok)
    {
        ok = skip_cstr_limited(&stream, WC_BOOK_TITLE_SCAN_MAX);
    }

    if (ok && (field == WC_BOOK_META_UID))
    {
        ok = copy_cstr_slice(&stream, WC_BOOK_UID_MAX, offset,
                             out, out_size, &total);
    }
    else if (ok && (field == WC_BOOK_META_IMAGE_URL))
    {
        ok = skip_cstr_limited(&stream, WC_BOOK_UID_MAX) &&
             copy_cstr_slice(&stream, WC_BOOK_IMAGE_URL_MAX, offset,
                             out, out_size, &total);
    }
    else
    {
        ok = false;
    }

    stream_close(&stream);

    if (!ok)
    {
        out[0] = '\0';
        return 0U;
    }
    return total;
}
