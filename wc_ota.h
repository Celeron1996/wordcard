#ifndef WC_OTA_H
#define WC_OTA_H

#include <stdbool.h>
#include <stdint.h>

#include "wc_ota_layout.h"

#define WC_FW_VERSION_MAJOR     1U
#define WC_FW_VERSION_MINOR     6U
#define WC_FW_VERSION_PATCH     2U

void wc_ota_init(void);

bool wc_ota_begin(uint32_t size, uint32_t expected_crc);
bool wc_ota_append_chunk(const uint8_t * data, uint16_t len);
bool wc_ota_finish(void);
void wc_ota_abort(void);
void wc_ota_request_abort(void);
void wc_ota_process(void);

bool wc_ota_active(void);
uint32_t wc_ota_received(void);
uint32_t wc_ota_expected(void);

#endif /* WC_OTA_H */
