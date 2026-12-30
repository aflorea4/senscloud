/* photo.h - a photo as a phone or a camera writes it, made small while it is read: 12 million points take 36 MB, and there is no such room.
 * Only common (baseline) JPEGs, which these are. Anything in the file may be wrong. */
#pragma once
#include "util.h"
/* read: bytes from `at` on into p, 0 at the end, -1 it is gone. most: the longest side wanted at most. Turned upright as its EXIF says.
 * Gives RGB, to be freed with os_free; 0: another kind of file, or damaged at its beginning (what is missing at the end is grey) */
u8 *photo_small(int (*read)(void *arg, u32 at, u8 *p, u32 n), void *arg, int most, int *w, int *h);
