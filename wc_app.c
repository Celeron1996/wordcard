#include "wc_app.h"

#include <stddef.h>
#include <string.h>

#include "nrf_log.h"
#include "wc_book.h"
#include "wc_store.h"

static wc_app_t m_app;


static bool familiar_get(const wc_app_t * app, uint16_t index)
{
    if (index >= WC_MAX_WORDS)
    {
        return false;
    }

    return (app->familiar[index >> 3] &
            (uint8_t)(1U << (index & 7U))) != 0U;
}


static void familiar_set(wc_app_t * app, uint16_t index, bool value)
{
    if (index >= WC_MAX_WORDS)
    {
        return;
    }

    uint8_t mask = (uint8_t)(1U << (index & 7U));

    if (value)
    {
        app->familiar[index >> 3] |= mask;
    }
    else
    {
        app->familiar[index >> 3] &= (uint8_t)~mask;
    }
}

static const char * result_name(wc_result_t result)
{
    switch (result)
    {
        case WC_RESULT_KNOWN:   return "known";
        case WC_RESULT_UNKNOWN: return "unknown";
        default:                return "none";
    }
}


static int16_t next_unfamiliar(uint16_t from, int8_t direction)
{
    uint16_t count = m_app.book->count;

    if (count == 0U)
    {
        return -1;
    }

    int16_t index = (int16_t)from;

    for (uint16_t step = 0; step < count; step++)
    {
        index = (int16_t)(index + direction);

        if (index < 0)
        {
            index = (int16_t)(count - 1U);
        }
        else if ((uint16_t)index >= count)
        {
            index = 0;
        }

        if ((uint16_t)index < WC_MAX_WORDS)
        {
            if (!familiar_get(&m_app, (uint16_t)index))
            {
                return index;
            }
        }
    }

    return -1;
}


static int16_t first_unfamiliar(void)
{
    for (uint16_t i = 0; i < m_app.book->count; i++)
    {
        if (!familiar_get(&m_app, i))
        {
            return (int16_t)i;
        }
    }

    return -1;
}


static void save_progress(void)
{
    if (!wc_store_ready() || (m_app.book->count == 0U))
    {
        return;
    }

    if (!wc_store_save(m_app.familiar, m_app.book->count,
                       m_app.index, (uint8_t)m_app.mode))
    {
        NRF_LOG_WARNING("STORE: progress save failed.");
    }
}


static void reset_idle(void)
{
    m_app.idle_seconds = 0;
}


static void refresh_navigation(void)
{
    int16_t first = first_unfamiliar();

    if (first < 0)
    {
        m_app.complete = true;
    }
    else
    {
        m_app.complete = false;

        if ((m_app.index >= m_app.book->count) ||
            familiar_get(&m_app, m_app.index))
        {
            m_app.index = (uint16_t)first;
        }
    }

    m_app.revealed = false;
    m_app.result = WC_RESULT_NONE;
    m_app.dirty = true;
}


static void begin_word(uint16_t index)
{
    m_app.index = index;
    m_app.revealed = false;
    m_app.result = WC_RESULT_NONE;
    m_app.dirty = true;
}


static void advance(int8_t direction)
{
    int16_t next = next_unfamiliar(m_app.index, direction);

    if (next < 0)
    {
        m_app.complete = true;
        m_app.revealed = false;
        m_app.result = WC_RESULT_NONE;
        m_app.dirty = true;
        NRF_LOG_INFO("Wordbook complete.");
    }
    else
    {
        begin_word((uint16_t)next);
        wc_word_t word;
        const char * word_text = wc_book_get_word(m_app.index, &word)
                                 ? word.word : "";
        NRF_LOG_INFO("Next word %u/%u: %s",
                     (unsigned)(m_app.index + 1U),
                     (unsigned)m_app.book->count,
                     word_text);
    }
}


static void mark_familiar(void)
{
    if (m_app.complete || (m_app.index >= m_app.book->count))
    {
        return;
    }

    familiar_set(&m_app, m_app.index, true);
    wc_word_t word;
    const char * word_text = wc_book_get_word(m_app.index, &word)
                             ? word.word : "";
    NRF_LOG_INFO("Familiar: %s (%u/%u)",
                 word_text,
                 (unsigned)wc_app_familiar_count(&m_app),
                 (unsigned)m_app.book->count);

    advance(1);
    save_progress();
}


void wc_app_reset_progress(void)
{
    reset_idle();

    if (m_app.book->count == 0U)
    {
        m_app.index = 0;
        m_app.revealed = false;
        m_app.result = WC_RESULT_NONE;
        m_app.complete = true;
        m_app.dirty = true;
        NRF_LOG_INFO("No wordbooks to reset, staying on completion page.");
        return;
    }

    memset(m_app.familiar, 0, sizeof(m_app.familiar));
    m_app.complete = false;
    begin_word(0);
    NRF_LOG_INFO("Wordbook progress reset.");
    save_progress();
}


static void toggle_mode(void)
{
    reset_idle();
    m_app.mode = (m_app.mode == WC_MODE_STUDY) ? WC_MODE_BROWSE : WC_MODE_STUDY;
    m_app.revealed = false;
    m_app.result = WC_RESULT_NONE;

    int16_t next = first_unfamiliar();

    if (next < 0)
    {
        m_app.complete = true;
    }
    else
    {
        m_app.complete = false;
        m_app.index = (uint16_t)next;
    }

    m_app.dirty = true;
    NRF_LOG_INFO("Mode: %s, word %u/%u",
                 wc_app_mode_name(m_app.mode),
                 (unsigned)(m_app.index + 1U),
                 (unsigned)m_app.book->count);
    save_progress();
}


void wc_app_init(void)
{
    memset(&m_app, 0, sizeof(m_app));
    m_app.book = wc_book_active();
    m_app.mode = WC_MODE_STUDY;
    m_app.index = 0;
    m_app.revealed = false;
    m_app.result = WC_RESULT_NONE;
    m_app.complete = (m_app.book->count == 0U);
    m_app.dirty = true;
    m_app.screensaver = false;
    m_app.screensaver_enabled = true;
    m_app.screensaver_timeout_s = 120;
    m_app.idle_seconds = 0;

    uint16_t stored_count = 0;
    uint16_t stored_index = 0;
    uint8_t  stored_mode = 0;

    if (wc_store_load(m_app.familiar, WC_MAX_WORDS, &stored_count,
                      &stored_index, &stored_mode) &&
        (stored_count == m_app.book->count))
    {
        m_app.mode = (stored_mode == 1U) ? WC_MODE_BROWSE : WC_MODE_STUDY;
        m_app.index = stored_index;

        int16_t first = first_unfamiliar();

        if (first < 0)
        {
            m_app.complete = true;
            m_app.index = 0;
        }
        else
        {
            m_app.complete = false;
            if (familiar_get(&m_app, m_app.index))
            {
                m_app.index = (uint16_t)first;
            }
        }

        NRF_LOG_INFO("STORE: restored familiar %u/%u, word %u, mode %s.",
                     (unsigned)wc_app_familiar_count(&m_app),
                     (unsigned)m_app.book->count,
                     (unsigned)(m_app.index + 1U),
                     wc_app_mode_name(m_app.mode));
    }
    else
    {
        memset(m_app.familiar, 0, sizeof(m_app.familiar));
        NRF_LOG_INFO("STORE: no saved progress, starting fresh.");
    }

    bool settings_enabled = false;
    uint16_t settings_timeout = 0;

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

    m_app.book = book;
    memset(m_app.familiar, 0, sizeof(m_app.familiar));
    m_app.mode = WC_MODE_STUDY;
    m_app.index = 0;
    m_app.revealed = false;
    m_app.result = WC_RESULT_NONE;
    m_app.complete = (book->count == 0U);
    m_app.screensaver = false;
    m_app.idle_seconds = 0;
    m_app.dirty = true;

    if (book->count > 0U)
    {
        save_progress();
    }

    NRF_LOG_INFO("BOOK: adopted %u words (complete=%u).",
                 (unsigned)book->count, (unsigned)m_app.complete);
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


uint16_t wc_app_familiar_count(const wc_app_t * app)
{
    uint16_t count = 0;
    uint16_t limit = app->book->count;

    if (limit > WC_MAX_WORDS)
    {
        limit = WC_MAX_WORDS;
    }

    for (uint16_t i = 0; i < limit; i++)
    {
        if (familiar_get(app, i))
        {
            count++;
        }
    }

    return count;
}


bool wc_app_set_familiar(uint16_t index, bool familiar)
{
    if ((index >= m_app.book->count) || (index >= WC_MAX_WORDS))
    {
        return false;
    }

    reset_idle();

    if (familiar_get(&m_app, index) == familiar)
    {
        return true;
    }

    familiar_set(&m_app, index, familiar);

    if (familiar && (index == m_app.index))
    {
        advance(1);
    }
    else
    {
        refresh_navigation();
    }

    save_progress();
    NRF_LOG_INFO("BLE familiar: word %u -> %u (%u/%u).",
                 (unsigned)(index + 1U),
                 (unsigned)familiar,
                 (unsigned)wc_app_familiar_count(&m_app),
                 (unsigned)m_app.book->count);
    return true;
}


void wc_app_enter_screensaver(void)
{
    if (m_app.screensaver)
    {
        return;
    }

    m_app.screensaver = true;
    m_app.idle_seconds = 0;
    m_app.dirty = true;
    NRF_LOG_INFO("Screensaver entered.");
}


static void exit_screensaver(void)
{
    if (!m_app.screensaver)
    {
        return;
    }

    m_app.screensaver = false;
    m_app.idle_seconds = 0;
    m_app.dirty = true;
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

    if (m_app.screensaver || !m_app.screensaver_enabled)
    {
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
    m_app.idle_seconds = 0;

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

    if (id == WC_BTN_BOTH)
    {
        if (m_app.screensaver)
        {
            exit_screensaver();
        }
        else if (gesture == WC_GESTURE_BOTH_LONG)
        {
            wc_app_enter_screensaver();
        }
        return;
    }

    if (m_app.screensaver)
    {
        exit_screensaver();
        return;
    }

    reset_idle();

    if (m_app.complete)
    {
        if (gesture == WC_GESTURE_LONG)
        {
            if (id == WC_BTN_PRIMARY)
            {
                wc_app_reset_progress();
            }
            else
            {
                toggle_mode();
            }
        }
        return;
    }

    if (m_app.mode == WC_MODE_STUDY)
    {
        if (gesture == WC_GESTURE_SHORT)
        {
            if (!m_app.revealed)
            {
                m_app.revealed = true;
                m_app.result = (id == WC_BTN_PRIMARY) ? WC_RESULT_KNOWN
                                                      : WC_RESULT_UNKNOWN;
                m_app.dirty = true;
                NRF_LOG_INFO("Reveal, result=%s.", result_name(m_app.result));
            }
            else
            {
                advance(1);
            }
        }
        else if (gesture == WC_GESTURE_LONG)
        {
            if (id == WC_BTN_PRIMARY)
            {
                mark_familiar();
            }
            else
            {
                toggle_mode();
            }
        }
    }
    else
    {
        if (gesture == WC_GESTURE_SHORT)
        {
            advance((id == WC_BTN_PRIMARY) ? 1 : -1);
        }
        else if (gesture == WC_GESTURE_LONG)
        {
            if (id == WC_BTN_PRIMARY)
            {
                mark_familiar();
            }
            else
            {
                toggle_mode();
            }
        }
    }

    NRF_LOG_INFO("State: mode=%s word=%u/%u revealed=%u result=%s complete=%u",
                 wc_app_mode_name(m_app.mode),
                 (unsigned)(m_app.index + 1U),
                 (unsigned)m_app.book->count,
                 (unsigned)m_app.revealed,
                 result_name(m_app.result),
                 (unsigned)m_app.complete);
}


const char * wc_app_mode_name(wc_mode_t mode)
{
    return (mode == WC_MODE_STUDY) ? "STUDY" : "BROWSE";
}
