/*
 * QEMU SDL display driver
 *
 * Copyright (c) 2003 Fabrice Bellard
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
/* Ported SDL 1.2 code to 2.0 by Dave Airlie. */

#include "qemu/osdep.h"
#include "ui/console.h"
#include "ui/input.h"
#include "ui/sdl2.h"

/* Opt-in software path. X11/WSLg can present a small dirty rectangle
 * directly. SDL_RenderPresent on the software renderer uploads the entire
 * window even for a cursor move. Never mix the two APIs on one window. */
SDL_Rect pi4_viewport(int w, int h, int sw, int sh)
{
    int vw = MAX(1, MIN(w, (int64_t)h * sw / MAX(sh, 1)));
    int vh = MAX(1, MIN(h, (int64_t)w * sh / MAX(sw, 1)));

    /* Use the same rectangle for direct rendering and tablet input. */
    if (w >= sw && h >= sh && sw > 0 && sh > 0 &&
        !g_strcmp0(g_getenv("PI4_SDL_CENTRE"), "1")) {
        vw = sw;
        vh = sh;
    }
    return (SDL_Rect){ (w - vw) / 2, (h - vh) / 2, vw, vh };
}

static void pi4_present(struct sdl2_console *scon, int x, int y, int w, int h)
{
    DisplaySurface *src = scon->surface;
    SDL_Surface *dst = SDL_GetWindowSurface(scon->real_window);
    int sw = surface_width(src), sh = surface_height(src);
    SDL_Rect v, r;
    bool full;

    if (!dst || !sw || !sh || !dst->w || !dst->h ||
        (SDL_GetWindowFlags(scon->real_window) & SDL_WINDOW_MINIMIZED)) {
        return;
    }
    v = pi4_viewport(dst->w, dst->h, sw, sh);
    full = (x == 0 && y == 0 && w == sw && h == sh) ||
           scon->last_w != dst->w || scon->last_h != dst->h;
    if (full) {
        if (v.w != dst->w || v.h != dst->h) {
            SDL_FillRect(dst, NULL, 0);
        }
        r = v;
    } else {
        /* Round both edges up, the inverse of floor(d * source / view).
         * Clipped updates and full redraws then sample identical pixels. */
        int x0 = DIV_ROUND_UP((int64_t)x * v.w, sw);
        int y0 = DIV_ROUND_UP((int64_t)y * v.h, sh);
        int x1 = DIV_ROUND_UP((int64_t)(x + w) * v.w, sw);
        int y1 = DIV_ROUND_UP((int64_t)(y + h) * v.h, sh);
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        r = (SDL_Rect){ v.x + x0, v.y + y0, x1 - x0, y1 - y0 };
    }

    if (surface_format(src) == PIXMAN_x8r8g8b8 &&
        dst->format->format == SDL_PIXELFORMAT_RGB888) {
        uint8_t *pixels;
        if (SDL_MUSTLOCK(dst) && SDL_LockSurface(dst) != 0) {
            return;
        }
        pixels = dst->pixels;
        if (v.w != sw && (scon->map_width != v.w || scon->map_source != sw)) {
            scon->map_x = g_renew(int, scon->map_x, v.w);
            for (int i = 0; i < v.w; i++) {
                scon->map_x[i] = (int64_t)i * sw / v.w;
            }
            scon->map_width = v.w;
            scon->map_source = sw;
        }
        for (int j = r.y; j < r.y + r.h; j++) {
            int sy = (int64_t)(j - v.y) * sh / v.h;
            const uint32_t *from = (const uint32_t *)(surface_data(src) +
                                                     sy * surface_stride(src));
            uint32_t *to = (uint32_t *)(pixels + (size_t)j * dst->pitch) + r.x;
            if (v.w == sw) {
                memcpy(to, from + (r.x - v.x), r.w * 4);
            } else {
                const int *map = scon->map_x + (r.x - v.x);
                for (int i = 0; i < r.w; i++) {
                    to[i] = from[map[i]];
                }
            }
        }
        if (SDL_MUSTLOCK(dst)) {
            SDL_UnlockSurface(dst);
        }
    } else {
        /* Unusual visual or QEMU placeholder. Let SDL convert the format. */
        SDL_Surface *tmp = SDL_CreateRGBSurfaceWithFormatFrom(
            surface_data(src), sw, sh, surface_bits_per_pixel(src),
            surface_stride(src), scon->direct_format);
        if (!tmp) {
            return;
        }
        SDL_SetSurfaceBlendMode(tmp, SDL_BLENDMODE_NONE);
        SDL_BlitScaled(tmp, NULL, dst, &v);
        SDL_FreeSurface(tmp);
        full = true;
    }
    if (full) {
        r = (SDL_Rect){ 0, 0, dst->w, dst->h };
    }
    if (SDL_UpdateWindowSurfaceRects(scon->real_window, &r, 1) == 0) {
        scon->last_w = dst->w;
        scon->last_h = dst->h;
    } else {
        scon->last_w = scon->last_h = 0;
    }
}


void sdl2_2d_update(DisplayChangeListener *dcl,
                    int x, int y, int w, int h)
{
    struct sdl2_console *scon = container_of(dcl, struct sdl2_console, dcl);
    DisplaySurface *surf = scon->surface;
    SDL_Rect rect;
    size_t surface_data_offset;
    assert(!scon->opengl);

    if (scon->direct) {
        pi4_present(scon, x, y, w, h);
        return;
    }
    if (!scon->texture) {
        return;
    }

    surface_data_offset = surface_bytes_per_pixel(surf) * x +
                          surface_stride(surf) * y;
    rect.x = x;
    rect.y = y;
    rect.w = w;
    rect.h = h;

    SDL_UpdateTexture(scon->texture, &rect,
                      surface_data(surf) + surface_data_offset,
                      surface_stride(surf));
    SDL_RenderClear(scon->real_renderer);
    SDL_RenderCopy(scon->real_renderer, scon->texture, NULL, NULL);
    SDL_RenderPresent(scon->real_renderer);
}

void sdl2_2d_switch(DisplayChangeListener *dcl,
                    DisplaySurface *new_surface)
{
    struct sdl2_console *scon = container_of(dcl, struct sdl2_console, dcl);
    DisplaySurface *old_surface = scon->surface;
    int format = 0;

    assert(!scon->opengl);

    scon->surface = new_surface;

    if (scon->texture) {
        SDL_DestroyTexture(scon->texture);
        scon->texture = NULL;
    }

    if (surface_is_placeholder(new_surface) && qemu_console_get_index(dcl->con)) {
        sdl2_window_destroy(scon);
        return;
    }

    if (!scon->real_window) {
        sdl2_window_create(scon);
    } else if (old_surface &&
               ((surface_width(old_surface)  != surface_width(new_surface)) ||
                (surface_height(old_surface) != surface_height(new_surface)))) {
        sdl2_window_resize(scon);
    }

    if (!scon->direct) {
        SDL_RenderSetLogicalSize(scon->real_renderer,
                             surface_width(new_surface),
                             surface_height(new_surface));
    }

    switch (surface_format(scon->surface)) {
    case PIXMAN_x1r5g5b5:
        format = SDL_PIXELFORMAT_ARGB1555;
        break;
    case PIXMAN_r5g6b5:
        format = SDL_PIXELFORMAT_RGB565;
        break;
    case PIXMAN_a8r8g8b8:
    case PIXMAN_x8r8g8b8:
        format = SDL_PIXELFORMAT_ARGB8888;
        break;
    case PIXMAN_a8b8g8r8:
    case PIXMAN_x8b8g8r8:
        format = SDL_PIXELFORMAT_ABGR8888;
        break;
    case PIXMAN_r8g8b8a8:
    case PIXMAN_r8g8b8x8:
        format = SDL_PIXELFORMAT_RGBA8888;
        break;
    case PIXMAN_b8g8r8x8:
        format = SDL_PIXELFORMAT_BGRX8888;
        break;
    case PIXMAN_b8g8r8a8:
        format = SDL_PIXELFORMAT_BGRA8888;
        break;
    default:
        g_assert_not_reached();
    }
    if (scon->direct) {
        scon->direct_format = format;
        sdl2_2d_redraw(scon);
        return;
    }
    scon->texture = SDL_CreateTexture(scon->real_renderer, format,
                                      SDL_TEXTUREACCESS_STREAMING,
                                      surface_width(new_surface),
                                      surface_height(new_surface));
    sdl2_2d_redraw(scon);
}

void sdl2_2d_refresh(DisplayChangeListener *dcl)
{
    struct sdl2_console *scon = container_of(dcl, struct sdl2_console, dcl);

    assert(!scon->opengl);
    if (scon->direct) {
        sdl2_poll_events(scon);
        qemu_console_hw_update(dcl->con);
    } else {
        qemu_console_hw_update(dcl->con);
        sdl2_poll_events(scon);
    }
}

void sdl2_2d_redraw(struct sdl2_console *scon)
{
    assert(!scon->opengl);

    if (!scon->surface) {
        return;
    }
    sdl2_2d_update(&scon->dcl, 0, 0,
                   surface_width(scon->surface),
                   surface_height(scon->surface));
}

bool sdl2_2d_check_format(DisplayChangeListener *dcl,
                          pixman_format_code_t format)
{
    /*
     * We let SDL convert for us a few more formats than,
     * the native ones. These are the ones I have tested.
     */
    return (format == PIXMAN_x8r8g8b8 ||
            format == PIXMAN_a8r8g8b8 ||
            format == PIXMAN_a8b8g8r8 ||
            format == PIXMAN_x8b8g8r8 ||
            format == PIXMAN_b8g8r8x8 ||
            format == PIXMAN_b8g8r8a8 ||
            format == PIXMAN_r8g8b8x8 ||
            format == PIXMAN_r8g8b8a8 ||
            format == PIXMAN_x1r5g5b5 ||
            format == PIXMAN_r5g6b5);
}
