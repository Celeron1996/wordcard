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
#define WC_BOOK_TITLE_MAX           48U
#define WC_BOOK_LIST_PAGE_MAX       4U

typedef struct
{
    uint16_t id;
    uint8_t  word_count;
} wc_book_entry_t;

void wc_book_init(void);

const wc_wordbook_t * wc_book_active(void);
const wc_font_t * wc_book_cn16_font(void);

bool wc_book_begin_upload(uint16_t total_len);
bool wc_book_append_chunk(const uint8_t * data, uint16_t len);
bool wc_book_finish_upload(void);
void wc_book_abort_upload(void);
bool wc_book_upload_active(void);
uint16_t wc_book_upload_received(void);

bool wc_book_delete(uint16_t id);
bool wc_book_list_page(uint16_t offset, uint8_t max_entries,
                       uint16_t * total_count, uint8_t * page_count,
                       wc_book_entry_t * entries);
bool wc_book_has_id(uint16_t id);
/* Copies the book title (UTF-8, truncated at a character boundary). */
uint16_t wc_book_copy_title(uint16_t id, char * out, uint16_t out_size);

#endif /* WC_BOOK_H */
