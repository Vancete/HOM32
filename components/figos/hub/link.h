// HOM32.link (design/os/link.md): the home on a web page. What the devices say and what they measured goes to a panel of the
// user's in a Firebase project; nothing is sent until the user asks for a code here and types it there, and nothing comes back until
// they allow it here: then its owner can switch the devices from there. link.c asks, sends and listens, orders.c carries out what is asked,
// link_ui.c has its page. All of it is on the frame loop.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define LINK_NAME "HOM32.link"
#define LINK_SITE "hom32.link"
#define LINK_ID 6                        // a panel's name
#define LINK_CODE 8                      // what is typed there: six characters and two

enum { LINK_NONE, LINK_ASKING, LINK_WAITING, LINK_ON };       // (asking for a code; showing it until somebody types it)
int link_state(void);
/// The code to type, while LINK_WAITING; "" otherwise.
const char *link_code(void);
/// The panel's name; "" when there is none.
const char *link_panel(void);
/// Why the last thing asked for didn't work, in the user's language (NULL: it did).
const char *link_why(void);
/// When something last arrived (time()); 0: not since the start.
long long link_sent(void);
/// Bumps when any of the above changes.
uint32_t link_version(void);

/// Asks for a code. False: it couldn't start.
bool link_start(void);
/// No more is sent, and the panel is told so. What it has stays there.
void link_end(void);
/// Its page has left: why there is no link is forgotten (it has been read), and who asked. A code goes on until somebody types it or its time is over.
void link_page_gone(void);

// Control: what the panel's owner, and nobody else, asks of the devices from the web is done. Off until it is turned on, on the glass.
enum { LINK_CONTROL_OFF, LINK_CONTROL_WAITING, LINK_CONTROL_ON };     // (waiting: allowed, and not listening now)
int link_control(void);
void link_control_set(bool on);

void link_init(void);
/// Each frame, the screen off too. The time (fig_now()) it wants to run at next; 1e30: whenever.
double link_frame(void);
/// Its second line in Settings.
void link_line(char *out, int n);

extern const struct fig_screen FIG_SCREEN_LINK;          // link_ui.c
void hub_link_frame(void);               // its sweep
