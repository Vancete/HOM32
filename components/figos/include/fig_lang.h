// The words on screen, in the user's language (Settings › Language): English or Spanish.
//
// Every word a person reads goes through TR. Its English, as written in the code, is its key; core/lang_es.c has the
// Spanish of each. What the user typed (a device's name, a room of their own) is never translated.
//
//     fig_list_footer(L, FIG_ICON_ADD, TR("Add device"), false);
//     snprintf(b, n, TR("%d are on"), on);                      // the compiler still checks what's printed
//     TRC("light", "On")                                        // one English word, two Spanish ones: which is meant
//     static const char *const K[] = { TRN("Plug"), … };  TR(K[i])      // a table: marked there, put in words when drawn
//
// tools/check-lang.py (part of make test and of figos check) fails a word with no Spanish, one drawn without TR, and a
// translation that prints other values than its English.
#pragma once
#include <stdint.h>

enum { FIG_LANG_EN, FIG_LANG_ES, FIG_LANGS };

int fig_lang(void);
/// Kept, and every open screen follows. Frame loop.
void fig_lang_set(int lang);
/// The language's own name for itself ("Español").
const char *fig_lang_name(int lang);
/// Bumps with a change of language: a screen that keeps words builds them again.
uint32_t fig_lang_version(void);

const char *fig_tr(const char *en) __attribute__((format_arg(1)));
/// The same in a language of the caller's choice.
const char *fig_tr_to(int lang, const char *en) __attribute__((format_arg(2)));
const char *fig_tr_in(const char *key, const char *en) __attribute__((format_arg(2)));

#define TR(s) fig_tr(s)
#define TRC(which, s) fig_tr_in(which "\004" s, s)
#define TRN(s) s
