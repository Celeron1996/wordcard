#ifndef EPD_H
#define EPD_H

#include <stdint.h>
#include <stdbool.h>

/*
 * OSPTEK 1.54" 240x240 6-color EPD, IST7513 controller, 4-wire SPI.
 *
 * Wiring (nRF52832 board P7 header, 2x5 2.54 mm):
 *   EPD CN1 pin 1 (BUSY) -> P7 pin 8  (P0.22)
 *   EPD CN1 pin 2 (RST)  -> P7 pin 7  (P0.23)
 *   EPD CN1 pin 3 (DC)   -> P7 pin 6  (P0.24)
 *   EPD CN1 pin 4 (CS)   -> P7 pin 5  (P0.25)
 *   EPD CN1 pin 5 (CLK)  -> P7 pin 4  (P0.26)
 *   EPD CN1 pin 6 (SDA)  -> P7 pin 3  (P0.27)
 *   EPD CN1 pin 7 (VDD)  -> P7 pin 10 (3.3 V)
 *   EPD CN1 pin 8 (GND)  -> P7 pin 9  (GND)
 *
 * P7 pins 1 and 2 are not used.
 *
 * The display is not connected yet, so the demo is disabled by default.
 * After wiring, set EPD_DEMO_ENABLE to 1 and rebuild.
 */

#define EPD_ENABLE          1
#define EPD_DEMO_ENABLE     0
#define EPD_TEST_MODE       0

#define EPD_WIDTH           240
#define EPD_HEIGHT          240
#define EPD_FRAME_BYTES     (EPD_WIDTH * EPD_HEIGHT / 2)

typedef enum
{
    EPD_COLOR_BLACK  = 0x0,
    EPD_COLOR_WHITE  = 0x1,
    EPD_COLOR_YELLOW = 0x2,
    EPD_COLOR_RED    = 0x3,
    EPD_COLOR_BLUE   = 0x5,
    EPD_COLOR_GREEN  = 0x6,
} epd_color_t;

#if EPD_ENABLE
void epd_init(void);
void epd_clear(epd_color_t color);
void epd_set_pixel(uint16_t x, uint16_t y, epd_color_t color);
void epd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, epd_color_t color);
void epd_display(void);
void epd_test_pattern(void);
void epd_sleep(void);

#if EPD_TEST_MODE
void epd_test_run(void);
#endif
#endif

#endif /* EPD_H */
