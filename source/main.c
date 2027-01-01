#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

#include "canvas.h"
#include "config.h"
#include "album.h"
#include "net.h"
#include "thumb.h"

#define LOG_FILE "sdmc:/switch/NX-Activity-Log/export.json"
#define UA       "switch-uploader/1.0"

#define PER_PAGE 12
#define COLS 4

enum { SCR_HOME = 0, SCR_ALBUM = 1 };
enum { JOB_NONE = 0, JOB_ALBUM = 1, JOB_LOG = 2 };

static int g_screen = SCR_HOME;
static int g_home_sel = 0;
static int g_album_cursor = 0;
static u8 g_selected[ALBUM_MAX];
static int g_sel_count = 0;

static char g_msg[240] = "Ready";
static u32 g_msg_col; /* set in main() */

/* ------------------------------------------------------------------ */
/* upload jobs (worker thread)                                          */
/* ------------------------------------------------------------------ */

static struct {
    volatile int pending;
    volatile int running;
    volatile int done;
    volatile int cur;
    volatile int ok;
    volatile int fail;
    volatile int final_fail;
    int kind;
    int total;
    int idx[ALBUM_MAX];
    char last_name[140];
    char first_err[240];
    char final_msg[240];
} g_job;

static Mutex g_job_mtx;
static Thread g_job_thr;

static void job_worker(void *arg)
{
    (void)arg;
    for (;;) {
        svcSleepThread(30000000LL);
        int kind = 0;
        mutexLock(&g_job_mtx);
        if (g_job.pending && !g_job.running) {
            g_job.pending = 0;
            g_job.running = 1;
            kind = g_job.kind;
        }
        mutexUnlock(&g_job_mtx);
        if (kind == JOB_NONE)
            continue;

        int ok = 0, fail = 0;
        char first[240] = "";
        char final[240] = "";

        if (kind == JOB_ALBUM) {
            int total = g_job.total;
            for (int i = 0; i < total; i++) {
                int ei = g_job.idx[i];
                if (ei < 0 || ei >= g_entry_count) {
                    fail++;
                    continue;
                }
                g_job.cur = i;
                mutexLock(&g_job_mtx);
                snprintf(g_job.last_name, sizeof g_job.last_name, "%s", g_entries[ei].name);
                mutexUnlock(&g_job_mtx);

                HttpResult r;
                memset(&r, 0, sizeof r);
                http_post_entry(g_cfg.pic_url, "image/jpeg", UA, g_entries[ei].name, &g_entries[ei], &r);
                int success = (r.http >= 200 && r.http < 300);
                if (success) {
                    ok++;
                } else {
                    fail++;
                    if (!first[0]) {
                        if (r.http)
                            snprintf(first, sizeof first, "%.80s: HTTP %d", g_entries[ei].name, r.http);
                        else
                            snprintf(first, sizeof first, "%.80s: %.110s", g_entries[ei].name, r.err);
                    }
                }
                g_job.ok = ok;
                g_job.fail = fail;
                mutexLock(&g_job_mtx);
                snprintf(g_job.first_err, sizeof g_job.first_err, "%s", first);
                mutexUnlock(&g_job_mtx);
            }
            if (fail == 0)
                snprintf(final, sizeof final, "Uploaded %d / %d images", ok, total);
            else
                snprintf(final, sizeof final, "%d uploaded, %d failed", ok, fail);
        } else {
            AlbumEntry le;
            memset(&le, 0, sizeof le);
            snprintf(le.name, sizeof le.name, "export.json");
            snprintf(le.path, sizeof le.path, "%s", LOG_FILE);
            struct stat st;
            if (stat(LOG_FILE, &st) == 0 && S_ISREG(st.st_mode))
                le.size = (u64)st.st_size;

            HttpResult r;
            memset(&r, 0, sizeof r);
            int rc;
            if (le.size == 0) {
                snprintf(r.err, sizeof r.err, "export.json not found");
                rc = -1;
            } else {
                rc = http_post_entry(g_cfg.log_url, "application/json", UA, "export.json", &le, &r);
            }
            int success = (rc == 0 && r.http >= 200 && r.http < 300);
            if (success) {
                ok = 1;
                snprintf(final, sizeof final, "export.json uploaded - HTTP %d", r.http);
            } else {
                fail = 1;
                if (r.http)
                    snprintf(final, sizeof final, "export.json failed - HTTP %d", r.http);
                else
                    snprintf(final, sizeof final, "export.json failed - %.150s", r.err);
            }
        }

        mutexLock(&g_job_mtx);
        g_job.ok = ok;
        g_job.fail = fail;
        g_job.final_fail = fail > 0;
        snprintf(g_job.final_msg, sizeof g_job.final_msg, "%s", final);
        g_job.running = 0;
        g_job.done = 1;
        mutexUnlock(&g_job_mtx);
    }
}

static void set_msg(const char *s, u32 color)
{
    snprintf(g_msg, sizeof g_msg, "%s", s);
    g_msg_col = color;
}

static void start_album_job(void)
{
    static int list[ALBUM_MAX];
    int n = 0;
    if (g_sel_count > 0) {
        for (int i = 0; i < g_entry_count && n < ALBUM_MAX; i++) {
            if (g_selected[i])
                list[n++] = i;
        }
    } else if (g_entry_count > 0) {
        list[n++] = g_album_cursor;
    }
    if (n == 0) {
        set_msg("Nothing to upload", C_YELLOW);
        return;
    }
    mutexLock(&g_job_mtx);
    g_job.kind = JOB_ALBUM;
    g_job.total = n;
    memcpy(g_job.idx, list, sizeof(int) * (size_t)n);
    g_job.cur = 0;
    g_job.ok = 0;
    g_job.fail = 0;
    g_job.last_name[0] = '\0';
    g_job.first_err[0] = '\0';
    g_job.final_msg[0] = '\0';
    g_job.final_fail = 0;
    g_job.done = 0;
    g_job.pending = 1;
    mutexUnlock(&g_job_mtx);
}

static void start_log_job(void)
{
    struct stat st;
    if (stat(LOG_FILE, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        set_msg("export.json not found - export it from NX-Activity-Log first", C_RED);
        return;
    }
    mutexLock(&g_job_mtx);
    g_job.kind = JOB_LOG;
    g_job.total = 1;
    g_job.idx[0] = 0;
    g_job.cur = 0;
    g_job.ok = 0;
    g_job.fail = 0;
    g_job.last_name[0] = '\0';
    g_job.first_err[0] = '\0';
    g_job.final_msg[0] = '\0';
    g_job.final_fail = 0;
    g_job.done = 0;
    g_job.pending = 1;
    mutexUnlock(&g_job_mtx);
}

/* ------------------------------------------------------------------ */
/* text helpers                                                         */
/* ------------------------------------------------------------------ */

static void draw_fit(Canvas *c, float x, float y, float px, u32 color, int align, float maxw, const char *text)
{
    char buf[360];
    snprintf(buf, sizeof buf, "%s", text);
    size_t n = strlen(buf);
    if (n > 0 && cv_text_w(c, px, buf) > maxw) {
        while (n > 1 && cv_text_w(c, px, buf) > maxw)
            buf[--n] = '\0';
    }
    cv_text(c, x, y, px, color, align, buf);
}

static void fmt_size(u64 sz, char *out, size_t n)
{
    if (sz >= 1024ull * 1024ull)
        snprintf(out, n, "%.2f MB", (double)sz / 1048576.0);
    else if (sz >= 1024)
        snprintf(out, n, "%.1f KB", (double)sz / 1024.0);
    else
        snprintf(out, n, "%llu B", (unsigned long long)sz);
}

static void fmt_name_date(const char *name, char *out, size_t n)
{
    int digits = 1;
    for (int i = 0; i < 14; i++) {
        if (name[i] < '0' || name[i] > '9') {
            digits = 0;
            break;
        }
    }
    if (digits && strlen(name) >= 14)
        snprintf(out, n, "%.4s-%.2s-%.2s %.2s:%.2s:%.2s", name, name + 4, name + 6, name + 8, name + 10, name + 12);
    else
        snprintf(out, n, "%.40s", name);
}

/* ------------------------------------------------------------------ */
/* home screen                                                          */
/* ------------------------------------------------------------------ */

static void pill(Canvas *c, float xright, float ycenter, const char *text, int active)
{
    float tw = cv_text_w(c, 17, text);
    float pw = tw + 32, ph = 38;
    float px = xright - pw, py = ycenter - ph / 2;
    cv_round_rect(c, px, py, pw, ph, 19, active ? C_ACCENT : C_PANEL3);
    cv_text(c, px + 16, py + 10, 17, active ? C_WHITE : C_TEXT, 0, text);
}

static void draw_card(Canvas *c, int active, float x, float y, float w, float h, const char *badge,
                      u32 badge_col, const char *title, const char *l1, const char *l2, const char *pill_text)
{
    if (active) {
        cv_round_rect(c, x, y, w, h, 18, C_PANEL2);
        cv_round_ring(c, x, y, w, h, 18, 3, C_ACCENT);
    } else {
        cv_round_rect(c, x, y, w, h, 18, C_PANEL);
        cv_round_ring(c, x, y, w, h, 18, 1.5f, C_LINE);
    }
    cv_round_rect(c, x + 26, y + (h - 64) / 2, 64, 64, 14, badge_col);
    cv_text(c, x + 26 + 32, y + (h - 64) / 2 + 22, 18, C_WHITE, 1, badge);
    cv_text(c, x + 112, y + 18, 27, C_TEXT, 0, title);
    draw_fit(c, x + 112, y + 56, 17, C_DIM, 0, w - 112 - 170, l1);
    if (l2 && l2[0])
        draw_fit(c, x + 112, y + 82, 16, C_DIM, 0, w - 112 - 170, l2);
    if (pill_text && pill_text[0])
        pill(c, x + w - 24, y + h / 2, pill_text, active);
}

static void draw_home(Canvas *c)
{
    cv_text(c, 40, 24, 34, C_TEXT, 0, "Switch Uploader");
    cv_text(c, 40, 68, 17, C_DIM, 0, "Send the Activity Log or album screenshots from your Switch to your PC");
    cv_text(c, 1240, 36, 17, C_DIM, 2, g_cfg.base);

    {
        struct stat st;
        char meta[200];
        if (stat(LOG_FILE, &st) == 0 && S_ISREG(st.st_mode)) {
            char sz[32];
            fmt_size((u64)st.st_size, sz, sizeof sz);
            snprintf(meta, sizeof meta, "export.json  -  %s", sz);
        } else {
            snprintf(meta, sizeof meta, "export.json not found in sdmc:/switch/NX-Activity-Log/");
        }
        draw_card(c, g_home_sel == 0, 40, 104, 1200, 128, "LOG", C_ACCENT, "Activity Log",
                  "NX-Activity-Log export, POSTed as JSON to the log endpoint", meta, "Upload");
    }

    {
        char l1[240], l2[240];
        snprintf(l1, sizeof l1, "Virtual system album  -  %d image%s (jpg only, mp4 skipped)", g_entry_count,
                 g_entry_count == 1 ? "" : "s");
        if (g_nand_ok)
            snprintf(l2, sizeof l2, "Console (NAND) album readable: %d image%s  -  %.110s", g_nand_count,
                     g_nand_count == 1 ? "" : "s", g_album_root);
        else
            snprintf(l2, sizeof l2,
                     "Console album not accessible - copy to microSD via System Settings  -  %.110s", g_album_root);
        draw_card(c, g_home_sel == 1, 40, 248, 1200, 128, "IMG", C_GREEN, "Screenshots", l1, l2, "Open");
    }

    cv_round_rect(c, 40, 396, 1200, 176, 18, C_PANEL);
    cv_round_ring(c, 40, 396, 1200, 176, 18, 1.5f, C_LINE);
    cv_text(c, 66, 414, 15, C_DIM, 0, "ENDPOINTS");
    {
        char l[420];
        snprintf(l, sizeof l, "LOG  POST  %s", g_cfg.log_url);
        draw_fit(c, 66, 442, 17, C_TEXT, 0, 1150, l);
        snprintf(l, sizeof l, "PIC  POST  %s", g_cfg.pic_url);
        draw_fit(c, 66, 472, 17, C_TEXT, 0, 1150, l);
    }
    cv_text(c, 66, 508, 16, C_DIM, 0, "CFG  " CONFIG_FILE);
    cv_text(c, 66, 534, 15, C_DIM, 0, "Edit config.txt on a PC (FTP / MTP), then relaunch the app to apply.");

    draw_fit(c, 40, 594, 18, g_msg_col, 0, 1200, g_msg);
    cv_text(c, 40, 670, 17, C_DIM, 0, "D-pad: select      A: open / upload      +: exit");
}

/* ------------------------------------------------------------------ */
/* album screen                                                         */
/* ------------------------------------------------------------------ */

static void draw_album(Canvas *c)
{
    int total = g_entry_count;
    int pages = total > 0 ? (total + PER_PAGE - 1) / PER_PAGE : 1;
    int page = g_album_cursor / PER_PAGE;
    if (page >= pages)
        page = pages - 1;
    if (page < 0)
        page = 0;

    cv_text(c, 40, 20, 30, C_TEXT, 0, "Screenshots");
    {
        char pg[48], sel[64];
        snprintf(pg, sizeof pg, "Page %d / %d", page + 1, pages);
        snprintf(sel, sizeof sel, "Selected %d / %d", g_sel_count, total);
        cv_text(c, 1240, 28, 19, C_DIM, 2, pg);
        cv_text(c, 1240 - cv_text_w(c, 19, pg) - 26, 28, 19, C_ACCENT, 2, sel);
    }

    if (total == 0) {
        cv_text(c, 640, 326, 24, C_DIM, 1, "No JPG screenshots found in the virtual system album.");
        draw_fit(c, 640, 368, 18, C_DIM, 1, 1100, g_album_root);
    }

    for (int s = 0; s < PER_PAGE; s++) {
        int i = page * PER_PAGE + s;
        if (i >= total)
            break;
        float x = 16 + (s % COLS) * 316;
        float y = 84 + (s / COLS) * 196;
        int is_sel = g_selected[i];
        int is_cur = (i == g_album_cursor);

        cv_round_rect(c, x, y, 300, 190, 12, is_sel ? col(22, 46, 36, 255) : C_PANEL);

        float tx = x + 6, ty = y + 4;
        const u8 *th = thumb_get(i);
        if (th) {
            cv_blit_rgb(c, tx, ty, THUMB_W, THUMB_H, th, THUMB_W, THUMB_H);
        } else {
            cv_round_rect(c, tx, ty, 288, 162, 6, C_PANEL3);
            cv_text(c, tx + 144, ty + 72, 17, C_DIM, 1, "loading...");
        }

        {
            char d[48];
            fmt_name_date(g_entries[i].name, d, sizeof d);
            cv_text(c, tx, y + 170, 16, is_sel ? C_TEXT : C_DIM, 0, d);
            if (g_entries[i].src == 1)
                cv_text(c, tx + 288, y + 170, 15, C_YELLOW, 2, "NAND");
        }

        if (is_sel)
            cv_round_ring(c, x, y, 300, 190, 12, 3, C_GREEN);
        if (is_cur)
            cv_round_ring(c, x, y, 300, 190, 12, 3, C_ACCENT);
        if (is_sel) {
            float bx = x + 300 - 12 - 24, by = y + 12;
            cv_round_rect(c, bx, by, 24, 24, 12, C_GREEN);
            cv_check(c, bx + 6, by + 6, 12, C_WHITE);
        }
    }

    cv_text(c, 40, 684, 16, C_DIM, 0, "A: select   Y: all/none   X: upload   L/R: page   B: back");
    draw_fit(c, 1240, 684, 16, g_msg_col, 2, 600, g_msg);
}

/* ------------------------------------------------------------------ */
/* modal                                                                */
/* ------------------------------------------------------------------ */

static void draw_modal(Canvas *c, u64 frame)
{
    int busy = g_job.pending || g_job.running;
    int done = g_job.done;
    if (!busy && !done)
        return;

    cv_fill_rect(c, 0, 0, UI_W, UI_H, col(0, 0, 0, 150));
    float w = 660, h = 260;
    float x = (UI_W - w) / 2, y = (UI_H - h) / 2;
    cv_round_rect(c, x, y, w, h, 22, C_PANEL2);
    cv_round_ring(c, x, y, w, h, 22, 2, C_LINE);

    if (busy) {
        static const char spin[] = "|/-\\";
        char spinbuf[2];
        spinbuf[0] = spin[(frame / 8) & 3];
        spinbuf[1] = '\0';

        if (g_job.kind == JOB_ALBUM) {
            int total = g_job.total, cur = g_job.cur;
            cv_text(c, x + 34, y + 26, 28, C_TEXT, 0, "Uploading screenshots");
            cv_text(c, x + w - 60, y + 26, 28, C_ACCENT, 0, spinbuf);
            char l[240];
            snprintf(l, sizeof l, "%d / %d   %s", cur + 1, total, g_job.last_name);
            draw_fit(c, x + 34, y + 76, 18, C_DIM, 0, w - 68, l);
            float bx = x + 34, by = y + 116, bw = w - 68, bh = 14;
            cv_round_rect(c, bx, by, bw, bh, 7, C_PANEL3);
            float p = total > 0 ? (float)cur / (float)total : 0.0f;
            if (p > 0.01f)
                cv_round_rect(c, bx, by, bw * p, bh, 7, C_ACCENT);
            char st[80];
            snprintf(st, sizeof st, "OK %d    Failed %d", g_job.ok, g_job.fail);
            cv_text(c, x + 34, y + 152, 18, C_TEXT, 0, st);
        } else {
            cv_text(c, x + 34, y + 26, 28, C_TEXT, 0, "Uploading Activity Log");
            cv_text(c, x + w - 60, y + 26, 28, C_ACCENT, 0, spinbuf);
            cv_text(c, x + 34, y + 76, 18, C_DIM, 0, "export.json  ->  log endpoint");
            draw_fit(c, x + 34, y + 152, 17, C_TEXT, 0, w - 68, g_cfg.log_url);
        }
    } else {
        int fail = g_job.final_fail;
        cv_text(c, x + 34, y + 26, 28, C_TEXT, 0, fail ? "Finished with errors" : "Upload complete");
        draw_fit(c, x + 34, y + 82, 22, fail ? C_RED : C_GREEN, 0, w - 68, g_job.final_msg);
        if (g_job.kind == JOB_ALBUM && fail && g_job.first_err[0])
            draw_fit(c, x + 34, y + 122, 17, C_DIM, 0, w - 68, g_job.first_err);
        cv_text(c, x + 34, y + h - 46, 17, C_DIM, 0, "Press A or B to close");
    }
}

/* ------------------------------------------------------------------ */
/* main                                                                 */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    romfsInit();
    socketInitializeDefault();

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    canvas_init();
    config_load();
    album_scan();
    thumb_init();

    mutexInit(&g_job_mtx);
    threadCreate(&g_job_thr, job_worker, NULL, NULL, 0x20000, 0x2C, -2);
    threadStart(&g_job_thr);

    g_msg_col = C_DIM;
    if (g_nand_ok) {
        snprintf(g_msg, sizeof g_msg, "Console (NAND) album readable: %d images", g_nand_count);
    } else {
        set_msg("Console album not accessible - copy screenshots to microSD in System Settings", C_YELLOW);
    }

    u32 fbw = 1280, fbh = 720;
    if (appletGetOperationMode() == AppletOperationMode_Console) {
        fbw = 1920;
        fbh = 1080;
    }
    NWindow *win = nwindowGetDefault();
    Framebuffer fb;
    framebufferCreate(&fb, win, fbw, fbh, PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(&fb);

    u64 frame = 0;
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);
        frame++;

        int busy = g_job.pending || g_job.running;
        if (busy) {
            /* ignore input while an upload is running */
        } else if (g_job.done) {
            if (kDown & (HidNpadButton_A | HidNpadButton_B)) {
                mutexLock(&g_job_mtx);
                snprintf(g_msg, sizeof g_msg, "%s", g_job.final_msg);
                g_msg_col = g_job.final_fail ? C_RED : C_GREEN;
                g_job.done = 0;
                mutexUnlock(&g_job_mtx);
            }
        } else if (kDown & HidNpadButton_Plus) {
            break;
        } else if (g_screen == SCR_HOME) {
            if (kDown & (HidNpadButton_Up | HidNpadButton_Down))
                g_home_sel ^= 1;
            if (kDown & HidNpadButton_A) {
                if (g_home_sel == 0) {
                    start_log_job();
                } else if (g_entry_count == 0) {
                    set_msg("No screenshots found in the virtual system album", C_YELLOW);
                } else {
                    g_screen = SCR_ALBUM;
                }
            }
        } else {
            int total = g_entry_count;
            if (kDown & HidNpadButton_B) {
                g_screen = SCR_HOME;
            } else if (kDown & HidNpadButton_Left) {
                if (g_album_cursor > 0)
                    g_album_cursor--;
            } else if (kDown & HidNpadButton_Right) {
                if (g_album_cursor < total - 1)
                    g_album_cursor++;
            } else if (kDown & HidNpadButton_Up) {
                if (g_album_cursor - COLS >= 0)
                    g_album_cursor -= COLS;
            } else if (kDown & HidNpadButton_Down) {
                if (g_album_cursor + COLS < total)
                    g_album_cursor += COLS;
            } else if (kDown & HidNpadButton_L) {
                g_album_cursor -= PER_PAGE;
                if (g_album_cursor < 0)
                    g_album_cursor = 0;
            } else if (kDown & HidNpadButton_R) {
                g_album_cursor += PER_PAGE;
                if (g_album_cursor >= total)
                    g_album_cursor = total > 0 ? total - 1 : 0;
            } else if (kDown & HidNpadButton_A) {
                if (total > 0) {
                    if (g_selected[g_album_cursor]) {
                        g_selected[g_album_cursor] = 0;
                        g_sel_count--;
                    } else {
                        g_selected[g_album_cursor] = 1;
                        g_sel_count++;
                    }
                }
            } else if (kDown & HidNpadButton_Y) {
                if (total > 0) {
                    if (g_sel_count == total) {
                        memset(g_selected, 0, sizeof g_selected);
                        g_sel_count = 0;
                    } else {
                        memset(g_selected, 1, (size_t)total);
                        g_sel_count = total;
                    }
                }
            } else if (kDown & HidNpadButton_X) {
                start_album_job();
            }
        }

        u32 stride = 0;
        u32 *fbuf = (u32 *)framebufferBegin(&fb, &stride);
        if (fbuf) {
            Canvas c;
            canvas_begin(&c, fbuf, stride / sizeof(u32), (int)fbw, (int)fbh);
            cv_clear(&c, C_BG);
            if (g_screen == SCR_HOME)
                draw_home(&c);
            else
                draw_album(&c);
            draw_modal(&c, frame);
            framebufferEnd(&fb);
        }
        svcSleepThread(16000000LL);
    }

    framebufferClose(&fb);
    return 0;
}
