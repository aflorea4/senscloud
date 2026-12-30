/* pdf.h - the pages of a PDF, on the server or on the USB stick, one document at a time. A thread of its own reads what a page needs and not the whole file, and draws it for art_page. */
#pragma once
#include "cloud.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { PDF_CLOSED, PDF_OPENING, PDF_OPEN, PDF_FAILED };
int pdf_is(const item *i);                             /* 1: it is one */
int pdf_open(const item *i);                           /* another one is closed. Gives its number, for art_page */
void pdf_close(void);                                  /* and all that it needed is given back, a little later. Without one it does nothing */
int pdf_state(int *pages, const char **why);           /* why: for the user, "" if it has not failed */
#ifdef __cplusplus
}
#endif
