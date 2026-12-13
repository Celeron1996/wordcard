#ifndef WC_BLE_H
#define WC_BLE_H

#include <stdbool.h>

#include "ble.h"

/** Add the WordCard custom GATT service. Call after the BLE stack is enabled. */
void wc_ble_init(void);

/** Forward BLE events from the application's BLE event handler. */
void wc_ble_on_ble_evt(ble_evt_t const * p_ble_evt);

/** Process a pending command from the main loop (safe for LittleFS/flash). */
void wc_ble_process(void);

/** Notify the current progress characteristic, if subscribed. */
void wc_ble_notify_progress(void);

bool wc_ble_is_connected(void);

#endif /* WC_BLE_H */
