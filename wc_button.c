#include "wc_button.h"

#include <stddef.h>

#include "app_error.h"
#include "app_timer.h"
#include "boards.h"
#include "nrf_gpio.h"

#define WC_BUTTON_SCAN_MS       10U
#define WC_BUTTON_DEBOUNCE_TICKS 2U
#define WC_BUTTON_LONG_TICKS    (700U / WC_BUTTON_SCAN_MS)
#define WC_BUTTON_DOUBLE_TICKS  (320U / WC_BUTTON_SCAN_MS)
#define WC_BUTTON_QUEUE_SIZE    8U

APP_TIMER_DEF(m_scan_timer);

typedef struct
{
    uint8_t  pin;
    bool     raw_pressed;
    bool     stable_pressed;
    uint8_t  debounce_ticks;
    uint16_t press_ticks;
    uint16_t release_ticks;
    bool     long_fired;
    bool     pending_short;
} wc_button_state_t;

static wc_button_state_t m_buttons[WC_BTN_COUNT];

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


static void button_press(wc_button_state_t * state)
{
    state->press_ticks = 0;
    state->long_fired = false;
    /* pending_short is intentionally kept: this press can complete a double click. */
}


static void button_release(wc_button_id_t id, wc_button_state_t * state)
{
    if (state->long_fired)
    {
        state->long_fired = false;
    }
    else if (state->pending_short)
    {
        queue_push(id, WC_GESTURE_DOUBLE);
        state->pending_short = false;
    }
    else
    {
        state->pending_short = true;
        state->release_ticks = 0;
    }
}


static void scan_tick(void * p_context)
{
    (void)p_context;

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
                        button_press(state);
                    }
                    else
                    {
                        button_release((wc_button_id_t)i, state);
                    }
                }
            }
        }

        if (state->stable_pressed)
        {
            if (state->press_ticks < 0xFFFFU)
            {
                state->press_ticks++;
            }

            if (!state->long_fired && (state->press_ticks >= WC_BUTTON_LONG_TICKS))
            {
                queue_push((wc_button_id_t)i, WC_GESTURE_LONG);
                state->long_fired = true;
                state->pending_short = false;
            }
        }
        else if (state->pending_short)
        {
            if (state->release_ticks < 0xFFFFU)
            {
                state->release_ticks++;
            }

            if (state->release_ticks >= WC_BUTTON_DOUBLE_TICKS)
            {
                queue_push((wc_button_id_t)i, WC_GESTURE_SHORT);
                state->pending_short = false;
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
        state->release_ticks = 0;
        state->long_fired = false;
        state->pending_short = false;

        nrf_gpio_cfg_input(state->pin, NRF_GPIO_PIN_PULLUP);
    }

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
