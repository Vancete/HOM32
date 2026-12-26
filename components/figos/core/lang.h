// The languages' tables, and what the OS calls (fig_lang.h is what screens use).
#pragma once

typedef struct { const char *en, *es; } fig_word_t;
extern const fig_word_t FIG_ES[];            // lang_es.c, sorted by .en (tools/check-lang.py --fix sorts it)
extern const int FIG_ES_N;

/// Once the settings can be read.
void fig__lang_init(void);
/// "es" → FIG_LANG_ES; -1: none of ours.
int fig__lang_of(const char *code);
/// things.c: the names and rooms that are the hub's own words follow the language.
void fig__things_lang(void);
/// sys/lang_ui.c, each frame: the console's `lang`, and the page's memory once it has left.
void fig__lang_frame(void);
