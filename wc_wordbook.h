#ifndef WC_WORDBOOK_H
#define WC_WORDBOOK_H

#include <stdint.h>

typedef struct
{
    const char * word;
    const char * phonetic;
    const char * meaning;
} wc_word_t;

typedef struct
{
    const char       * title;
    const wc_word_t  * words;
    uint16_t           count;
} wc_wordbook_t;

extern const wc_wordbook_t wc_demo_book;

#endif /* WC_WORDBOOK_H */
