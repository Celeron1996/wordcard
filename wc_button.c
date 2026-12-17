#include "wc_button.h"

#include <stddef.h>
#include <stdlib.h>

#include "app_error.h"
#include "app_timer.h"
#include "boards.h"
#include "nrf_gpio.h"

#define WC_BUTTON_SCAN_MS          10U
#define WC_BUTTON_DEBOUNCE_TICKS   2U
#define WC_BUTTON_LONG_TICKS       (3000U / WC_BUTTON_SCAN_MS)
#define WC_BUTTON_DUAL_WINDOW_TICKS    (300U / WC_BUTTON_SCAN_MS)
#define WC_BUTTON_DUAL_LONG_TICKS      (3000U / WC_BUTTON_SCAN_MS)
#define WC_BUTTON_QUEUE_SIZE       8U

APP_TIMER_DEF(m_scan_timer);

typedef struct
{
    uint8_t  pin;
    bool     raw_pressed;
    bool     stable_pressed;
    uint8_t  debounce_ticks;
    uint32_t press_ticks;
    uint32_t press_start_tick;
    bool     long_fired;
    bool     long_active;
    bool     suppress_short;
} wc_button_state_t;

static wc_button_state_t m_buttons[WC_BTN_COUNT];
static uint32_t m_tick;

static bool m_dual_active;
static uint32_t m_dual_ticks;
static bool m_dual_fired;

static volatile uint8_t m_queue_head;
static volatile uint8_t m_queue_tail;
static wc_button_event_t m_queue[WC_BUTTON_QUEUE_SIZE];


static void queue_push(wc_button_id_t id, wc_gesture_t gesture)
{
    uint8_t next = (uint8_t)((m_queue_head + 1U) % WC_BUTTON_QUEUE_SIZE);

    if (next == m_queue_tail)
    {
        return; /* Drop the event if the main loop is too slow. */
    }

    m_queue[m_queue_head].id = id;
    m_queue[m_queue_head].gesture = gesture;
    m_queue_head = next;
}


static void button_pressed(wc_button_state_t * state)
{
    state->press_ticks = 0;
    state->press_start_tick = m_tick;
    state->long_fired = false;
    state->long_active = false;
    state->suppress_short = m_dual_active;
}


static void button_released(wc_button_id_t id, wc_button_state_t * state)
{
    if (state->long_active)
    {
        queue_push(id, WC_GESTURE_LONG_END);
        state->long_active = false;
    }
    else if (!state->long_fired && !state->suppress_short)
    {
        queue_push(id, WC_GESTURE_SHORT);
    }

    state->long_fired = false;
    state->suppress_short = false;
}


static void scan_tick(void * p_context)
{
    (void)p_context;

    m_tick++;

    for (uint8_t i = 0; i < WC_BTN_COUNT; i++)
    {
        wc_button_state_t * state = &m_buttons[i];
        bool raw_pressed = (nrf_gpio_pin_read(state->pin) == 0U);

        if (raw_pressed != state->raw_pressed)
        {
            state->raw_pressed = raw_pressed;
            state->debounce_ticks = 0;
        }
        else if (state->debounce_ticks < WC_BUTTON_DEBOUNCE_TICKS)
        {
            state->debounce_ticks++;

            if (state->debounce_ticks == WC_BUTTON_DEBOUNCE_TICKS)
            {
                if (raw_pressed != state->stable_pressed)
                {
                    state->stable_pressed = raw_pressed;

                    if (raw_pressed)
                    {
                        button_pressed(state);
                    }
                    else
                    {
                        button_released((wc_button_id_t)i, state);
                    }
                }
            }
        }
    }

    bool both_pressed = m_buttons[WC_BTN_PRIMARY].stable_pressed &&
                        m_buttons[WC_BTN_SECONDARY].stable_pressed;

    if (both_pressed && !m_dual_active &&
        !m_buttons[WC_BTN_PRIMARY].long_fired &&
        !m_buttons[WC_BTN_SECONDARY].long_fired)
    {
        int32_t delta = (int32_t)m_buttons[WC_BTN_PRIMARY].press_start_tick -
                        (int32_t)m_buttons[WC_BTN_SECONDARY].press_start_tick;

        if (labs(delta) <= (int32_t)WC_BUTTON_DUAL_WINDOW_TICKS)
        {
            m_dual_active = true;
            m_dual_ticks = 0;
            m_dual_fired = false;
            m_buttons[WC_BTN_PRIMARY].long_active = false;
            m_buttons[WC_BTN_SECONDARY].long_active = false;
            m_buttons[WC_BTN_PRIMARY].suppress_short = true;
            m_buttons[WC_BTN_SECONDARY].suppress_short = true;
        }
    }

    if (m_dual_active)
    {
        if (both_pressed)
        {
            m_dual_ticks++;

            if (!m_dual_fired && (m_dual_ticks >= WC_BUTTON_DUAL_LONG_TICKS))
            {
                queue_push(WC_BTN_BOTH, WC_GESTURE_BOTH_LONG);
                m_dual_fired = true;
                m_buttons[WC_BTN_PRIMARY].suppress_short = true;
                m_buttons[WC_BTN_SECONDARY].suppress_short = true;
            }
        }
        else
        {
            /* The pair was released before/after the dual-long event.
             * Consume both buttons until they are released again. */
            m_dual_active = false;
            m_dual_fired = false;
            m_buttons[WC_BTN_PRIMARY].long_active = false;
            m_buttons[WC_BTN_SECONDARY].long_active = false;
            m_buttons[WC_BTN_PRIMARY].suppress_short = true;
            m_buttons[WC_BTN_SECONDARY].suppress_short = true;
            m_buttons[WC_BTN_PRIMARY].long_fired = true;
            m_buttons[WC_BTN_SECONDARY].long_fired = true;
        }
    }
    else
    {
        for (uint8_t i = 0; i < WC_BTN_COUNT; i++)
        {
            wc_button_state_t * state = &m_buttons[i];

            if (!state->stable_pressed)
            {
                continue;
            }

            if (state->press_ticks < 0xFFFFFFFFU)
            {
                state->press_ticks++;
            }

            if (!state->long_fired &&
                (state->press_ticks >= WC_BUTTON_LONG_TICKS))
            {
                queue_push((wc_button_id_t)i, WC_GESTURE_LONG);
                state->long_fired = true;
                state->long_active = true;
                state->suppress_short = true;
            }
        }
    }
}


void wc_button_init(void)
{
    for (uint8_t i = 0; i < WC_BTN_COUNT; i++)
    {
        wc_button_state_t * state = &m_buttons[i];

        state->pin = (i == WC_BTN_PRIMARY) ? (uint8_t)BUTTON_1 : (uint8_t)BUTTON_2;
        state->raw_pressed = false;
        state->stable_pressed = false;
        state->debounce_ticks = 0;
        state->press_ticks = 0;
        state->press_start_tick = 0;
        state->long_fired = false;
        state->long_active = false;
        state->suppress_short = false;

        nrf_gpio_cfg_input(state->pin, NRF_GPIO_PIN_PULLUP);
    }

    m_tick = 0;
    m_dual_active = false;
    m_dual_ticks = 0;
    m_dual_fired = false;
    m_queue_head = 0;
    m_queue_tail = 0;

    APP_ERROR_CHECK(app_timer_create(&m_scan_timer, APP_TIMER_MODE_REPEATED, scan_tick));
    APP_ERROR_CHECK(app_timer_start(m_scan_timer, APP_TIMER_TICKS(WC_BUTTON_SCAN_MS), NULL));
}


bool wc_button_get_event(wc_button_event_t * event)
{
    if ((event == NULL) || (m_queue_tail == m_queue_head))
    {
        return false;
    }

    *event = m_queue[m_queue_tail];
    m_queue_tail = (uint8_t)((m_queue_tail + 1U) % WC_BUTTON_QUEUE_SIZE);
    return true;
}


bool wc_button_any_pressed(void)
{
    return m_buttons[WC_BTN_PRIMARY].stable_pressed ||
           m_buttons[WC_BTN_SECONDARY].stable_pressed;
}
