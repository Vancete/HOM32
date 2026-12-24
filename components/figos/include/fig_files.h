// Files on a memory card (FIG_HW_CARD: a board with a microSD slot): its folders listed, files read, written and
// removed, each by a request that a task of the OS's runs, its answer handed to a callback on the frame loop. Nothing
// blocks. The card is mounted by the first request and let go of 20 s after the last (it can be pulled out then without
// harm); nobody has to eject it. FAT16 and FAT32, long names in UTF-8.
//
//   static void got(const fig_files_result_t *r, void *ctx)
//   {
//       if (r->error) { … }                       // FIG_ERR_OFFLINE no card (or not a FAT one: fig_card), _NOT_FOUND, _IO …
//       r->data, r->len                           // gone when this returns: copy what you keep
//   }
//   fig_files_read("notes/today.txt", 0, 4096, got, NULL);
//
// Paths are the card's, with "/" between folders, no "..", at most FIG_FILES_PATH_MAX - 1 bytes; "" is its top folder.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "fig_err.h"

#define FIG_FILES_PATH_MAX 128
#define FIG_FILES_READ_MAX (16 * 1024)       // a request's bytes, read or written (a longer file: in parts)
#define FIG_FILES_LIST_MAX 64                // a list's entries

typedef enum { FIG_CARD_UNKNOWN /* nobody has looked yet */, FIG_CARD_NONE, FIG_CARD_READY, FIG_CARD_UNREADABLE /* no FAT file system on it */ } fig_card_state_t;
typedef struct {
    fig_card_state_t state;                  // as the last request found it
    char name[8];                            // the maker's name for it ("SD32G")
    uint64_t bytes;                          // its size
    uint64_t total, free;                    // the file system's (0 until fig_card_look has counted it)
} fig_card_t;

typedef struct { char name[64]; uint32_t size; bool folder; } fig_file_t;

typedef struct {
    int id;
    fig_err_t error;                         // FIG_OK, or why not
    const uint8_t *data;                     // a read's bytes (a 0 after them, so text can be used as a string)
    uint32_t len;
    uint32_t size;                           // the whole file's (a read, a write)
    const fig_file_t *files;                 // a list's entries, folders first, each group by name
    int n;
    bool more;                               // there were more than it has room for
} fig_files_result_t;
typedef void (*fig_files_cb)(const fig_files_result_t *r, void *ctx);

/// The card, as the last request found it.
void fig_card(fig_card_t *out);
/// Bumps when that changes.
uint32_t fig_card_version(void);
/// Look at the card and count its free space (a big one can take seconds). As the requests below: an id, or an error.
int fig_card_look(fig_files_cb cb, void *ctx);

/// Each returns the request's id, or FIG_ERR_UNSUPPORTED (no slot on this board), _BUSY (four are waiting), _ARG,
/// _TOO_BIG or _NO_MEM. The callback always comes.
int fig_files_list(const char *folder, fig_files_cb cb, void *ctx);
int fig_files_read(const char *path, uint32_t at, uint32_t max, fig_files_cb cb, void *ctx);
/// The file made new with these bytes, or them added to its end (it's made when it isn't there; so are its folders).
int fig_files_write(const char *path, const void *data, uint32_t len, fig_files_cb cb, void *ctx);
int fig_files_append(const char *path, const void *data, uint32_t len, fig_files_cb cb, void *ctx);
/// A file, or an empty folder.
int fig_files_remove(const char *path, fig_files_cb cb, void *ctx);
/// The callback won't come (its owner goes away). What the request does may be done already.
void fig_files_cancel(int id);
