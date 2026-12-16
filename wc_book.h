#ifndef WC_BOOK_H
#define WC_BOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "wc_font_data.h"
#include "wc_wordbook.h"

#define WC_BOOK_MAX_TOTAL_WORDS     8192U
#define WC_BOOK_MAX_TOTAL_GLYPHS    2048U
#define WC_BOOK_TITLE_MAX           48U
#define WC_BOOK_UID_MAX             63U
#define WC_BOOK_IMAGE_URL_MAX       255U
#define WC_BOOK_LIST_PAGE_MAX       3U
#define WC_BOOK_WORD_MAX_LEN        63U
#define WC_BOOK_PHONETIC_MAX_LEN    63U
#define WC_BOOK_MEANING_MAX_LEN     255U

#define WC_BOOK_META_UID            1U
#define WC_BOOK_META_IMAGE_URL      2U

typedef struct
{
    uint16_t id;
    uint16_t word_count;
} wc_book_entry_t;

void wc_book_init(void);

const wc_wordbook_t * wc_book_active(void);
bool wc_book_get_word(uint16_t index, wc_word_t * out);

bool wc_book_begin_upload(uint32_t total_len);
bool wc_book_append_chunk(const uint8_t * data, uint16_t len);
void wc_book_process_upload(void);
void wc_book_request_abort(void);
bool wc_book_finish_upload(void);
void wc_book_abort_upload(void);
bool wc_book_upload_active(void);
uint32_t wc_book_upload_received(void);

bool wc_book_delete(uint16_t id);
bool wc_book_list_page(uint16_t offset, uint8_t max_entries,
                       uint16_t * total_count, uint8_t * page_count,
                       wc_book_entry_t * entries);
bool wc_book_has_id(uint16_t id);
/* Copies the book title (UTF-8, truncated at a character boundary). */
uint16_t wc_book_copy_title(uint16_t id, char * out, uint16_t out_size);
/*
 * Reads one metadata string (WC_BOOK_META_UID or WC_BOOK_META_IMAGE_URL)
 * starting at byte offset. Returns the full field length in bytes (0 when the
 * field is empty or the book uses a legacy format) and writes a NUL-terminated
 * slice into out (up to out_size - 1 bytes).
 */
uint16_t wc_book_copy_meta(uint16_t id, uint8_t field, uint16_t offset,
                           char * out, uint16_t out_size);

#endif /* WC_BOOK_H */
