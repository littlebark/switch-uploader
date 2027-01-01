#include "thumb.h"
#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#include "stb_image.h"
#pragma GCC diagnostic pop

#define NSLOTS 18
#define REQ_N 64

typedef struct {
    u8 rgb[THUMB_RGB];
    int entry;       /* -1 = free */
    u32 last_use;
} TSlot;

static TSlot g_slots[NSLOTS];
static int g_req[REQ_N];
static int g_req_head = 0, g_req_tail = 0;
static Mutex g_mtx;
static Thread g_thr;
static volatile int g_run = 1;
static u32 g_tick = 0;

/* per-entry state: 0 = not requested, 1 = queued/decoding, 2 = ready, 3 = failed */
static u8 g_state[ALBUM_MAX];
static short g_slot_of[ALBUM_MAX];

static int load_file_all(const AlbumEntry *e, u8 **out, size_t *outlen)
{
    *out = NULL;
    *outlen = 0;
    if (e->size == 0 || e->size > 16u * 1024u * 1024u)
        return -1;
    u8 *buf = (u8 *)malloc((size_t)e->size);
    if (!buf)
        return -1;
    AFile af;
    if (afile_open(&af, e) != 0) {
        free(buf);
        return -1;
    }
    size_t off = 0;
    int fail = 0;
    while (off < (size_t)e->size) {
        size_t got = 0;
        if (afile_read(&af, buf + off, (size_t)e->size - off, &got) != 0 || got == 0) {
            fail = off == 0;
            break;
        }
        off += got;
    }
    afile_close(&af);
    if (fail) {
        free(buf);
        return -1;
    }
    *out = buf;
    *outlen = off;
    return 0;
}

/* Box-filter downscale of an RGB image to dst (dw x dh). */
static void scale_area(u8 *dst, int dw, int dh, const u8 *src, int sw, int sh)
{
    for (int y = 0; y < dh; y++) {
        int sy0 = (int)((long long)y * sh / dh);
        int sy1 = (int)((long long)(y + 1) * sh / dh);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < dw; x++) {
            int sx0 = (int)((long long)x * sw / dw);
            int sx1 = (int)((long long)(x + 1) * sw / dw);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            int r = 0, g = 0, b = 0, n = 0;
            for (int yy = sy0; yy < sy1; yy++) {
                const u8 *p = src + ((size_t)yy * sw + sx0) * 3;
                for (int xx = sx0; xx < sx1; xx++, p += 3) {
                    r += p[0];
                    g += p[1];
                    b += p[2];
                    n++;
                }
            }
            u8 *d = dst + ((size_t)y * dw + x) * 3;
            if (n > 0) {
                d[0] = (u8)((r + n / 2) / n);
                d[1] = (u8)((g + n / 2) / n);
                d[2] = (u8)((b + n / 2) / n);
            } else {
                d[0] = d[1] = d[2] = 0;
            }
        }
    }
}

static void thumb_worker(void *arg)
{
    (void)arg;
    while (g_run) {
        svcSleepThread(20000000LL);
        int idx = -1;
        mutexLock(&g_mtx);
        if (g_req_head != g_req_tail) {
            idx = g_req[g_req_head];
            g_req_head = (g_req_head + 1) % REQ_N;
        }
        mutexUnlock(&g_mtx);
        if (idx < 0 || idx >= g_entry_count)
            continue;

        u8 *data = NULL;
        size_t dlen = 0;
        if (load_file_all(&g_entries[idx], &data, &dlen) != 0 || !data) {
            mutexLock(&g_mtx);
            g_state[idx] = 3;
            mutexUnlock(&g_mtx);
            continue;
        }
        int w = 0, h = 0, comp = 0;
        unsigned char *pix = stbi_load_from_memory(data, (int)dlen, &w, &h, &comp, 3);
        free(data);
        if (!pix || w <= 0 || h <= 0) {
            if (pix)
                stbi_image_free(pix);
            mutexLock(&g_mtx);
            g_state[idx] = 3;
            mutexUnlock(&g_mtx);
            continue;
        }

        mutexLock(&g_mtx);
        int slot = -1;
        for (int i = 0; i < NSLOTS; i++) {
            if (g_slots[i].entry < 0) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            slot = 0;
            for (int i = 1; i < NSLOTS; i++) {
                if (g_slots[i].last_use < g_slots[slot].last_use)
                    slot = i;
            }
            int old = g_slots[slot].entry;
            if (old >= 0 && old < ALBUM_MAX) {
                g_state[old] = 0;
                g_slot_of[old] = -1;
            }
        }
        scale_area(g_slots[slot].rgb, THUMB_W, THUMB_H, pix, w, h);
        g_slots[slot].entry = idx;
        g_slots[slot].last_use = ++g_tick;
        g_slot_of[idx] = (short)slot;
        g_state[idx] = 2;
        mutexUnlock(&g_mtx);
        stbi_image_free(pix);
    }
}

void thumb_init(void)
{
    mutexInit(&g_mtx);
    for (int i = 0; i < NSLOTS; i++)
        g_slots[i].entry = -1;
    for (int i = 0; i < ALBUM_MAX; i++)
        g_slot_of[i] = -1;
    memset(g_state, 0, sizeof g_state);
    g_req_head = g_req_tail = 0;
    g_run = 1;
    threadCreate(&g_thr, thumb_worker, NULL, NULL, 0x20000, 0x2C, -2);
    threadStart(&g_thr);
}

void thumb_shutdown(void)
{
    g_run = 0;
}

const u8 *thumb_get(int idx)
{
    if (idx < 0 || idx >= g_entry_count)
        return NULL;
    const u8 *res = NULL;
    mutexLock(&g_mtx);
    if (g_state[idx] == 2) {
        int slot = g_slot_of[idx];
        if (slot >= 0 && slot < NSLOTS && g_slots[slot].entry == idx) {
            g_slots[slot].last_use = ++g_tick;
            res = g_slots[slot].rgb;
        } else {
            g_state[idx] = 0;
        }
    } else if (g_state[idx] == 0) {
        int next = (g_req_tail + 1) % REQ_N;
        if (next != g_req_head) {
            g_req[g_req_tail] = idx;
            g_req_tail = next;
            g_state[idx] = 1;
        }
    }
    mutexUnlock(&g_mtx);
    return res;
}
