#include "wc_ui.h"

#include <stdio.h>
#include <string.h>

#include "app_timer.h"
#include "app_util.h"
#include "nrf.h"
#include "nrf_log.h"

#include "epd_mono.h"
#include "wc_battery.h"
#include "wc_book.h"
#include "wc_font.h"
#include "wc_media.h"
#include "wc_screensaver_default.h"

#define UI_WIDTH        152
#define UI_HEIGHT       152
#define UI_HEADER_H     21
#define UI_MARGIN       4
#define UI_BODY_WIDTH   (UI_WIDTH - 2 * UI_MARGIN)


static void fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, epd_mono_color_t color)
{
    epd_mono_fill_rect((uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h, color);
}


static void hline(int16_t x0, int16_t x1, int16_t y)
{
    if (x1 >= x0)
    {
        fill_rect(x0, y, (int16_t)(x1 - x0 + 1), 1, EPD_MONO_BLACK);
    }
}


static int16_t text_width(wc_font_id_t cjk_font, wc_font_id_t latin_font, const char * text)
{
    return (int16_t)wc_font_text_width(cjk_font, latin_font, text);
}


static void text_at(wc_font_id_t cjk_font,
                    wc_font_id_t latin_font,
                    int16_t      x,
                    int16_t      y,
                    const char * text,
                    epd_mono_color_t color)
{
    wc_font_draw_text(cjk_font, latin_font, x, y, text, color);
}


static void text_center(wc_font_id_t cjk_font,
                        wc_font_id_t latin_font,
                        int16_t      y,
                        const char * text,
                        epd_mono_color_t color)
{
    int16_t w = text_width(cjk_font, latin_font, text);
    int16_t x = (int16_t)((UI_WIDTH - w) / 2);

    if (x < 0)
    {
        x = 0;
    }

    text_at(cjk_font, latin_font, x, y, text, color);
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


static uint8_t draw_wrapped(wc_font_id_t cjk_font,
                            wc_font_id_t latin_font,
                            int16_t      first_y,
                            int16_t      max_width,
                            int16_t      line_height,
                            uint8_t      max_lines,
                            const char * text,
                            epd_mono_color_t color)
{
    char line[128];
    uint8_t line_len = 0;
    int16_t line_w = 0;
    uint8_t line_count = 0;
    const char * p = text;

    line[0] = '\0';

    while ((p != NULL) && (*p != '\0'))
    {
        const char * char_start = p;
        (void)utf8_next(&p);
        uint8_t char_len = (uint8_t)(p - char_start);

        char piece[5];
        if (char_len > sizeof(piece) - 1U)
        {
            break;
        }
        memcpy(piece, char_start, char_len);
        piece[char_len] = '\0';

        int16_t char_w = text_width(cjk_font, latin_font, piece);

        if ((line_len > 0U) && ((line_w + char_w) > max_width))
        {
            text_center(cjk_font, latin_font,
                        (int16_t)(first_y + line_count * line_height),
                        line, color);
            line_count++;

            if (line_count >= max_lines)
            {
                return line_count;
            }

            line_len = 0;
            line_w = 0;
            line[0] = '\0';
        }

        if ((uint16_t)line_len + char_len >= sizeof(line))
        {
            break;
        }

        memcpy(&line[line_len], piece, char_len);
        line_len = (uint8_t)(line_len + char_len);
        line[line_len] = '\0';
        line_w = (int16_t)(line_w + char_w);
    }

    if (line_len > 0U)
    {
        text_center(cjk_font, latin_font,
                    (int16_t)(first_y + line_count * line_height),
                    line, color);
        line_count++;
    }

    return line_count;
}


static void draw_battery_icon(int16_t x, int16_t y, uint8_t level)
{
    const int16_t w = 24;
    const int16_t h = 12;

    if (level > 100U)
    {
        level = 100U;
    }

    /* Outer outline, inner white area and terminal nub. */
    fill_rect(x, y, w, h, EPD_MONO_BLACK);
    fill_rect((int16_t)(x + 1), (int16_t)(y + 1),
              (int16_t)(w - 2), (int16_t)(h - 2), EPD_MONO_WHITE);
    fill_rect((int16_t)(x + w), (int16_t)(y + 3), 2, (int16_t)(h - 6),
              EPD_MONO_BLACK);

    int16_t fill_w = (int16_t)(((w - 4) * (int16_t)level) / 100);

    if (fill_w > 0)
    {
        fill_rect((int16_t)(x + 2), (int16_t)(y + 2),
                  fill_w, (int16_t)(h - 4), EPD_MONO_BLACK);
    }
}


static void draw_header(const wc_app_t * app)
{
    char progress[16];
    uint16_t count = app->book->count;
    uint16_t shown = (app->fast_mode && (count > 0U))
                         ? (uint16_t)(app->fast_index + 1U)
                         : ((count > 0U) ? (uint16_t)(app->index + 1U) : 0U);

    draw_battery_icon(5, 4, (uint8_t)WC_BATTERY_LEVEL_PERCENT);

    if (!app->fast_mode)
    {
        snprintf(progress, sizeof(progress), "%u/%u",
                 (unsigned)shown, (unsigned)count);
        int16_t w = text_width(WC_FONT_LAT12, WC_FONT_LAT12, progress);
        text_at(WC_FONT_LAT12, WC_FONT_LAT12, (int16_t)(UI_WIDTH - 5 - w), 4,
                progress, EPD_MONO_BLACK);
    }
}


static void draw_word(const wc_app_t * app)
{
    wc_word_t word;
    memset(&word, 0, sizeof(word));
    (void)wc_book_get_word(app->index, &word);
    const char * text = (word.word != NULL) ? word.word : "";
    const char * phonetic = (word.phonetic != NULL) ? word.phonetic : "";
    wc_font_id_t font = WC_FONT_LAT24;
    int16_t y = 26;

    if (text_width(WC_FONT_LAT24, WC_FONT_LAT24, text) > UI_BODY_WIDTH)
    {
        font = WC_FONT_LAT16;
        y = 32;

        if (text_width(WC_FONT_LAT16, WC_FONT_LAT16, text) > UI_BODY_WIDTH)
        {
            font = WC_FONT_LAT12;
            y = 35;
        }
    }

    text_center(font, font, y, text, EPD_MONO_BLACK);
    text_center(WC_FONT_LAT14, WC_FONT_LAT14, 58, phonetic, EPD_MONO_BLACK);
}


static void draw_meaning(const wc_app_t * app)
{
    wc_word_t word;
    memset(&word, 0, sizeof(word));
    (void)wc_book_get_word(app->index, &word);
    const char * meaning = (word.meaning != NULL) ? word.meaning : "";

    hline(32, 119, 76);

    if (app->meaning_shown)
    {
        (void)draw_wrapped(WC_FONT_CN16, WC_FONT_LAT16,
                           82, UI_BODY_WIDTH, 18, 2,
                           meaning, EPD_MONO_BLACK);
    }
}


static void draw_nav_arrows(void)
{
    const int16_t arrow_w = text_width(WC_FONT_LAT24, WC_FONT_LAT24, "→");

    text_at(WC_FONT_LAT24, WC_FONT_LAT24, UI_MARGIN, 120,
            "←", EPD_MONO_BLACK);
    text_at(WC_FONT_LAT24, WC_FONT_LAT24,
            (int16_t)(UI_WIDTH - UI_MARGIN - arrow_w), 120,
            "→", EPD_MONO_BLACK);
}


static void draw_no_book(void)
{
    text_center(WC_FONT_CN16, WC_FONT_CN16, 54, "暂无词书", EPD_MONO_BLACK);
    text_center(WC_FONT_CN12, WC_FONT_LAT12, 86, "请在APP下载词书", EPD_MONO_BLACK);
}


static void draw_fast_progress(const wc_app_t * app)
{
    char progress[20];
    uint16_t count = app->book->count;
    uint16_t shown = (count > 0U) ? (uint16_t)(app->fast_index + 1U) : 0U;

    snprintf(progress, sizeof(progress), "%u/%u",
             (unsigned)shown, (unsigned)count);
    text_center(WC_FONT_LAT24, WC_FONT_LAT24, 64, progress, EPD_MONO_BLACK);
}


static bool m_was_screensaver;


static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    DWT->CYCCNT = 0;
}


static uint32_t dwt_ms_since(uint32_t start)
{
    uint32_t cycles_per_ms = SystemCoreClock / 1000U;

    return (DWT->CYCCNT - start) / cycles_per_ms;
}


void wc_ui_init(void)
{
    m_was_screensaver = false;
    dwt_init();
    epd_mono_init();
    epd_mono_prepare_partial();

    NRF_LOG_INFO("UI: EPD ready.");
}


void wc_ui_render(const wc_app_t * app)
{
    uint32_t render_start = DWT->CYCCNT;
    uint32_t render_ticks = app_timer_cnt_get();

    epd_mono_clear(EPD_MONO_WHITE);

    bool custom_image = false;

    if (app->screensaver)
    {
        if (wc_media_draw_image())
        {
            custom_image = true;
        }
        else
        {
            epd_mono_clear(EPD_MONO_WHITE);
            wc_media_draw_bitmap(wc_default_screensaver);
        }
    }
    else
    {
        draw_header(app);

        if (app->book->count == 0U)
        {
            draw_no_book();
        }
        else if (app->fast_mode)
        {
            draw_fast_progress(app);
            draw_nav_arrows();
        }
        else
        {
            draw_word(app);
            draw_meaning(app);
            draw_nav_arrows();
        }
    }

    uint32_t draw_ms = dwt_ms_since(render_start);
    uint32_t start = DWT->CYCCNT;
    bool full_refresh = (app->screensaver != m_was_screensaver);

    if (full_refresh)
    {
        epd_mono_show_full();
    }
    else
    {
        epd_mono_show_partial();
    }

    m_was_screensaver = app->screensaver;
    uint32_t elapsed = dwt_ms_since(start);

    if (app->screensaver)
    {
        NRF_LOG_INFO("UI: SCREENSAVER (%s image)",
                     custom_image ? "custom" : "default");
    }
    else if (app->book->count == 0U)
    {
        NRF_LOG_INFO("UI: NO BOOKS");
    }
    else if (app->fast_mode)
    {
        NRF_LOG_INFO("UI: FAST %u/%u dir=%d",
                     (unsigned)(app->fast_index + 1U),
                     (unsigned)app->book->count,
                     (int)app->fast_dir);
    }
    else
    {
        NRF_LOG_INFO("UI: word %u/%u meaning=%u",
                     (unsigned)(app->index + 1U),
                     (unsigned)app->book->count,
                     (unsigned)app->meaning_shown);
    }
    uint32_t render_elapsed = app_timer_cnt_diff_compute(app_timer_cnt_get(), render_ticks);

    NRF_LOG_INFO("UI: draw=%u ms %s=%u ms total=%u ms",
                 (unsigned)draw_ms,
                 full_refresh ? "full" : "partial",
                 (unsigned)elapsed,
                 (unsigned)(((uint64_t)render_elapsed * 1000U) / APP_TIMER_TICKS(1000)));
}
