#pragma once
#include "album.h"

#define THUMB_W 288
#define THUMB_H 162
#define THUMB_RGB (THUMB_W * THUMB_H * 3)

void thumb_init(void);
void thumb_shutdown(void);
/* Returns a THUMB_W x THUMB_H RGB buffer for entry `idx`, or NULL while the
   thumbnail is still being decoded (a request is queued automatically). */
const u8 *thumb_get(int idx);
