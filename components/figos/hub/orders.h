// What the web asks of the devices (design/os/link.md, "Control"): a light on, a blind half open. The Realtime Database says each
// order as it is written, in an event of a connection kept open (link.c); here it is read, checked and carried out. The database's
// rules have let through only who had the hub's key, and it is checked again: this is the door to what switches the home.
#pragma once
#include <stdbool.h>

#define ORDER_KEY 32                     // the key's characters: 0-9, a-f
#define ORDER_LATE_S 30                  // an order this old isn't carried out: what asked for it has said it failed
#define ORDERS_VOID (-1)
#define ORDERS_MAX 16                    // the places there are for them (database.rules.json)

/// An event of the connection. now: time(), 0 when no one has set the clock (then none is carried out, for its time can't be told).
/// How many orders in it were new and right, also those whose device couldn't. ORDERS_VOID: the key is worth nothing any more, and
/// nothing in it was done: someone it was shared with isn't now, and the page has said so with the key itself, in /void.
int orders_heard(const char *event, const char *data, const char *key, long long now);
/// Those carried out are remembered, for they come again with each connection. No longer.
void orders_forget(void);
