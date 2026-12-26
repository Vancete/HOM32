// Drivers: text files that say how a Zigbee device strays from the standard (docs/drivers.md has the language). They come from
// the memory card or a computer on USB, are checked whole before anything of them is used, and are kept on flash. A file is
// data: nothing in it runs. zigbee.c applies the one that fits a device's model and maker; the page is drivers_ui.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "fig_err.h"

#define DRV_TEXT_MAX 3072                // a file's bytes
#define DRV_RULES 24                     // its lines that say something of a value
#define DRV_MAKERS 8
#define DRV_MAX 12                       // drivers installed
#define DRV_NAME 21                      // a name and its 0: a to z, 0 to 9, - and _
#define DRV_JOINS 6                      // on-join lines
#define DRV_ATTRS 6                      // attr lines

enum { DRV_STD, DRV_DP, DRV_ATTR, DRV_JOIN };
typedef struct {
    uint8_t from;                        // DRV_*: a value of the standard's, a Tuya data point, an attribute somewhere else, a word when it joins
    uint8_t dp;
    uint8_t type;                        // DRV_DP: Tuya's type when written (1 bool, 2 value, 4 enum); else the ZCL type
    bool invert, off, write;
    uint16_t cluster, attr, maker;       // maker 0: the standard's
    uint16_t what;                       // FIG_THING_*
    float scale;
    int32_t n;                           // DRV_JOIN: what is written
} drv_rule_t;
typedef struct {
    char name[DRV_NAME];
    char model[34], maker[DRV_MAKERS][26];
    uint8_t makers;                      // 0: any
    int8_t kind;                         // a fig_thing_kind_t, -1: as the device says
    int8_t guess;                        // what its values make of a device that says nothing of itself
    bool since2000;                      // it counts the time it asks for from 2000, not 1970
    uint16_t given, off, write;          // FIG_THING_*: what dp and attr lines bring; not shown; can be set through them
    uint8_t n;
    drv_rule_t r[];
} drv_t;
typedef struct { int line; const char *why; } drv_error_t;       // line 0: the file as a whole; why: in English, for TR

/// A file's text read: the driver (heap_caps_free it), or NULL and why.
drv_t *drv_read(const char *text, int len, drv_error_t *e);
/// A file's name made a driver's ("Tuya valve.hom" → "tuya-valve"). False: nothing is left of it.
bool drv_name(const char *file, char out[DRV_NAME]);

/// Those installed, by name.
int drv_count(void);
const drv_t *drv_at(int i);
/// The one for a device: that names its maker before that of any maker. NULL: none.
const drv_t *drv_for(const char *maker, const char *model);
uint32_t drv_version(void);

/// Checked, kept, and used from now on (in place of one with its name). FIG_ERR_ARG: *e says why. The devices are told: zb_drivers_changed.
fig_err_t drv_install(const char *name, const char *text, int len, drv_error_t *e);
fig_err_t drv_remove(const char *name);
/// Before the devices are read from flash; and each frame, for the console's `driver`.
void drv_init(void);
void drv_frame(void);
/// The console asked to see what the devices say (`driver watch`).
bool drv_watching(void);
