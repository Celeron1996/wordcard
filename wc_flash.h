#ifndef WC_FLASH_H
#define WC_FLASH_H

#include <stdbool.h>
#include <stdint.h>

/* External SPI NOR flash on the nRF52832 board:
 *   SCK  P0.03
 *   MOSI P0.02
 *   MISO P0.28
 *   CS   P0.29 (F_CS)
 * The SD card shares the same bus; its CS (P0.12) is kept high.
 */

void wc_flash_init(void);

bool wc_flash_is_present(void);
uint32_t wc_flash_size_bytes(void);
uint32_t wc_flash_block_count(void);
uint32_t wc_flash_jedec_id(void);

bool wc_flash_read(uint32_t address, void * buffer, uint32_t length);
bool wc_flash_write(uint32_t address, const void * buffer, uint32_t length);
bool wc_flash_erase_sector(uint32_t address);
bool wc_flash_wait_ready(uint32_t timeout_ms);

#endif /* WC_FLASH_H */
