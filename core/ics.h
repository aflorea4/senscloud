/* ics.h - the events in a calendar file (RFC 5545). What repeats is laid out here for servers that do not do it. */
#pragma once
#include "util.h"
typedef struct { char name[160], place[80]; u32 begin, end; int all_day; } ics_event;      /* UTC, seconds since 1970. all_day: from one midnight of the car to another */
/* t is changed. Every event that is going on between from and to, in no order. offset: minutes the car's clock is ahead, for whole days and times without a zone */
void ics_read(char *t, u32 n, u32 from, u32 to, int offset, void (*got)(void *ctx, const ics_event *e), void *ctx);
