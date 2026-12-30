/* qr.h - a QR code of a text: byte mode, level M (L when M does not fit), version 1 to 20 */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
#define QR_MOST 97
int qr_make(const char *text, u8 out[QR_MOST * QR_MOST]);      /* its size in modules, row after row, 1 for dark, without the quiet zone; 0: too long */
#ifdef __cplusplus
}
#endif
