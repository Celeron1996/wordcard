#ifndef WC_FONT_H
#define WC_FONT_H

#include <stdint.h>

#include "epd_mono.h"
#include "wc_font_data.h"

typedef enum
{
    WC_FONT_CN12 = 0,
    WC_FONT_CN14,
    WC_FONT_CN16,
    WC_FONT_LAT12,
    WC_FONT_LAT14,
    WC_FONT_LAT16,
    WC_FONT_LAT24,
    WC_FONT_NONE = 0xFF,
} wc_font_id_t;

uint8_t wc_font_line_height(wc_font_id_t font);

/** Install an optional CN16 glyph overlay (uploaded wordbook atlas). */
void wc_font_set_cn16_overlay(const wc_font_t * font);

/** Width in pixels of a UTF-8 string drawn with the given CJK/Latin fonts. */
uint16_t wc_font_text_width(wc_font_id_t cjk_font, wc_font_id_t latin_font, const char * text);

/** Draw a UTF-8 string with automatic CJK/Latin font selection. */
void wc_font_draw_text(wc_font_id_t cjk_font,
                       wc_font_id_t latin_font,
                       int16_t      x,
                       int16_t      y,
                       const char * text,
                       epd_mono_color_t color);

#endif /* WC_FONT_H */
