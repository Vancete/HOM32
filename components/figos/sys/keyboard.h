// The on-screen keyboard (keyboard.c): one line of text typed on a screen of its own, for a Wi-Fi password or a name.
#pragma once
#include <stdbool.h>

#define FIG_KEYBOARD_MAX 64              // bytes, without the end

typedef struct {
    const char *title;                   // small, over the field: the network, the device (copied)
    const char *hint;                    // in the empty field: "Password", "Name" (a literal)
    const char *action;                  // its bottom button: "Connect", "Save" (a literal, 11 characters at most)
    const char *text;                    // what the field holds at first (NULL: nothing)
    int min, max;                        // how long it may be; under min the button is quiet and `submit` isn't asked
    const char *too_short;               // what the field says then: "Use at least 8" (a literal)
    bool code;                           // capitals and figures on one page, no spaces: a code from another screen, in two parts
    int part;                            // … the first one's length
    bool secret;                         // shown as dots, never drawn as text (so in no text cache either), and wiped when it goes
    /// The button: NULL when it took the text (the keyboard goes back by itself), else why not, for the field (a literal).
    const char *(*submit)(const char *text, void *ctx);
    void *ctx;
} fig_keyboard_t;

/// Pushes it over the screen that asks. Frame loop.
void fig_keyboard_open(const fig_keyboard_t *k);
/// It shows now (the screen that opened it is under it).
bool fig_keyboard_on(void);
/// Each frame, and as the screen locks: what was typed is wiped once the keyboard has left.
void fig__keyboard_frame(bool locking);
