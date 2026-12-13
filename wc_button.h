#ifndef WC_BUTTON_H
#define WC_BUTTON_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    WC_BTN_PRIMARY = 0,
    WC_BTN_MODE,
    WC_BTN_COUNT,
} wc_button_id_t;

typedef enum
{
    WC_GESTURE_SHORT = 0,
    WC_GESTURE_DOUBLE,
    WC_GESTURE_LONG,
} wc_gesture_t;

typedef struct
{
    wc_button_id_t id;
    wc_gesture_t   gesture;
} wc_button_event_t;

void wc_button_init(void);
bool wc_button_get_event(wc_button_event_t * event);

#endif /* WC_BUTTON_H */
