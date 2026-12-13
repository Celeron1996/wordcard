#ifndef WC_APP_H
#define WC_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "wc_button.h"
#include "wc_wordbook.h"

#define WC_MAX_WORDS 32

typedef enum
{
    WC_MODE_STUDY = 0,
    WC_MODE_BROWSE,
} wc_mode_t;

typedef enum
{
    WC_RESULT_NONE = 0,
    WC_RESULT_KNOWN = 1,
    WC_RESULT_UNKNOWN = -1,
} wc_result_t;

typedef struct
{
    const wc_wordbook_t * book;
    wc_mode_t             mode;
    uint16_t              index;
    bool                  revealed;
    wc_result_t           result;
    bool                  complete;
    bool                  dirty;
    bool                  familiar[WC_MAX_WORDS];
} wc_app_t;

void wc_app_init(void);

const wc_app_t * wc_app_state(void);
bool wc_app_take_dirty(void);
uint16_t wc_app_familiar_count(const wc_app_t * app);

void wc_app_handle_primary(wc_gesture_t gesture);
void wc_app_handle_mode(wc_gesture_t gesture);

/* BLE / remote-control API. */
bool wc_app_set_familiar(uint16_t index, bool familiar);
bool wc_app_set_mode(uint8_t mode);
void wc_app_reset_progress(void);
uint32_t wc_app_familiar_bitmap(const wc_app_t * app);

const char * wc_app_mode_name(wc_mode_t mode);

#endif /* WC_APP_H */
