#ifndef WC_UI_H
#define WC_UI_H

#include "wc_app.h"

/** Initialize the EPD and enter partial-refresh mode. */
void wc_ui_init(void);

/** Draw the current application state and push it to the panel. */
void wc_ui_render(const wc_app_t * app);

#endif /* WC_UI_H */
