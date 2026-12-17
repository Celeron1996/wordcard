#include "wc_app.h"

#include <stddef.h>
#include <string.h>

#include "app_timer.h"
#include "nrf_log.h"

#include "wc_book.h"
#include "wc_store.h"

static wc_app_t m_app;
static uint16_t m_last_saved_index;
static uint32_t m_seconds_since_save;
static uint32_t m_fast_last_tick;
static uint32_t m_fast_frac;


static void reset_idle(void)
{
    m_app.idle_seconds = 0;
}


static uint16_t index_distance(uint16_t a, uint16_t b)
{
    return (a >= b) ? (uint16_t)(a - b) : (uint16_t)(b - a);
}


static uint16_t wrap_index(uint16_t index, int32_t delta, uint16_t count)
{
    if (count == 0U)
    {
        return 0U;
    }

    int32_t value = (int32_t)index + delta;

    value %= (int32_t)count;
    if (value < 0)
    {
        value += (int32_t)count;
    }
    return (uint16_t)value;
}


static void save_browse_position(void)
{
    if (!wc_store_ready() || (m_app.book->count == 0U))
    {
        return;
    }

    uint16_t index = m_app.index;

    if (!wc_store_save_browse_position(index))
    {
        NRF_LOG_WARNING("STORE: browse position save failed.");
        return;
    }

    m_last_saved_index = index;
    m_seconds_since_save = 0U;
}


static void maybe_save_after_display(void)
{
    if (m_app.book->count == 0U)
    {
        return;
    }
    if (m_app.index == m_last_saved_index)
    {
        return;
    }

    uint16_t diff = index_distance(m_app.index, m_last_saved_index);

    if ((diff >= WC_BROWSE_SAVE_DELTA) ||
        (m_seconds_since_save > WC_BROWSE_SAVE_INTERVAL_S))
    {
        save_browse_position();
    }
}


static void browse_short_press(int8_t direction)
{
    uint16_t count = m_app.book->count;

    if (count == 0U)
    {
        return;
    }

    reset_idle();

    if (!m_app.meaning_shown)
    {
        m_app.meaning_shown = true;
        m_app.reveal_mark = (direction > 0) ? WC_REVEAL_RIGHT : WC_REVEAL_LEFT;
        m_app.dirty = true;
        NRF_LOG_INFO("Browse: reveal %u/%u via %s.",
                     (unsigned)(m_app.index + 1U),
                     (unsigned)count,
                     (direction > 0) ? "RIGHT" : "LEFT");
        return;
    }

    m_app.index = wrap_index(m_app.index, direction, count);
    m_app.meaning_shown = false;
    m_app.reveal_mark = WC_REVEAL_NONE;
    m_app.dirty = true;
    maybe_save_after_display();

    NRF_LOG_INFO("Browse: word %u/%u.",
                 (unsigned)(m_app.index + 1U),
                 (unsigned)count);
}


static void start_fast_browse(int8_t direction)
{
    uint16_t count = m_app.book->count;

    if (count == 0U)
    {
        return;
    }

    m_app.fast_mode = true;
    m_app.fast_dir = direction;
    m_app.fast_index = m_app.index;
    m_fast_last_tick = app_timer_cnt_get();
    m_fast_frac = 0U;
    m_app.dirty = true;
    reset_idle();

    NRF_LOG_INFO("Fast browse start at %u/%u, dir=%s.",
                 (unsigned)(m_app.fast_index + 1U),
                 (unsigned)count,
                 (direction > 0) ? "RIGHT" : "LEFT");
}


static void finish_fast_browse(void)
{
    if (!m_app.fast_mode)
    {
        return;
    }

    m_app.fast_mode = false;
    m_app.fast_dir = 0;
    m_app.index = m_app.fast_index;
    m_app.meaning_shown = false;
    m_app.reveal_mark = WC_REVEAL_NONE;
    m_app.dirty = true;
    reset_idle();
    maybe_save_after_display();

    NRF_LOG_INFO("Fast browse end at word %u/%u.",
                 (unsigned)(m_app.index + 1U),
                 (unsigned)m_app.book->count);
}


void wc_app_init(void)
{
    memset(&m_app, 0, sizeof(m_app));
    m_app.book = wc_book_active();
    m_app.index = 0U;
    m_app.meaning_shown = false;
    m_app.reveal_mark = WC_REVEAL_NONE;
    m_app.fast_mode = false;
    m_app.fast_index = 0U;
    m_app.fast_dir = 0;
    m_app.dirty = true;
    m_app.status_dirty = true;
    m_app.screensaver = false;
    m_app.screensaver_enabled = true;
    m_app.screensaver_timeout_s = 120U;
    m_app.idle_seconds = 0U;

    m_last_saved_index = 0U;
    m_seconds_since_save = 0U;
    m_fast_last_tick = app_timer_cnt_get();
    m_fast_frac = 0U;

    uint16_t saved_index = 0U;
    bool has_saved = wc_store_load_browse_position(&saved_index);

    if (has_saved && (m_app.book->count > 0U) &&
        (saved_index < m_app.book->count))
    {
        m_app.index = saved_index;
        m_last_saved_index = saved_index;
        NRF_LOG_INFO("STORE: restored browse position %u/%u.",
                     (unsigned)(m_app.index + 1U),
                     (unsigned)m_app.book->count);
    }
    else
    {
        NRF_LOG_INFO("STORE: no valid browse position, starting at word 1.");
    }

    bool settings_enabled = false;
    uint16_t settings_timeout = 0U;

    if (wc_store_load_settings(&settings_enabled, &settings_timeout))
    {
        m_app.screensaver_enabled = settings_enabled;
        m_app.screensaver_timeout_s = settings_timeout;
        NRF_LOG_INFO("STORE: restored screensaver enabled=%u timeout=%us.",
                     (unsigned)settings_enabled,
                     (unsigned)settings_timeout);
    }
    else
    {
        NRF_LOG_INFO("STORE: default screensaver enabled=1 timeout=120s.");
    }
}


void wc_app_adopt_book(const wc_wordbook_t * book)
{
    if (book == NULL)
    {
        return;
    }

    bool was_screensaver = m_app.screensaver;

    m_app.book = book;
    if (book->count == 0U)
    {
        m_app.index = 0U;
    }
    else if (m_app.index >= book->count)
    {
        m_app.index = 0U;
    }

    m_app.meaning_shown = false;
    m_app.reveal_mark = WC_REVEAL_NONE;
    m_app.fast_mode = false;
    m_app.fast_dir = 0;
    m_app.fast_index = m_app.index;
    m_fast_last_tick = app_timer_cnt_get();
    m_fast_frac = 0U;
    m_app.screensaver = false;
    m_app.idle_seconds = 0U;
    m_app.dirty = true;
    if (was_screensaver)
    {
        m_app.status_dirty = true;
    }

    NRF_LOG_INFO("BOOK: adopted %u words, browse word %u.",
                 (unsigned)book->count,
                 (unsigned)((book->count > 0U) ? (m_app.index + 1U) : 0U));
}


const wc_app_t * wc_app_state(void)
{
    return &m_app;
}


bool wc_app_take_dirty(void)
{
    bool dirty = m_app.dirty;

    m_app.dirty = false;
    return dirty;
}


bool wc_app_take_status_dirty(void)
{
    bool dirty = m_app.status_dirty;

    m_app.status_dirty = false;
    return dirty;
}


void wc_app_tick_fast(void)
{
    if (!m_app.fast_mode || m_app.screensaver)
    {
        return;
    }

    uint16_t count = m_app.book->count;

    if (count == 0U)
    {
        m_app.fast_mode = false;
        m_app.fast_dir = 0;
        return;
    }

    uint32_t now = app_timer_cnt_get();
    uint32_t delta_ticks = app_timer_cnt_diff_compute(now, m_fast_last_tick);

    if (delta_ticks == 0U)
    {
        return;
    }

    m_fast_last_tick = now;

    uint32_t delta_ms = (uint32_t)(((uint64_t)delta_ticks * 1000ULL) /
                                   APP_TIMER_TICKS(1000));
    if (delta_ms == 0U)
    {
        return;
    }

    /* Traverse roughly the full book in about 20 seconds regardless of size. */
    uint32_t rate = (uint32_t)count / 20U;
    if (rate < 5U)
    {
        rate = 5U;
    }
    if (rate > 300U)
    {
        rate = 300U;
    }

    uint64_t product = (uint64_t)delta_ms * (uint64_t)rate + m_fast_frac;
    uint32_t steps = (uint32_t)(product / 1000ULL);
    m_fast_frac = (uint32_t)(product % 1000ULL);

    if (steps == 0U)
    {
        return;
    }

    m_app.fast_index = wrap_index(m_app.fast_index,
                                  (m_app.fast_dir > 0)
                                      ? (int32_t)(steps % count)
                                      : -(int32_t)(steps % count),
                                  count);
    m_app.dirty = true;
    reset_idle();
}


void wc_app_enter_screensaver(void)
{
    if (m_app.screensaver)
    {
        return;
    }

    m_app.screensaver = true;
    m_app.idle_seconds = 0U;
    m_app.meaning_shown = false;
    m_app.reveal_mark = WC_REVEAL_NONE;
    m_app.fast_mode = false;
    m_app.fast_dir = 0;
    m_app.dirty = true;
    m_app.status_dirty = true;
    NRF_LOG_INFO("Screensaver entered.");
}


static void exit_screensaver(void)
{
    if (!m_app.screensaver)
    {
        return;
    }

    m_app.screensaver = false;
    m_app.idle_seconds = 0U;
    m_app.meaning_shown = false;
    m_app.reveal_mark = WC_REVEAL_NONE;
    m_app.fast_mode = false;
    m_app.fast_dir = 0;
    m_app.dirty = true;
    m_app.status_dirty = true;
    NRF_LOG_INFO("Screensaver exited.");
}


void wc_app_media_changed(void)
{
    if (m_app.screensaver)
    {
        m_app.dirty = true;
    }
}


void wc_app_tick_1s(void)
{
    if (wc_book_upload_active())
    {
        return;
    }

    if (m_seconds_since_save < 0xFFFFFFFFU)
    {
        m_seconds_since_save++;
    }

    if (m_app.book->count > 0U)
    {
        uint16_t diff = index_distance(m_app.index, m_last_saved_index);

        if ((m_app.index != m_last_saved_index) &&
            ((diff >= WC_BROWSE_SAVE_DELTA) ||
             (m_seconds_since_save > WC_BROWSE_SAVE_INTERVAL_S)))
        {
            save_browse_position();
        }
    }

    if (m_app.screensaver || !m_app.screensaver_enabled)
    {
        return;
    }

    if (m_app.fast_mode || wc_button_any_pressed())
    {
        m_app.idle_seconds = 0U;
        return;
    }

    if (m_app.idle_seconds < 0xFFFFU)
    {
        m_app.idle_seconds++;
    }

    if (m_app.idle_seconds >= m_app.screensaver_timeout_s)
    {
        wc_app_enter_screensaver();
    }
}


bool wc_app_set_screensaver_config(bool enabled, uint16_t timeout_s)
{
    if ((timeout_s < 10U) || (timeout_s > 86400U))
    {
        return false;
    }

    m_app.screensaver_enabled = enabled;
    m_app.screensaver_timeout_s = timeout_s;
    m_app.idle_seconds = 0U;
    m_app.status_dirty = true;

    if (!enabled && m_app.screensaver)
    {
        exit_screensaver();
    }

    if (wc_store_ready() &&
        !wc_store_save_settings(enabled, timeout_s))
    {
        NRF_LOG_WARNING("STORE: screensaver settings save failed.");
    }

    NRF_LOG_INFO("Screensaver config: enabled=%u timeout=%us.",
                 (unsigned)enabled, (unsigned)timeout_s);
    return true;
}


void wc_app_get_screensaver_config(bool * enabled, uint16_t * timeout_s)
{
    if (enabled != NULL)
    {
        *enabled = m_app.screensaver_enabled;
    }
    if (timeout_s != NULL)
    {
        *timeout_s = m_app.screensaver_timeout_s;
    }
}


void wc_app_handle_button(wc_button_id_t id, wc_gesture_t gesture)
{
    if (wc_book_upload_active())
    {
        return;
    }

    if (m_app.screensaver)
    {
        if (gesture == WC_GESTURE_LONG_END)
        {
            return;
        }
        if (id == WC_BTN_BOTH)
        {
            if (gesture == WC_GESTURE_BOTH_LONG)
            {
                exit_screensaver();
            }
            return;
        }
        exit_screensaver();
        return;
    }

    if (id == WC_BTN_BOTH)
    {
        if (gesture == WC_GESTURE_BOTH_LONG)
        {
            wc_app_enter_screensaver();
        }
        return;
    }

    if (m_app.fast_mode)
    {
        if (gesture == WC_GESTURE_LONG_END)
        {
            if (((m_app.fast_dir > 0) && (id == WC_BTN_PRIMARY)) ||
                ((m_app.fast_dir < 0) && (id == WC_BTN_SECONDARY)))
            {
                finish_fast_browse();
            }
        }
        return;
    }

    reset_idle();

    if (m_app.book->count == 0U)
    {
        return;
    }

    if (gesture == WC_GESTURE_SHORT)
    {
        browse_short_press((id == WC_BTN_PRIMARY) ? 1 : -1);
    }
    else if (gesture == WC_GESTURE_LONG)
    {
        start_fast_browse((id == WC_BTN_PRIMARY) ? 1 : -1);
    }
}
