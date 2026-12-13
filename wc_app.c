#include "wc_app.h"

#include <stddef.h>
#include <string.h>

#include "nrf_log.h"
#include "wc_store.h"

static wc_app_t m_app;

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
            if (!m_app.familiar[index])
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
        if (!m_app.familiar[i])
        {
            return (int16_t)i;
        }
    }

    return -1;
}


static void save_progress(void)
{
    if (!wc_store_ready())
    {
        return;
    }

    if (!wc_store_save(m_app.familiar, m_app.book->count,
                       m_app.index, (uint8_t)m_app.mode))
    {
        NRF_LOG_WARNING("STORE: progress save failed.");
    }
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
            m_app.familiar[m_app.index])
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
        NRF_LOG_INFO("Next word %u/%u: %s",
                     (unsigned)(m_app.index + 1U),
                     (unsigned)m_app.book->count,
                     m_app.book->words[m_app.index].word);
    }
}


static void mark_familiar(void)
{
    if (m_app.complete || (m_app.index >= m_app.book->count))
    {
        return;
    }

    m_app.familiar[m_app.index] = true;
    NRF_LOG_INFO("Familiar: %s (%u/%u)",
                 m_app.book->words[m_app.index].word,
                 (unsigned)wc_app_familiar_count(&m_app),
                 (unsigned)m_app.book->count);

    advance(1);
    save_progress();
}


void wc_app_reset_progress(void)
{
    memset(m_app.familiar, 0, sizeof(m_app.familiar));
    m_app.complete = false;
    begin_word(0);
    NRF_LOG_INFO("Wordbook progress reset.");
    save_progress();
}


static void toggle_mode(void)
{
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
    m_app.book = &wc_demo_book;
    m_app.mode = WC_MODE_STUDY;
    m_app.index = 0;
    m_app.revealed = false;
    m_app.result = WC_RESULT_NONE;
    m_app.complete = (m_app.book->count == 0U);
    m_app.dirty = true;

    bool familiar[WC_MAX_WORDS];
    uint16_t stored_count = 0;
    uint16_t stored_index = 0;
    uint8_t  stored_mode = 0;

    if (wc_store_load(familiar, WC_MAX_WORDS, &stored_count,
                      &stored_index, &stored_mode) &&
        (stored_count == m_app.book->count))
    {
        memcpy(m_app.familiar, familiar, sizeof(m_app.familiar));
        m_app.mode = (stored_mode == 0U) ? WC_MODE_STUDY : WC_MODE_BROWSE;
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
            if (m_app.familiar[m_app.index])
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
        NRF_LOG_INFO("STORE: no saved progress, starting fresh.");
    }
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

    for (uint16_t i = 0; i < app->book->count; i++)
    {
        if (app->familiar[i])
        {
            count++;
        }
    }

    return count;
}


uint32_t wc_app_familiar_bitmap(const wc_app_t * app)
{
    uint32_t bitmap = 0;

    for (uint16_t i = 0; (i < app->book->count) && (i < 32U); i++)
    {
        if (app->familiar[i])
        {
            bitmap |= (uint32_t)1U << i;
        }
    }

    return bitmap;
}


bool wc_app_set_familiar(uint16_t index, bool familiar)
{
    if ((index >= m_app.book->count) || (index >= WC_MAX_WORDS))
    {
        return false;
    }

    if (m_app.familiar[index] == familiar)
    {
        return true;
    }

    m_app.familiar[index] = familiar;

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


bool wc_app_set_mode(uint8_t mode)
{
    if (mode > 1U)
    {
        return false;
    }

    if ((uint8_t)m_app.mode == mode)
    {
        return true;
    }

    m_app.mode = (mode == 0U) ? WC_MODE_STUDY : WC_MODE_BROWSE;
    refresh_navigation();
    save_progress();

    NRF_LOG_INFO("BLE mode -> %s.", wc_app_mode_name(m_app.mode));
    return true;
}


void wc_app_handle_primary(wc_gesture_t gesture)
{
    if (m_app.complete)
    {
        if (gesture == WC_GESTURE_LONG)
        {
            wc_app_reset_progress();
        }
        return;
    }

    if (m_app.mode == WC_MODE_STUDY)
    {
        switch (gesture)
        {
            case WC_GESTURE_SHORT:
                if (!m_app.revealed)
                {
                    m_app.revealed = true;
                    m_app.result = WC_RESULT_KNOWN;
                    m_app.dirty = true;
                    NRF_LOG_INFO("Reveal, result=known.");
                }
                else
                {
                    advance(1);
                }
                break;

            case WC_GESTURE_DOUBLE:
                if (!m_app.revealed)
                {
                    m_app.revealed = true;
                    m_app.result = WC_RESULT_UNKNOWN;
                    m_app.dirty = true;
                    NRF_LOG_INFO("Reveal, result=unknown.");
                }
                else
                {
                    advance(1);
                }
                break;

            case WC_GESTURE_LONG:
                mark_familiar();
                break;

            default:
                break;
        }
    }
    else
    {
        switch (gesture)
        {
            case WC_GESTURE_SHORT:
                advance(1);
                break;

            case WC_GESTURE_DOUBLE:
                advance(-1);
                break;

            case WC_GESTURE_LONG:
                mark_familiar();
                break;

            default:
                break;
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


void wc_app_handle_mode(wc_gesture_t gesture)
{
    if (gesture == WC_GESTURE_SHORT)
    {
        toggle_mode();
    }
    else if (gesture == WC_GESTURE_LONG)
    {
        wc_app_reset_progress();
    }
}


const char * wc_app_mode_name(wc_mode_t mode)
{
    return (mode == WC_MODE_STUDY) ? "STUDY" : "BROWSE";
}
