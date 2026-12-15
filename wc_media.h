#ifndef WC_MEDIA_H
#define WC_MEDIA_H

#include <stdbool.h>
#include <stdint.h>

#define WC_MEDIA_WIDTH          152U
#define WC_MEDIA_HEIGHT         152U
#define WC_MEDIA_PAGE_BYTES     ((WC_MEDIA_WIDTH * WC_MEDIA_HEIGHT) / 8U)

/* Scan LittleFS for a stored custom screensaver image. */
void wc_media_init(void);

/* Streaming BLE upload of the custom screensaver image (2888 bytes). */
bool wc_media_upload_active(void);
bool wc_media_begin_image(uint16_t length);
bool wc_media_append_chunk(const uint8_t * data, uint16_t len);
bool wc_media_finish_image(void);
void wc_media_abort_upload(void);

bool wc_media_delete_image(void);
bool wc_media_has_image(void);

/* Draw black pixels into the already-cleared EPD frame. */
bool wc_media_draw_image(void);
void wc_media_draw_bitmap(const uint8_t * data);

#endif /* WC_MEDIA_H */
