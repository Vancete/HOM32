// Server-Sent Events, read a byte at a time: lines "event: NAME" and "data: TEXT", and an empty one that ends the event
// (https://html.spec.whatwg.org/multipage/server-sent-events.html). What comes is anyone's: an event over SSE_MAX bytes is left
// out whole, and so is whatever isn't one of those lines.
#pragma once
#include <stdbool.h>

#define SSE_MAX 4096                     // an event's text, and the line being read
typedef struct {
    char event[16];                      // its name; "": it has none
    char *text;                          // its data (NUL-terminated), good until the next byte
    int n, line, cap;                    // the text's bytes, those of the line after it, and the room for both
    bool some, done, skip;               // it has data; it was handed over; too long
} sse_t;

/// One more byte. True: an event is whole, in .event and .text.
bool sse_byte(sse_t *s, char c);
void sse_free(sse_t *s);
