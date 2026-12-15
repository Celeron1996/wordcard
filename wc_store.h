#ifndef WC_STORE_H
#define WC_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "lfs.h"

#define WC_STORE_MAX_WORDS 128

/** Mount the LittleFS filesystem (formatting it on first use). */
bool wc_store_init(void);

bool wc_store_ready(void);

/** Load familiar flags and the last word/mode. Returns false if no valid record. */
bool wc_store_load(bool * familiar,
                   uint16_t max_words,
                   uint16_t * count,
                   uint16_t * index,
                   uint8_t * mode);

/** Persist familiar flags and the current position atomically. */
bool wc_store_save(const bool * familiar,
                   uint16_t count,
                   uint16_t index,
                   uint8_t mode);

bool wc_store_load_settings(bool * enabled, uint16_t * timeout_s);
bool wc_store_save_settings(bool enabled, uint16_t timeout_s);

bool wc_store_read_file(const char * name, void * data, uint32_t max_len,
                        uint32_t * out_len);
bool wc_store_write_file(const char * name, const void * data, uint32_t len);
bool wc_store_rename_file(const char * from, const char * to);
bool wc_store_remove_file(const char * name);

/* Streaming read access for multi-book merging. */
bool wc_store_file_open_read(const char * name, lfs_file_t * file);
int32_t wc_store_file_size(lfs_file_t * file);
int wc_store_file_read(lfs_file_t * file, void * data, uint32_t len);
int wc_store_file_close(lfs_file_t * file);

/* Iterate regular files in the root directory. */
typedef void (*wc_store_dir_cb_t)(const char * name, void * context);
bool wc_store_dir_foreach(wc_store_dir_cb_t cb, void * context);

/* Filesystem capacity in bytes; free_bytes leaves headroom for LittleFS. */
bool wc_store_get_info(uint32_t * total_bytes, uint32_t * used_bytes,
                       uint32_t * free_bytes);
bool wc_store_can_store(uint32_t length);

#endif /* WC_STORE_H */
