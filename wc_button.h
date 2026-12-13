#ifndef WC_BUTTON_H
#define WC_BUTTON_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    WC_BTN_PRIMARY = 0,   /* SW1 / BUTTON1: check mark */
    WC_BTN_SECONDARY,     /* SW2 / BUTTON2: cross mark */
    WC_BTN_COUNT,
    WC_BTN_BOTH = 0xFF,
} wc_button_id_t;

typedef enum
{
    WC_GESTURE_SHORT = 0,
    WC_GESTURE_LONG,
    WC_GESTURE_BOTH_LONG,
} wc_gesture_t;

typedef struct
{
    wc_button_id_t id;
    wc_gesture_t   gesture;
} wc_button_event_t;

void wc_button_init(void);
bool wc_button_get_event(wc_button_event_t * event);

#endif /* WC_BUTTON_H */
