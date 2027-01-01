#pragma once
#include <switch.h>

static inline u32 col(u8 r, u8 g, u8 b, u8 a)
{
    return (u32)r | ((u32)g << 8) | ((u32)b << 16) | ((u32)a << 24);
}

#define C_BG      col(13, 15, 20, 255)
#define C_PANEL   col(26, 30, 40, 255)
#define C_PANEL2  col(34, 40, 54, 255)
#define C_PANEL3  col(46, 54, 72, 255)
#define C_LINE    col(52, 60, 80, 255)
#define C_TEXT    col(232, 236, 244, 255)
#define C_DIM     col(140, 150, 170, 255)
#define C_ACCENT  col(59, 130, 246, 255)
#define C_ACCENT2 col(37, 99, 235, 255)
#define C_GREEN   col(34, 197, 94, 255)
#define C_RED     col(239, 68, 68, 255)
#define C_YELLOW  col(245, 158, 11, 255)
#define C_WHITE   col(255, 255, 255, 255)

/* Logical (design) resolution. All coordinates passed to cv_* are in this
   space; the canvas scales them to the real framebuffer size. */
#define UI_W 1280.0f
#define UI_H 720.0f

typedef struct {
    u32 *fb;
    u32 stride;  /* in pixels */
    int w, h;    /* framebuffer size in pixels */
    float s;     /* logical -> pixel scale */
} Canvas;

int  canvas_init(void);
void canvas_shutdown(void);
void canvas_begin(Canvas *c, u32 *fb, u32 stride, int w, int h);

void cv_clear(Canvas *c, u32 color);
void cv_fill_rect(Canvas *c, float x, float y, float w, float h, u32 color);
void cv_round_rect(Canvas *c, float x, float y, float w, float h, float r, u32 color);
void cv_round_ring(Canvas *c, float x, float y, float w, float h, float r, float thick, u32 color);
void cv_text(Canvas *c, float x, float ytop, float px, u32 color, int align, const char *text);
float cv_text_w(const Canvas *c, float px, const char *text);
void cv_blit_rgb(Canvas *c, float x, float y, float w, float h, const u8 *rgb, int sw, int sh);
void cv_check(Canvas *c, float x, float y, float size, u32 color);
