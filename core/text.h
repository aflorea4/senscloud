/* text.h - every text a user can read, in every language of the app.
 * Each owner has a file of its own: strings_ui.def (browse.c), strings_cloud.def (cloud.c, http.c), strings_player.def (src/).
 * A line is  S(ID, "English", "Romana", "Deutsch", "Francais", "Espanol", "Italiano", "Nederlands", "Svenska")  in UTF-8, none left empty. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { LANG_EN, LANG_RO, LANG_DE, LANG_FR, LANG_ES, LANG_IT, LANG_NL, LANG_SV, LANG_COUNT };
#define S(id, ...) id,
enum {
#include "strings_ui.def"
#include "strings_cloud.def"
#include "strings_player.def"
  S_COUNT };
#undef S
extern const char *const LANG_NAMES[LANG_COUNT];       /* each in its own language */
const char *T(int id);                                 /* in g_set.lang. The pointer stays valid, and is the same for the same id and language */
#ifdef __cplusplus
}
#endif
