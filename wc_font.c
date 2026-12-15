#include "wc_font.h"

#include <stddef.h>

#include "wc_font_data.h"

/*
 * Fonts:
 *   CN12/CN16   : Noto Sans SC Medium bitmaps for CJK glyphs.
 *   LAT12..24   : Segoe UI bitmaps for ASCII and IPA.
 *
 * The generated tables are deliberately fixed-size Flash data; the renderer
 * only reads them and never allocates.
 */

static wc_font_glyph_resolver_t m_cn16_resolver;
static wc_glyph_t m_resolved_glyph;


static const wc_font_t * font_get(wc_font_id_t id)
{
    switch (id)
    {
        case WC_FONT_CN12:  return &wc_font_cn12;
        case WC_FONT_CN14:  return &wc_font_cn14;
        case WC_FONT_CN16:  return &wc_font_cn16;
        case WC_FONT_LAT12: return &wc_font_lat12;
        case WC_FONT_LAT14: return &wc_font_lat14;
        case WC_FONT_LAT16: return &wc_font_lat16;
        case WC_FONT_LAT24: return &wc_font_lat24;
        default:            return NULL;
    }
}


static uint32_t utf8_next(const char ** p_text)
{
    const uint8_t * p = (const uint8_t *)*p_text;
    uint8_t c = *p++;

    if (c < 0x80U)
    {
        *p_text = (const char *)p;
        return c;
    }

    if ((c & 0xE0U) == 0xC0U)
    {
        uint32_t cp = (uint32_t)(c & 0x1FU) << 6;
        cp |= (uint32_t)(*p++ & 0x3FU);
        *p_text = (const char *)p;
        return cp;
    }

    if ((c & 0xF0U) == 0xE0U)
    {
        uint32_t cp = (uint32_t)(c & 0x0FU) << 12;
        cp |= (uint32_t)(*p++ & 0x3FU) << 6;
        cp |= (uint32_t)(*p++ & 0x3FU);
        *p_text = (const char *)p;
        return cp;
    }

    if ((c & 0xF8U) == 0xF0U)
    {
        uint32_t cp = (uint32_t)(c & 0x07U) << 18;
        cp |= (uint32_t)(*p++ & 0x3FU) << 12;
        cp |= (uint32_t)(*p++ & 0x3FU) << 6;
        cp |= (uint32_t)(*p++ & 0x3FU);
        *p_text = (const char *)p;
        return cp;
    }

    *p_text = (const char *)p;
    return 0xFFFDU;
}


static const wc_glyph_t * glyph_find(const wc_font_t * font, uint32_t cp)
{
    uint16_t lo = 0;
    uint16_t hi = font->count;

    while (lo < hi)
    {
        uint16_t mid = (uint16_t)(lo + (hi - lo) / 2U);
        uint32_t value = font->glyphs[mid].codepoint;

        if (value == cp)
        {
            return &font->glyphs[mid];
        }
        if (value < cp)
        {
            lo = (uint16_t)(mid + 1U);
        }
        else
        {
            hi = mid;
        }
    }

    return NULL;
}


void wc_font_set_cn16_resolver(wc_font_glyph_resolver_t resolver)
{
    m_cn16_resolver = resolver;
}


static const wc_glyph_t * glyph_lookup(wc_font_id_t id,
                                       uint32_t    cp,
                                       bool        need_bitmap,
                                       const uint8_t ** out_bitmap)
{
    if ((id == WC_FONT_CN16) && (m_cn16_resolver != NULL))
    {
        const uint8_t * bitmap = NULL;

        if (m_cn16_resolver(cp, need_bitmap, &m_resolved_glyph, &bitmap))
        {
            if (out_bitmap != NULL)
            {
                *out_bitmap = bitmap;
            }
            return &m_resolved_glyph;
        }
    }

    const wc_font_t * font = font_get(id);
    const wc_glyph_t * glyph = (font != NULL) ? glyph_find(font, cp) : NULL;

    if (out_bitmap != NULL)
    {
        *out_bitmap = (font != NULL) ? font->bitmap : NULL;
    }

    return glyph;
}


static void draw_glyph(const wc_glyph_t * glyph,
                       const uint8_t    * bitmap,
                       int16_t            x,
                       int16_t            y,
                       epd_mono_color_t   color)
{
    uint16_t row_bytes = (uint16_t)((glyph->width + 7U) / 8U);

    for (uint8_t row = 0; row < glyph->height; row++)
    {
        const uint8_t * p_row = &bitmap[glyph->offset + (uint16_t)row * row_bytes];

        for (uint8_t col = 0; col < glyph->width; col++)
        {
            if ((p_row[col / 8U] & (uint8_t)(0x80U >> (col & 7U))) != 0U)
            {
                epd_mono_set_pixel((uint16_t)(x + col), (uint16_t)(y + row), color);
            }
        }
    }
}


static void draw_missing(int16_t x, int16_t y, uint8_t height, epd_mono_color_t color)
{
    uint8_t w = (uint8_t)(height / 2U + 2U);

    for (uint8_t i = 0; i < w; i++)
    {
        epd_mono_set_pixel((uint16_t)(x + i), (uint16_t)y, color);
        epd_mono_set_pixel((uint16_t)(x + i), (uint16_t)(y + height - 1U), color);
    }
    for (uint8_t i = 0; i < height; i++)
    {
        epd_mono_set_pixel((uint16_t)x, (uint16_t)(y + i), color);
        epd_mono_set_pixel((uint16_t)(x + w - 1U), (uint16_t)(y + i), color);
    }
}


uint8_t wc_font_line_height(wc_font_id_t font)
{
    switch (font)
    {
        case WC_FONT_CN12:  return 12;
        case WC_FONT_CN14:  return 14;
        case WC_FONT_CN16:  return 16;
        case WC_FONT_LAT12: return 14;
        case WC_FONT_LAT14: return 16;
        case WC_FONT_LAT16: return 18;
        case WC_FONT_LAT24: return 28;
        default:            return 12;
    }
}


uint16_t wc_font_text_width(wc_font_id_t cjk_font, wc_font_id_t latin_font, const char * text)
{
    uint32_t width = 0;
    const char * p = text;

    while ((p != NULL) && (*p != '\0'))
    {
        uint32_t cp = utf8_next(&p);
        wc_font_id_t font_id = ((cp >= 0x2E80U) && (cjk_font != WC_FONT_NONE))
                                   ? cjk_font : latin_font;
        const uint8_t * bitmap = NULL;
        const wc_glyph_t * glyph = glyph_lookup(font_id, cp, false, &bitmap);
        (void)bitmap;

        if (glyph != NULL)
        {
            width += glyph->advance;
        }
        else
        {
            width += (uint32_t)(wc_font_line_height(latin_font) / 2U + 2U);
        }
    }

    return (uint16_t)width;
}


void wc_font_draw_text(wc_font_id_t cjk_font,
                       wc_font_id_t latin_font,
                       int16_t      x,
                       int16_t      y,
                       const char * text,
                       epd_mono_color_t color)
{
    int16_t pen_x = x;
    const char * p = text;

    while ((p != NULL) && (*p != '\0'))
    {
        uint32_t cp = utf8_next(&p);
        wc_font_id_t font_id = ((cp >= 0x2E80U) && (cjk_font != WC_FONT_NONE))
                                   ? cjk_font : latin_font;
        const uint8_t * bitmap = NULL;
        const wc_glyph_t * glyph = glyph_lookup(font_id, cp, true, &bitmap);

        if (glyph != NULL)
        {
            if ((glyph->height != 0U) && (glyph->width != 0U) &&
                (bitmap != NULL))
            {
                draw_glyph(glyph, bitmap, pen_x, y, color);
            }
            pen_x = (int16_t)(pen_x + glyph->advance);
        }
        else
        {
            uint8_t height = wc_font_line_height(latin_font);
            draw_missing(pen_x, y, height, color);
            pen_x = (int16_t)(pen_x + height / 2U + 2U);
        }
    }
}
