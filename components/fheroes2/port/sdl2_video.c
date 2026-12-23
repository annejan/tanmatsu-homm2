// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// SDL2 video for fheroes2, on the badge's panel. After tanmatsu-fallout's
// port/sdl2_video.c (03ccd73).
//
// fheroes2's render engine (src/engine/screen.cpp, the RenderEngine in the
// anonymous namespace) looks for an accelerated render driver that takes
// SDL_PIXELFORMAT_INDEX8 textures. This file offers one, so the engine makes
// an 8-bit surface, links the game's picture to its pixels and the game
// draws straight into them. The engine then calls SDL_UpdateTexture() with
// the rectangle that changed, SDL_RenderClear(), SDL_RenderCopy() and
// SDL_RenderPresent().
//
// Here SDL_UpdateTexture() only notes the rectangle, and SDL_RenderPresent()
// converts what is stale in a free RGB565 picture through the palette and
// offers the picture to tpk_display, whose task rotates it onto the panel.
// Each of the pictures keeps its own stale rectangle: a picture that was on
// the panel two presents ago misses the changes of both.
//
// Two things in screen.cpp that this file must absorb:
//  - SDL_UpdateTexture(texture, &area, surface->pixels, pitch) passes the
//    start of the surface, not of the area: the rectangle is only "what
//    changed".
//  - after a palette change for colour cycling, with a linked surface, no
//    render follows: sdl2_video_idle() (from the event pump) presents then.

#include <SDL.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdl2_tanmatsu.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"

static char const TAG[] = "sdl-video";

#define PANEL_W 800
#define PANEL_H 480

struct SDL_Window {
    int    w, h;
    Uint32 flags;
    char   title[64];
};
struct SDL_Renderer {
    int dummy;
};
struct SDL_Texture {
    int w, h;
};
struct SDL_Cursor {
    int dummy;
};

// The 8-bit surface of the engine's texture: the game's picture.
static SDL_Surface* frame;
static void         present(void);
static unsigned     shown_palette_version;

#define PICTURES 2
static Uint16*  pictures[PICTURES];  // RGB565
static SDL_Rect stale[PICTURES];     // what each picture has not seen yet; w == 0: nothing
static int      picture_w, picture_h;
static bool     display_ready;
static unsigned frame_number;

static Uint16 lut[256];  // palette index to RGB565

static bool    show_fps;
static int     fps_now, fps_count;
static int64_t fps_second_start;
#ifndef FH2_RELEASE
static int64_t stat_convert_us, stat_present_us, stat_start;
static int64_t stat_pixels;
static int     stat_frames;
#endif

// Surfaces

static SDL_PixelFormat* new_format(Uint32 format, int depth)
{
    SDL_PixelFormat* f = (SDL_PixelFormat*)calloc(1, sizeof(SDL_PixelFormat));
    if (f == NULL) {
        return NULL;
    }
    f->format        = format;
    f->BitsPerPixel  = (Uint8)(format ? SDL_BITSPERPIXEL(format) : depth);
    f->BytesPerPixel = (Uint8)(format ? SDL_BYTESPERPIXEL(format) : (depth + 7) / 8);
    f->refcount      = 1;
    if (f->BytesPerPixel == 1) {
        SDL_Palette* p = (SDL_Palette*)calloc(1, sizeof(SDL_Palette));
        SDL_Color*   c = (SDL_Color*)calloc(256, sizeof(SDL_Color));
        if (p == NULL || c == NULL) {
            free(p);
            free(c);
            free(f);
            return NULL;
        }
        for (int i = 0; i < 256; i++) {
            c[i].r = c[i].g = c[i].b = (Uint8)i;
            c[i].a                   = 255;
        }
        p->ncolors  = 256;
        p->colors   = c;
        p->version  = 1;
        p->refcount = 1;
        f->palette  = p;
    } else if (f->BytesPerPixel == 4) {
        f->Rmask  = 0x00FF0000;
        f->Gmask  = 0x0000FF00;
        f->Bmask  = 0x000000FF;
        f->Amask  = 0xFF000000;
        f->Rshift = 16;
        f->Gshift = 8;
        f->Ashift = 24;
    }
    return f;
}

static void free_format(SDL_PixelFormat* f)
{
    if (f == NULL) {
        return;
    }
    if (f->palette != NULL) {
        free(f->palette->colors);
        free(f->palette);
    }
    free(f);
}

SDL_PixelFormat* SDL_AllocFormat(Uint32 pixel_format)
{
    return new_format(pixel_format, 0);
}

void SDL_FreeFormat(SDL_PixelFormat* format)
{
    free_format(format);
}

Uint32 SDL_MapRGB(const SDL_PixelFormat* format, Uint8 r, Uint8 g, Uint8 b)
{
    if (format != NULL && format->BytesPerPixel == 1) {
        return 0;
    }
    return 0xFF000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | b;
}

SDL_Surface* SDL_CreateRGBSurface(Uint32 flags, int width, int height, int depth, Uint32 Rmask, Uint32 Gmask,
                                  Uint32 Bmask, Uint32 Amask)
{
    (void)flags;
    (void)Rmask;
    (void)Gmask;
    (void)Bmask;
    (void)Amask;
    if (depth != 8 && depth != 32) {
        SDL_SetError("No %d-bit surfaces", depth);
        return NULL;
    }
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    if (s == NULL) {
        return NULL;
    }
    s->format = new_format(depth == 8 ? SDL_PIXELFORMAT_INDEX8 : SDL_PIXELFORMAT_ARGB8888, depth);
    if (s->format == NULL) {
        free(s);
        return NULL;
    }
    s->w           = width;
    s->h           = height;
    s->pitch       = (width * s->format->BytesPerPixel + 3) & ~3;
    s->refcount    = 1;
    s->clip_rect.w = width;
    s->clip_rect.h = height;
    const size_t size = (size_t)s->pitch * (height > 0 ? height : 1);
    s->pixels         = heap_caps_aligned_calloc(64, 1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s->pixels == NULL) {
        ESP_LOGW(TAG, "No memory for a %dx%d surface of %d bits", width, height, depth);
        free_format(s->format);
        free(s);
        SDL_OutOfMemory();
        return NULL;
    }
    return s;
}

void SDL_FreeSurface(SDL_Surface* s)
{
    if (s == NULL || --s->refcount > 0) {
        return;
    }
    if (s == frame) {
        frame = NULL;
    }
    heap_caps_free(s->pixels);
    free_format(s->format);
    free(s);
}

int SDL_LockSurface(SDL_Surface* s)
{
    if (s != NULL) {
        s->locked++;
    }
    return 0;
}

void SDL_UnlockSurface(SDL_Surface* s)
{
    if (s != NULL && s->locked > 0) {
        s->locked--;
    }
}

int SDL_SetPaletteColors(SDL_Palette* palette, const SDL_Color* colors, int first, int ncolors)
{
    if (palette == NULL || colors == NULL) {
        return -1;
    }
    for (int i = 0; i < ncolors && first + i < palette->ncolors; i++) {
        palette->colors[first + i] = colors[i];
    }
    palette->version++;
    // The engine does not render after a change of the cycling colours
    // (screen.cpp:1578-1589), and its cursor is in the picture only now.
    if (frame != NULL && palette == frame->format->palette) {
        present();
    }
    return 0;
}

// The engine converts only loaded BMP files (image_tool.cpp, for pictures
// that a player adds) and the window icon: not here.
SDL_Surface* SDL_ConvertSurface(SDL_Surface* src, const SDL_PixelFormat* fmt, Uint32 flags)
{
    (void)src;
    (void)fmt;
    (void)flags;
    SDL_SetError("No surface conversion");
    return NULL;
}

SDL_Surface* SDL_LoadBMP_RW(SDL_RWops* src, int freesrc)
{
    if (src != NULL && freesrc) {
        SDL_RWclose(src);
    }
    SDL_SetError("No BMP files");
    return NULL;
}

int SDL_SaveBMP_RW(SDL_Surface* surface, SDL_RWops* dst, int freedst)
{
    (void)surface;
    if (dst != NULL && freedst) {
        SDL_RWclose(dst);
    }
    return SDL_SetError("No BMP files");
}

// The display: one panel, one mode.

int SDL_GetNumVideoDisplays(void)
{
    return 1;
}

int SDL_GetDisplayBounds(int displayIndex, SDL_Rect* rect)
{
    (void)displayIndex;
    *rect = (SDL_Rect){0, 0, PANEL_W, PANEL_H};
    return 0;
}

int SDL_GetNumDisplayModes(int displayIndex)
{
    (void)displayIndex;
    return 1;
}

int SDL_GetDisplayMode(int displayIndex, int modeIndex, SDL_DisplayMode* mode)
{
    (void)displayIndex;
    (void)modeIndex;
    memset(mode, 0, sizeof(*mode));
    mode->format       = SDL_PIXELFORMAT_RGB565;
    mode->w            = PANEL_W;
    mode->h            = PANEL_H;
    mode->refresh_rate = 60;
    return 0;
}

int SDL_GetCurrentDisplayMode(int displayIndex, SDL_DisplayMode* mode)
{
    return SDL_GetDisplayMode(displayIndex, 0, mode);
}

// Window, renderer, texture

SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags)
{
    (void)x;
    (void)y;
    SDL_Window* win = (SDL_Window*)calloc(1, sizeof(SDL_Window));
    if (win != NULL) {
        win->w = w;
        win->h = h;
        // The pointer is always "in the window" (screen.cpp, isMouseCursorActive()).
        win->flags = flags | SDL_WINDOW_MOUSE_FOCUS | SDL_WINDOW_INPUT_FOCUS;
        if (title != NULL) {
            strlcpy(win->title, title, sizeof(win->title));
        }
    }
    ESP_LOGI(TAG, "Window %dx%d", w, h);
    return win;
}

void SDL_DestroyWindow(SDL_Window* window)
{
    free(window);
}

void SDL_SetWindowTitle(SDL_Window* window, const char* title)
{
    if (window != NULL && title != NULL) {
        strlcpy(window->title, title, sizeof(window->title));
    }
}

const char* SDL_GetWindowTitle(SDL_Window* window)
{
    return window != NULL ? window->title : "";
}

void SDL_SetWindowIcon(SDL_Window* window, SDL_Surface* icon)
{
    (void)window;
    (void)icon;
}

Uint32 SDL_GetWindowFlags(SDL_Window* window)
{
    return window != NULL ? window->flags : 0;
}

int SDL_SetWindowFullscreen(SDL_Window* window, Uint32 flags)
{
    if (window != NULL) {
        const Uint32 mask = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP;
        window->flags     = (window->flags & ~mask) | (flags & mask);
    }
    return 0;
}

void SDL_GetWindowPosition(SDL_Window* window, int* x, int* y)
{
    (void)window;
    if (x) *x = 0;
    if (y) *y = 0;
}

void SDL_GetWindowSize(SDL_Window* window, int* w, int* h)
{
    if (w) *w = window != NULL ? window->w : PANEL_W;
    if (h) *h = window != NULL ? window->h : PANEL_H;
}

void SDL_SetWindowSize(SDL_Window* window, int w, int h)
{
    if (window != NULL) {
        window->w = w;
        window->h = h;
    }
}

int SDL_GetWindowDisplayIndex(SDL_Window* window)
{
    (void)window;
    return 0;
}

void SDL_SetWindowGrab(SDL_Window* window, SDL_bool grabbed)
{
    (void)window;
    (void)grabbed;
}

int SDL_GetNumRenderDrivers(void)
{
    return 1;
}

int SDL_GetRenderDriverInfo(int index, SDL_RendererInfo* info)
{
    (void)index;
    memset(info, 0, sizeof(*info));
    info->name                = "tanmatsu";
    info->flags               = SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC;
    info->num_texture_formats = 1;
    info->texture_formats[0]  = SDL_PIXELFORMAT_INDEX8;
    info->max_texture_width   = PANEL_W;
    info->max_texture_height  = PANEL_H;
    return 0;
}

SDL_Renderer* SDL_CreateRenderer(SDL_Window* window, int index, Uint32 flags)
{
    (void)window;
    (void)index;
    (void)flags;
    return (SDL_Renderer*)calloc(1, sizeof(SDL_Renderer));
}

void SDL_DestroyRenderer(SDL_Renderer* renderer)
{
    free(renderer);
}

int SDL_SetRenderDrawColor(SDL_Renderer* renderer, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    (void)renderer;
    (void)r;
    (void)g;
    (void)b;
    (void)a;
    return 0;
}

int SDL_SetRenderTarget(SDL_Renderer* renderer, SDL_Texture* texture)
{
    (void)renderer;
    (void)texture;
    return 0;
}

int SDL_RenderSetVSync(SDL_Renderer* renderer, int vsync)
{
    (void)renderer;
    (void)vsync;
    return 0;
}

static void stale_all(void)
{
    for (int i = 0; i < PICTURES; i++) {
        stale[i] = (SDL_Rect){0, 0, picture_w, picture_h};
    }
}

// The size of the game's picture: the pictures and the panel layout follow it.
int SDL_RenderSetLogicalSize(SDL_Renderer* renderer, int w, int h)
{
    (void)renderer;
    if (w == picture_w && h == picture_h && display_ready) {
        return 0;
    }
    if (w > PANEL_W || h > PANEL_H) {
        return SDL_SetError("A %dx%d picture does not fit the panel", w, h);
    }
    Uint16* fresh[PICTURES];
    for (int i = 0; i < PICTURES; i++) {
        fresh[i] = tpk_display_alloc_buffer(w, h);
        if (fresh[i] == NULL) {
            while (i-- > 0) {
                heap_caps_free(fresh[i]);
            }
            return SDL_OutOfMemory();
        }
    }
    if (display_ready) {
        tpk_display_present_wait();
    }
    tpk_display_set_pixel_aspect(1.0f);
    const esp_err_t res = display_ready ? tpk_display_set_picture_size(w, h) : tpk_display_init(w, h);
    if (res != ESP_OK) {
        for (int i = 0; i < PICTURES; i++) {
            heap_caps_free(fresh[i]);
        }
        return SDL_SetError("Display set-up failed: %s", esp_err_to_name(res));
    }
    for (int i = 0; i < PICTURES; i++) {
        heap_caps_free(pictures[i]);
        pictures[i] = fresh[i];
    }
    picture_w     = w;
    picture_h     = h;
    display_ready = true;
    stale_all();
    ESP_LOGI(TAG, "Picture %dx%d", w, h);
    return 0;
}

SDL_Texture* SDL_CreateTextureFromSurface(SDL_Renderer* renderer, SDL_Surface* surface)
{
    (void)renderer;
    if (surface == NULL || surface->format->BytesPerPixel != 1) {
        SDL_SetError("Only 8-bit textures");
        return NULL;
    }
    SDL_Texture* t = (SDL_Texture*)calloc(1, sizeof(SDL_Texture));
    if (t != NULL) {
        t->w  = surface->w;
        t->h  = surface->h;
        frame = surface;
        stale_all();
    }
    return t;
}

void SDL_DestroyTexture(SDL_Texture* texture)
{
    free(texture);
}

static void stale_add(SDL_Rect* s, SDL_Rect r)
{
    if (s->w == 0 || s->h == 0) {
        *s = r;
        return;
    }
    const int x0 = s->x < r.x ? s->x : r.x;
    const int y0 = s->y < r.y ? s->y : r.y;
    const int x1 = s->x + s->w > r.x + r.w ? s->x + s->w : r.x + r.w;
    const int y1 = s->y + s->h > r.y + r.h ? s->y + s->h : r.y + r.h;
    *s           = (SDL_Rect){x0, y0, x1 - x0, y1 - y0};
}

// Only the rectangle counts: see the top of this file.
int SDL_UpdateTexture(SDL_Texture* texture, const SDL_Rect* rect, const void* pixels, int pitch)
{
    (void)texture;
    (void)pixels;
    (void)pitch;
    SDL_Rect r = {0, 0, picture_w, picture_h};
    if (rect != NULL) {
        r = *rect;
        if (r.x < 0) {
            r.w += r.x;
            r.x = 0;
        }
        if (r.y < 0) {
            r.h += r.y;
            r.y = 0;
        }
        if (r.x + r.w > picture_w) r.w = picture_w - r.x;
        if (r.y + r.h > picture_h) r.h = picture_h - r.y;
        if (r.w <= 0 || r.h <= 0) {
            return 0;
        }
    }
    for (int i = 0; i < PICTURES; i++) {
        stale_add(&stale[i], r);
    }
    return 0;
}

int SDL_RenderClear(SDL_Renderer* renderer)
{
    (void)renderer;
    return 0;
}

int SDL_RenderCopy(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_Rect* srcrect, const SDL_Rect* dstrect)
{
    (void)renderer;
    (void)texture;
    (void)srcrect;
    (void)dstrect;
    return 0;
}

// The colour conversion

static IRAM_ATTR __attribute__((noinline)) void convert_cpu(Uint16* out, const Uint8* in, int n)
{
    int i = 0;
    for (; i < n && ((uintptr_t)(in + i) & 3) != 0; i++) {
        out[i] = lut[in[i]];
    }
    if (((uintptr_t)(out + i) & 3) == 0) {
        for (; i + 4 <= n; i += 4) {
            const uint32_t p = *(const uint32_t*)(in + i);
            uint32_t*      q = (uint32_t*)(out + i);
            q[0]             = lut[p & 0xFF] | ((uint32_t)lut[(p >> 8) & 0xFF] << 16);
            q[1]             = lut[(p >> 16) & 0xFF] | ((uint32_t)lut[p >> 24] << 16);
        }
    }
    for (; i < n; i++) {
        out[i] = lut[in[i]];
    }
}

// A 3x5 digit font for the frame rate, one bit for each pixel, top row first.
static const Uint16 digit_font[10] = {
    075557, 022222, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
};

static void draw_fps(Uint16* picture, int w)
{
    char text[8];
    int  len = snprintf(text, sizeof(text), "%d", fps_now);
    for (int c = 0; c < len; c++) {
        const Uint16 glyph = digit_font[text[c] - '0'];
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 3; x++) {
                const bool on = (glyph >> (14 - (y * 3 + x))) & 1;
                for (int sy = 0; sy < 2; sy++) {
                    Uint16* p = picture + (2 + y * 2 + sy) * w + 2 + c * 8 + x * 2;
                    p[0] = p[1] = on ? 0xFFFF : 0;
                }
            }
        }
    }
}

static void present(void)
{
    SDL_Surface* s = frame;
    if (s == NULL || !display_ready || s->w != picture_w || s->h != picture_h) {
        return;
    }
    const SDL_Palette* pal = s->format->palette;
    if (pal->version != shown_palette_version) {
        shown_palette_version = pal->version;
        for (int i = 0; i < 256; i++) {
            const SDL_Color c = pal->colors[i];
            lut[i]            = (Uint16)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
        }
        stale_all();
    }
    // A picture that the panel does not hold. With both offered, wait for
    // the panel: then at most one is busy.
    int p = -1;
    for (int tries = 0; tries < 2 && p < 0; tries++) {
        for (int i = 0; i < PICTURES; i++) {
            if (!tpk_display_picture_busy(pictures[i]) && (p < 0 || stale[i].w * stale[i].h < stale[p].w * stale[p].h)) {
                p = i;
            }
        }
        if (p < 0) {
            tpk_display_present_wait();
        }
    }
    if (p < 0) {
        return;
    }
    SDL_Rect r = stale[p];
    if (show_fps) {
        stale_add(&r, (SDL_Rect){0, 0, 48, 16});
    }
    if (r.w <= 0 || r.h <= 0) {
        return;  // nothing new to show
    }
#ifndef FH2_RELEASE
    const int64_t t0 = esp_timer_get_time();
#endif
    Uint16* picture = pictures[p];
    for (int y = r.y; y < r.y + r.h; y++) {
        convert_cpu(picture + y * picture_w + r.x, (const Uint8*)s->pixels + y * s->pitch + r.x, r.w);
    }
    stale[p] = (SDL_Rect){0, 0, 0, 0};
    if (show_fps) {
        draw_fps(picture, picture_w);
    }
#ifndef FH2_RELEASE
    const int64_t t1 = esp_timer_get_time();
#endif
    tpk_display_present_async(picture);
    frame_number++;

    const int64_t now = esp_timer_get_time();
    fps_count++;
    if (now - fps_second_start >= 1000000) {
        fps_now          = (int)((fps_count * 1000000LL + 500000) / (now - fps_second_start));
        fps_count        = 0;
        fps_second_start = now;
    }
#ifndef FH2_RELEASE
    stat_convert_us += t1 - t0;
    stat_present_us += now - t1;
    stat_pixels += (int64_t)r.w * r.h;
    stat_frames++;
    if (stat_start == 0) {
        stat_start = now;
        stat_frames = 0;
        stat_convert_us = stat_present_us = stat_pixels = 0;
    } else if (now - stat_start >= 5000000 && stat_frames > 0) {
        ESP_LOGI(TAG, "%d presents in 5 s at %dx%d: %d us colour conversion each, %d us offering, %d%% of the picture",
                 stat_frames, s->w, s->h, (int)(stat_convert_us / stat_frames), (int)(stat_present_us / stat_frames),
                 (int)(stat_pixels * 100 / stat_frames / (s->w * s->h)));
        stat_start = now;
        stat_frames = 0;
        stat_convert_us = stat_present_us = stat_pixels = 0;
    }
#endif
}

void SDL_RenderPresent(SDL_Renderer* renderer)
{
    (void)renderer;
    tpk_crashlog_progress();
    present();
}

void sdl2_video_idle(void)
{
    if (frame != NULL && frame->format->palette->version != shown_palette_version) {
        present();
    }
}

unsigned sdl2_video_frame_number(void)
{
    return frame_number;
}

void sdl2_video_toggle_fps(void)
{
    show_fps = !show_fps;
    stale_all();
}

void sdl2_video_size(int* w, int* h)
{
    *w = picture_w ? picture_w : PANEL_W;
    *h = picture_h ? picture_h : PANEL_H;
}

void sdl2_video_stop(void)
{
    if (display_ready) {
        tpk_display_present_wait_ms(500);
    }
}

// Cursors: the game draws its own ("cursor soft rendering = on").

SDL_Cursor* SDL_CreateColorCursor(SDL_Surface* surface, int hot_x, int hot_y)
{
    (void)surface;
    (void)hot_x;
    (void)hot_y;
    static SDL_Cursor cursor;
    return &cursor;
}

void SDL_SetCursor(SDL_Cursor* cursor)
{
    (void)cursor;
}

void SDL_FreeCursor(SDL_Cursor* cursor)
{
    (void)cursor;
}

int SDL_ShowCursor(int toggle)
{
    (void)toggle;
    return SDL_DISABLE;
}
