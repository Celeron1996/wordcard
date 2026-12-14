#ifndef EPD_MONO_H
#define EPD_MONO_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Zhengzhou Zhongjingyuan 1.54" 152x152 monochrome EPD, SSD1680.
 *
 * Module connector, 1x8 2.54 mm (module pin order):
 *   1 GND
 *   2 VCC   3.3 V
 *   3 SCL   SPI clock
 *   4 SDA   SPI MOSI
 *   5 RES#  reset, active low
 *   6 DC    data/command
 *   7 CS    chip select, active low
 *   8 BUSY  busy high
 *
 * nRF52832 P7 header mapping:
 *   module 3 SCL  -> P7 pin 4  (P0.26)
 *   module 4 SDA  -> P7 pin 3  (P0.27)
 *   module 5 RES  -> P7 pin 7  (P0.23)
 *   module 6 DC   -> P7 pin 6  (P0.24)
 *   module 7 CS   -> P7 pin 5  (P0.25)
 *   module 8 BUSY -> P7 pin 8  (P0.22)
 *   module 1 GND  -> P7 pin 9  (GND)
 *   module 2 VCC  -> P7 pin 10 (3.3 V)
 */

#define EPD_MONO_ENABLE         1
#define EPD_MONO_DEMO_ENABLE    0
#define EPD_MONO_TEST_MODE      0

/* The panel's source scan order is reversed relative to logical X. */
#define EPD_MONO_MIRROR_X       1

#define EPD_MONO_WIDTH          152
#define EPD_MONO_HEIGHT         152
#define EPD_MONO_FRAME_BYTES    (EPD_MONO_WIDTH * EPD_MONO_HEIGHT / 8)

/* Force a full refresh after this many partial refreshes to clear ghosting. */
#define EPD_MONO_FULL_REFRESH_PARTIALS  10U

typedef enum
{
    EPD_MONO_BLACK = 0,
    EPD_MONO_WHITE = 1,
} epd_mono_color_t;

#if EPD_MONO_ENABLE
void epd_mono_init(void);
void epd_mono_clear(epd_mono_color_t color);
void epd_mono_set_pixel(uint16_t x, uint16_t y, epd_mono_color_t color);
void epd_mono_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, epd_mono_color_t color);

void epd_mono_show_full(void);
void epd_mono_show_fast1(void);
void epd_mono_show_fast2(void);
void epd_mono_prepare_partial(void);
/* Returns true when the anti-ghosting full refresh was performed. */
bool epd_mono_show_partial(void);
void epd_mono_sleep(void);

#if EPD_MONO_TEST_MODE
void epd_mono_test_run(void);
#endif
#endif

#endif /* EPD_MONO_H */
