#ifndef WC_BOOK_H
#define WC_BOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "wc_font_data.h"
#include "wc_wordbook.h"

#define WC_BOOK_MAX_PACKAGE         16384U
#define WC_BOOK_MAX_WORDS           32U
#define WC_BOOK_MAX_GLYPHS          256U
#define WC_BOOK_MAX_TOTAL_WORDS     128U
#define WC_BOOK_MAX_TOTAL_GLYPHS    512U
#define WC_BOOK_SLOT_COUNT          4U
#define WC_BOOK_TITLE_MAX           48U

void wc_book_init(void);

const wc_wordbook_t * wc_book_active(void);
const wc_font_t * wc_book_cn16_font(void);

bool wc_book_begin_upload(uint16_t total_len);
bool wc_book_append_chunk(const uint8_t * data, uint16_t len);
bool wc_book_finish_upload(void);
void wc_book_abort_upload(void);
bool wc_book_upload_active(void);
uint16_t wc_book_upload_received(void);

bool wc_book_delete(uint8_t slot);
void wc_book_list(uint8_t * mask, uint8_t * word_counts);
/* Copies the slot title (UTF-8, truncated at a character boundary). */
uint16_t wc_book_copy_title(uint8_t slot, char * out, uint16_t out_size);

#endif /* WC_BOOK_H */
