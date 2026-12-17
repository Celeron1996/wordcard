#ifndef WC_APP_H
#define WC_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "wc_button.h"
#include "wc_wordbook.h"

#define WC_BROWSE_SAVE_DELTA      200U
#define WC_BROWSE_SAVE_INTERVAL_S (4U * 60U * 60U)

typedef enum
{
    WC_REVEAL_NONE = 0,
    WC_REVEAL_LEFT,
    WC_REVEAL_RIGHT,
} wc_reveal_mark_t;

typedef struct
{
    const wc_wordbook_t * book;
    uint16_t              index;          /* actual displayed word (0-based) */
    bool                  meaning_shown;
    wc_reveal_mark_t      reveal_mark;    /* -> when revealed by right, <- by left */
    bool                  fast_mode;
    uint16_t              fast_index;     /* preview position while fast browsing */
    int8_t                fast_dir;       /* +1 right/forward, -1 left/backward */
    bool                  dirty;
    bool                  status_dirty;
    bool                  screensaver;
    bool                  screensaver_enabled;
    uint16_t              screensaver_timeout_s;
    uint16_t              idle_seconds;
} wc_app_t;

void wc_app_init(void);
void wc_app_adopt_book(const wc_wordbook_t * book);

const wc_app_t * wc_app_state(void);
bool wc_app_take_dirty(void);
bool wc_app_take_status_dirty(void);

void wc_app_handle_button(wc_button_id_t id, wc_gesture_t gesture);
void wc_app_tick_fast(void);

/* Screensaver control. */
void wc_app_enter_screensaver(void);
void wc_app_media_changed(void);
void wc_app_tick_1s(void);
bool wc_app_set_screensaver_config(bool enabled, uint16_t timeout_s);
void wc_app_get_screensaver_config(bool * enabled, uint16_t * timeout_s);

#endif /* WC_APP_H */
