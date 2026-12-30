/* text.c - see text.h. The texts are data: the compiler lays them out, nothing is read at run time. */
#include "text.h"
#include "cloud.h"

const char *const LANG_NAMES[LANG_COUNT] = { "English", "Română", "Deutsch", "Français", "Español", "Italiano", "Nederlands", "Svenska" };
static const char *const TEXTS[S_COUNT][LANG_COUNT] = {
#define S(id, ...) { __VA_ARGS__ },
#include "strings_ui.def"
#include "strings_cloud.def"
#include "strings_player.def"
#undef S
};
const char *T(int id)
{
  int l = g_set.lang;                                  /* from a file that anything may have written */
  return id < 0 || id >= S_COUNT ? "" : TEXTS[id][l >= 0 && l < LANG_COUNT ? l : LANG_EN];
}
