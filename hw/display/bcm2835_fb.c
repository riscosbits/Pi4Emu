/*
 * Raspberry Pi emulation (c) 2012 Gregory Estrade
 * Refactoring for Pi2 Copyright (c) 2015, Microsoft. Written by Andrew Baumann.
 *
 * Heavily based on milkymist-vgafb.c, copyright terms below:
 *  QEMU model of the Milkymist VGA framebuffer.
 *
 *  Copyright (c) 2010-2012 Michael Walle <michael@walle.cc>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/display/bcm2835_fb.h"
#include "hw/core/hw-error.h"
#include "hw/core/irq.h"
#include "ui/console.h"
#include "framebuffer.h"
#include "ui/pixel_ops.h"
#include "hw/misc/bcm2835_mbox_defs.h"
#include "hw/core/qdev-properties.h"
#include "migration/vmstate.h"
#include "monitor/hmp.h"
#include "qemu/log.h"
#include "qemu/module.h"
#ifdef CONFIG_LINUX
#include <math.h>
#include "hw/misc/bcm2835_vchiq.h"
#endif

#define DEFAULT_VCRAM_SIZE 0x4000000
#define BCM2835_FB_OFFSET  0x00100000

/* Maximum permitted framebuffer size; experimentally determined on an rpi2 */
#define XRES_MAX 3840
#define YRES_MAX 2560
/* Framebuffer size used if guest requests zero size */
#define XRES_SMALL 592
#define YRES_SMALL 488

static void fb_invalidate_display(void *opaque)
{
    BCM2835FBState *s = BCM2835_FB(opaque);

    s->invalidate = true;
}

#ifdef CONFIG_LINUX
/*
 * RISC OS's software pointer saves and restores a rectangle in guest RAM.
 * An accelerated SpriteV plot can bypass that protocol. Accept the same
 * DISP pointer as DX11 and draw it only on the host's console surface.
 * The save area belongs to this display and is never migrated.
 */
typedef struct Pi4Overlay {
    int x, y, w, h;
    uint32_t generation;
    uint32_t *under;
    size_t capacity;
    bool paint, narrow;
    int left, top, right, bottom;
    uint32_t scratch[XRES_MAX];
    uint32_t palette[256];
    unsigned skip_bits;
} Pi4Overlay;

/* The palette lives outside the framebuffer dirty range. A palette-only
 * change still requires a repaint. Read it once per refresh, avoiding a
 * physical memory lookup for each pixel of the 256-colour desktop. */
static bool overlay_indexed(uint32_t depth)
{
    return depth == 1 || depth == 2 || depth == 4 || depth == 8;
}

static bool overlay_palette(BCM2835FBState *s)
{
    uint8_t raw[256 * 4];
    uint32_t *palette = s->overlay->palette;
    unsigned entries = 1u << s->config.bpp;
    bool changed = false;

    if (address_space_read(&s->dma_as, s->vcram_base, MEMTXATTRS_UNSPECIFIED,
                           raw, entries * 4) != MEMTX_OK) {
        return false;
    }
    for (unsigned i = 0; i < entries; i++) {
        uint32_t value = bswap32(ldl_le_p(raw + i * 4)) >> 8;
        changed |= value != palette[i];
        palette[i] = value;
    }
    return changed;
}

static void overlay_restore(Pi4Overlay *o, DisplaySurface *ds)
{
    for (int y = 0; y < o->h; y++) {
        memcpy(surface_data(ds) + (o->y + y) * surface_stride(ds) + o->x * 4,
               o->under + y * o->w, o->w * 4);
    }
}

/*
 * VGA dirty pages are 4 KB, frequently spanning a whole small window.
 * Compare after conversion so padding changes don't force a repaint.
 * Scan unchanged edges a cache line at a time on wide desktops.
 */
static void overlay_damage(Pi4Overlay *o, uint32_t *dst, int width, int y)
{
    int lo = 0, hi = width;

    while (hi - lo >= 16 && !memcmp(dst + lo, o->scratch + lo, 64)) {
        lo += 16;
    }
    while (lo < hi && dst[lo] == o->scratch[lo]) {
        lo++;
    }
    if (lo == hi) {
        return;
    }
    while (hi - lo >= 16 && !memcmp(dst + hi - 16, o->scratch + hi - 16, 64)) {
        hi -= 16;
    }
    while (dst[hi - 1] == o->scratch[hi - 1]) {
        hi--;
    }
    memcpy(dst + lo, o->scratch + lo, (hi - lo) * 4);
    o->left = MIN(o->left, lo);
    o->right = MAX(o->right, hi);
    o->top = MIN(o->top, y);
    o->bottom = MAX(o->bottom, y + 1);
}
#endif

static void draw_line_src16(void *opaque, uint8_t *dst, const uint8_t *src,
                            int width, int deststep)
{
    BCM2835FBState *s = opaque;
    uint16_t rgb565;
    uint32_t rgb888;
    uint8_t r, g, b;
    DisplaySurface *surface = qemu_console_surface(s->con);
    int bpp = surface_bits_per_pixel(surface);
    bool swap_rb = !bcm2835_fb_display_order(s, &s->config);

#ifdef CONFIG_LINUX
    Pi4Overlay *o = s->overlay;
    int y = 0;

    if (o && (o->narrow || (!o->paint && o->h))) {
        y = (dst - (uint8_t *)surface_data(surface)) / surface_stride(surface);
        if (!o->paint && y >= o->y && y < o->y + o->h) {
            overlay_restore(o, surface);
            o->paint = true;
        }
    }

    if (o && bpp == 32 && deststep == 0 &&
        (overlay_indexed(s->config.bpp) || s->config.bpp == 16)) {
        unsigned depth = s->config.bpp;
        uint32_t *out = o->narrow ? o->scratch : (uint32_t *)dst;

        if (depth == 16) {
            /* Expand RGB565 over the full 0..255 range, like DX11. */
            for (int x = 0; x < width; x++) {
                uint16_t v = lduw_le_p(src + 2 * x);
                r = ((v >> 11) & 31) * 255 / 31;
                g = ((v >> 5) & 63) * 255 / 63;
                b = (v & 31) * 255 / 31;
                out[x] = rgb_to_pixel32(r, g, b);
            }
        } else if (depth == 8) {
            for (int x = 0; x < width; x++) {
                out[x] = o->palette[src[x]];
            }
        } else {
            unsigned mask = (1u << depth) - 1;
            unsigned bit = o->skip_bits;
            for (int x = 0; x < width; x++, bit += depth) {
                unsigned index = (src[bit >> 3] >> (bit & 7)) & mask;
                out[x] = o->palette[index];
            }
        }
        if (o->narrow) {
            overlay_damage(o, (uint32_t *)dst, width, y);
        }
        return;
    }
#endif

    /* Common 32-bit SDL surface. Select conversion once per row,
     * retaining the padding byte and RGB order of rgb_to_pixel32. */
    if (s->config.bpp == 32 && bpp == 32 && deststep == 0) {
        uint32_t *out = (uint32_t *)dst;
#ifdef CONFIG_LINUX
        if (o && o->narrow) {
            out = o->scratch;
        }
#endif
        if (swap_rb) {
            for (int x = 0; x < width; x++) {
                out[x] = ldl_le_p(src + 4 * x) & 0xffffff;
            }
        } else {
            for (int x = 0; x < width; x++) {
                out[x] = bswap32(ldl_le_p(src + 4 * x)) >> 8;
            }
        }
#ifdef CONFIG_LINUX
        if (o && o->narrow) {
            overlay_damage(o, (uint32_t *)dst, width, y);
        }
#endif
        return;
    }

    while (width--) {
        switch (s->config.bpp) {
        case 8:
            /* lookup palette starting at video ram base
             * TODO: cache translation, rather than doing this each time!
             */
            rgb888 = ldl_le_phys(&s->dma_as, s->vcram_base + (*src << 2));
            r = (rgb888 >> 0) & 0xff;
            g = (rgb888 >> 8) & 0xff;
            b = (rgb888 >> 16) & 0xff;
            src++;
            break;
        case 16:
            rgb565 = lduw_le_p(src);
            r = ((rgb565 >> 11) & 0x1f) << 3;
            g = ((rgb565 >>  5) & 0x3f) << 2;
            b = ((rgb565 >>  0) & 0x1f) << 3;
            src += 2;
            break;
        case 24:
            r = src[0];
            g = src[1];
            b = src[2];
            src += 3;
            break;
        case 32:
            rgb888 = ldl_le_p(src);
            r = (rgb888 >> 0) & 0xff;
            g = (rgb888 >> 8) & 0xff;
            b = (rgb888 >> 16) & 0xff;
            src += 4;
            break;
        default:
            r = 0;
            g = 0;
            b = 0;
            break;
        }

        if (swap_rb) {
            /* swap to BGR pixel format */
            uint8_t tmp = r;
            r = b;
            b = tmp;
        }

        switch (bpp) {
        case 8:
            *dst++ = rgb_to_pixel8(r, g, b);
            break;
        case 15:
            *(uint16_t *)dst = rgb_to_pixel15(r, g, b);
            dst += 2;
            break;
        case 16:
            *(uint16_t *)dst = rgb_to_pixel16(r, g, b);
            dst += 2;
            break;
        case 24:
            rgb888 = rgb_to_pixel24(r, g, b);
            *dst++ = rgb888 & 0xff;
            *dst++ = (rgb888 >> 8) & 0xff;
            *dst++ = (rgb888 >> 16) & 0xff;
            break;
        case 32:
            *(uint32_t *)dst = rgb_to_pixel32(r, g, b);
            dst += 4;
            break;
        default:
            return;
        }
    }
}

static bool fb_use_offsets(BCM2835FBConfig *config)
{
    /*
     * Return true if we should use the viewport offsets.
     * Experimentally, the hardware seems to do this only if the
     * viewport size is larger than the physical screen. (It doesn't
     * prevent the guest setting this silly viewport setting, though...)
     */
    return config->xres_virtual > config->xres ||
        config->yres_virtual > config->yres;
}

#ifdef CONFIG_LINUX
static uint32_t overlay_blend(uint32_t fg, uint32_t bg)
{
    unsigned a = fg >> 24;
    uint32_t rgb = 0;

    if (!a) {
        return bg;
    }
    if (a == 255) {
        return fg & 0xffffff;
    }
    for (int i = 0; i <= 16; i += 8) {
        unsigned c = ((fg >> i) & 255) * a + ((bg >> i) & 255) * (255 - a);
        rgb |= ((c + 127) / 255) << i;
    }
    return rgb;
}

static void overlay_draw(Pi4Overlay *o, DisplaySurface *ds, const VchiqCursor *c)
{
    int fw = surface_width(ds), fh = surface_height(ds);
    double dw = c->disp_w ? c->disp_w : fw;
    double dh = c->disp_h ? c->disp_h : fh;
    double scale = MIN(dw / fw, dh / fh);
    double left = (c->x - (dw - fw * scale) * 0.5) / scale;
    double top = (c->y - (dh - fh * scale) * 0.5) / scale;
    double w = c->w / scale, h = c->h / scale;
    size_t count;

    o->w = o->h = 0;
    o->generation = c->generation;
    if (!c->visible || !c->img_w || !c->img_h ||
        c->img_w > VCHIQ_DISP_SPRITE_MAX || c->img_h > VCHIQ_DISP_SPRITE_MAX ||
        w <= 0 || h <= 0 || w > 512 || h > 512 ||
        left >= fw || top >= fh || left + w <= 0 || top + h <= 0) {
        return;
    }
    o->x = MAX(0, (int)floor(left + 0.5));
    o->y = MAX(0, (int)floor(top + 0.5));
    o->w = MIN(fw, (int)floor(left + w + 0.5)) - o->x;
    o->h = MIN(fh, (int)floor(top + h + 0.5)) - o->y;
    count = o->w * o->h;
    if (!count) {
        o->w = o->h = 0;
        return;
    }
    if (count > o->capacity) {
        o->under = g_renew(uint32_t, o->under, count);
        o->capacity = count;
    }
    for (int y = 0; y < o->h; y++) {
        uint32_t *row = (uint32_t *)(surface_data(ds) +
                        (o->y + y) * surface_stride(ds)) + o->x;
        int sy = MIN((int)((o->y + y + 0.5 - top) * c->img_h / h),
                     (int)c->img_h - 1);
        memcpy(o->under + y * o->w, row, o->w * 4);
        for (int x = 0; x < o->w; x++) {
            int sx = MIN((int)((o->x + x + 0.5 - left) * c->img_w / w),
                         (int)c->img_w - 1);
            row[x] = overlay_blend(c->argb[sy * c->img_w + sx], row[x]);
        }
    }
}

static void bcm2835_fb_finalize(Object *obj)
{
    Pi4Overlay *o = BCM2835_FB(obj)->overlay;
    if (o) {
        g_free(o->under);
        g_free(o);
    }
}
#endif


static bool fb_update_display(void *opaque)
{
    BCM2835FBState *s = opaque;
    DisplaySurface *surface = qemu_console_surface(s->con);
    int first = 0;
    int last = 0;
    int src_width = 0;
    int dest_width = 0;
    uint32_t xoff = 0, yoff = 0;

    if (s->lock || !s->config.xres || !s->config.yres) {
        return true;
    }

    src_width = bcm2835_fb_get_pitch(&s->config);
    if (fb_use_offsets(&s->config)) {
        xoff = s->config.xoffset;
        yoff = s->config.yoffset;
    }

    dest_width = s->config.xres;

    switch (surface_bits_per_pixel(surface)) {
    case 0:
        return true;
    case 8:
        break;
    case 15:
        dest_width *= 2;
        break;
    case 16:
        dest_width *= 2;
        break;
    case 24:
        dest_width *= 3;
        break;
    case 32:
        dest_width *= 4;
        break;
    default:
        hw_error("bcm2835_fb: bad color depth\n");
        break;
    }

#ifdef CONFIG_LINUX
    if (s->overlay) {
        unsigned depth = s->config.bpp;

        if (overlay_indexed(depth) && overlay_palette(s)) {
            s->invalidate = true;
        }
        if (overlay_indexed(depth) || depth == 16 || depth == 24 || depth == 32) {
            /* Mailbox offsets are in pixels, including packed modes. */
            if (s->config.xres_virtual <= s->config.xres) {
                xoff = 0;
            }
            if (s->config.yres_virtual <= s->config.yres) {
                yoff = 0;
            }
            s->overlay->skip_bits = (xoff * depth) & 7;
            xoff = (xoff * depth) >> 3;
        }
    }
#endif
    if (s->invalidate) {
        hwaddr base = s->config.base + xoff + (hwaddr)yoff * src_width;
        framebuffer_update_memory_section(&s->fbsection, s->dma_mr,
                                          base,
                                          s->config.yres, src_width);
    }

#ifdef CONFIG_LINUX
    Pi4Overlay *o = s->overlay;
    VchiqCursor cursor = { 0 };
    bool compose = o && surface_bits_per_pixel(surface) == 32 &&
                   surface_width(surface) == s->config.xres &&
                   surface_height(surface) == s->config.yres &&
                   s->fbsection.mr && bcm2835_vchiq_get_cursor(&cursor);
    int x0 = s->config.xres, x1 = 0, y0 = s->config.yres, y1 = 0;

    if (o) {
        surface->flags &= ~QEMU_CURSOR_COMPOSITED;
        o->paint = !compose || s->invalidate || cursor.generation != o->generation;
        o->narrow = compose && !s->invalidate &&
                    (s->config.bpp == 32 || s->config.bpp == 16 ||
                     overlay_indexed(s->config.bpp)) &&
                    s->config.xres <= XRES_MAX &&
                    surface_stride(surface) == dest_width;
        o->left = x0;
        o->right = o->bottom = 0;
        o->top = y0;
        if (!compose || s->invalidate) {
            o->w = o->h = 0;
        } else if (o->paint && o->h) {
            overlay_restore(o, surface);
            x0 = o->x;
            x1 = o->x + o->w;
            y0 = o->y;
            y1 = o->y + o->h;
        }
    }
#endif
    framebuffer_update_display(surface, &s->fbsection,
                               s->config.xres, s->config.yres,
                               src_width, dest_width, 0, s->invalidate,
                               draw_line_src16, s, &first, &last);

#ifdef CONFIG_LINUX
    if (compose) {
        bool moved = cursor.generation != o->generation;

        if (o->paint) {
            overlay_draw(o, surface, &cursor);
        }
        if (o->h) {
            surface->flags |= QEMU_CURSOR_COMPOSITED;
        }
        if (moved && o->h) {
            x0 = MIN(x0, o->x);
            x1 = MAX(x1, o->x + o->w);
            y0 = MIN(y0, o->y);
            y1 = MAX(y1, o->y + o->h);
        }
        if (o->narrow) {
            x0 = MIN(x0, o->left);
            x1 = MAX(x1, o->right);
            y0 = MIN(y0, o->top);
            y1 = MAX(y1, o->bottom);
        } else if (first >= 0) {
            x0 = 0;
            x1 = s->config.xres;
            y0 = MIN(y0, first);
            y1 = MAX(y1, last + 1);
        }
        if (x1 > x0 && y1 > y0) {
            qemu_console_update(s->con, x0, y0, x1 - x0, y1 - y0);
        }
        s->invalidate = false;
        return true;
    }
#endif
    if (first >= 0) {
        qemu_console_update(s->con, 0, first, s->config.xres, last - first + 1);
    }

    s->invalidate = false;
    return true;
}

void bcm2835_fb_validate_config(BCM2835FBConfig *config)
{
    /*
     * Validate the config, and clip any bogus values into range,
     * as the hardware does. Note that fb_update_display() relies on
     * this happening to prevent it from performing out-of-range
     * accesses on redraw.
     */
    config->xres = MIN(config->xres, XRES_MAX);
    config->xres_virtual = MIN(config->xres_virtual, XRES_MAX);
    config->yres = MIN(config->yres, YRES_MAX);
    config->yres_virtual = MIN(config->yres_virtual, YRES_MAX);

    /*
     * These are not minima: a 40x40 framebuffer will be accepted.
     * They're only used as defaults if the guest asks for zero size.
     */
    if (config->xres == 0) {
        config->xres = XRES_SMALL;
    }
    if (config->yres == 0) {
        config->yres = YRES_SMALL;
    }
    if (config->xres_virtual == 0) {
        config->xres_virtual = config->xres;
    }
    if (config->yres_virtual == 0) {
        config->yres_virtual = config->yres;
    }

    if (fb_use_offsets(config)) {
        /* Clip the offsets so the viewport is within the physical screen */
        config->xoffset = MIN(config->xoffset,
                              config->xres_virtual - config->xres);
        config->yoffset = MIN(config->yoffset,
                              config->yres_virtual - config->yres);
    }
}

void bcm2835_fb_reconfigure(BCM2835FBState *s, BCM2835FBConfig *newconfig)
{
    /*
     * The generation is a seqlock: odd while the config is being written,
     * even again (incremented once more) once the new one is visible, so a
     * reader on another thread either sees the old config with the old
     * generation or retries -- never a torn config under a stable number.
     */
    bool fresh = newconfig->base != s->config.base
        || newconfig->xres_virtual != s->config.xres_virtual
        || newconfig->yres_virtual != s->config.yres_virtual
        || newconfig->bpp != s->config.bpp;

    s->lock = true;

    qatomic_inc(&s->generation);         /* odd: write in flight */
    smp_wmb();
    s->config = *newconfig;
    smp_wmb();
    qatomic_inc(&s->generation);         /* even: committed */

    if (fresh) {
        /*
         * A real firmware hands out a cleared framebuffer.  Without this
         * the window decodes whatever was in guest RAM between the OS
         * programming a mode and painting it -- boot starts with a screen
         * of garbage.  A pure pan reuses the allocation and must keep it.
         */
        uint32_t len = bcm2835_fb_get_size(&s->config);
        void *zeros = g_malloc0(len);

        address_space_rw(&s->dma_as, s->config.base, MEMTXATTRS_UNSPECIFIED,
                         zeros, len, true);
        g_free(zeros);
    }

    s->invalidate = true;
    qemu_console_resize(s->con, s->config.xres, s->config.yres);
    s->lock = false;
}

uint32_t bcm2835_fb_get_config(BCM2835FBState *s, BCM2835FBConfig *out)
{
    uint32_t gen;

    /*
     * The read half, as the vchiq cursor twin does it: atomic loads,
     * barriers around the copy, and a loop that goes around again.
     * `continue` in a do-while jumps to the condition, so the shape
     * this replaced could return having copied nothing at all -- a
     * reader that arrived between a writer's two increments took the
     * odd generation straight past the test and handed the caller an
     * uninitialised config.
     */
    for (;;) {
        gen = qatomic_read(&s->generation);
        if (gen & 1) {
            continue;                    /* write in flight */
        }
        smp_rmb();
        *out = s->config;
        smp_rmb();
        if (qatomic_read(&s->generation) == gen) {
            return gen;
        }
    }
}

static void bcm2835_fb_mbox_push(BCM2835FBState *s, uint32_t value)
{
    uint32_t pitch;
    uint32_t size;
    BCM2835FBConfig newconf;

    value &= ~0xf;

    newconf.xres = ldl_le_phys(&s->dma_as, value);
    newconf.yres = ldl_le_phys(&s->dma_as, value + 4);
    newconf.xres_virtual = ldl_le_phys(&s->dma_as, value + 8);
    newconf.yres_virtual = ldl_le_phys(&s->dma_as, value + 12);
    newconf.bpp = ldl_le_phys(&s->dma_as, value + 20);
    newconf.xoffset = ldl_le_phys(&s->dma_as, value + 24);
    newconf.yoffset = ldl_le_phys(&s->dma_as, value + 28);

    newconf.base = s->vcram_base + BCM2835_FB_OFFSET;

    /* Copy fields which we don't want to change from the existing config */
    newconf.pixo = s->config.pixo;
    newconf.alpha = s->config.alpha;

    bcm2835_fb_validate_config(&newconf);

    pitch = bcm2835_fb_get_pitch(&newconf);
    size = bcm2835_fb_get_size(&newconf);

    stl_le_phys(&s->dma_as, value + 16, pitch);
    stl_le_phys(&s->dma_as, value + 32, newconf.base);
    stl_le_phys(&s->dma_as, value + 36, size);

    bcm2835_fb_reconfigure(s, &newconf);
}

/*
 * Debug: force a mode of any depth and size, then fill the buffer with a
 * pattern whose bytes are a pure function of their offset, and (for the
 * indexed depths) a palette ramp at the VideoCore RAM base.  The window's
 * decoders can then be checked against the pattern's expected image for
 * formats no guest OS programs -- tools/synthfb-test.py does the arithmetic.
 *
 * Buffer byte i = (i + (i >> 8)) & 0xff; palette entry p is
 * R=p, G=p*3&255, B=p*7&255, stored little-endian 0x00BBGGRR.
 */
void bcm2835_fb_synth_mode(BCM2835FBState *s, uint32_t bpp,
                           uint32_t xres, uint32_t yres)
{
    BCM2835FBConfig newconf;
    uint32_t pitch, len, i;
    uint8_t *buf;

    newconf = s->config;
    newconf.xres = xres;
    newconf.yres = yres;
    newconf.xres_virtual = xres;
    newconf.yres_virtual = yres;
    newconf.xoffset = 0;
    newconf.yoffset = 0;
    newconf.bpp = bpp;
    newconf.base = s->vcram_base + BCM2835_FB_OFFSET;
    newconf.pixo = 1;               /* RGB order, no swap in the decoder */
    bcm2835_fb_validate_config(&newconf);
    bcm2835_fb_reconfigure(s, &newconf);

    pitch = bcm2835_fb_get_pitch(&s->config);
    len = pitch * s->config.yres;
    buf = g_malloc(len);
    for (i = 0; i < len; i++) {
        buf[i] = (i + (i >> 8)) & 0xff;
    }
    address_space_rw(&s->dma_as, s->config.base, MEMTXATTRS_UNSPECIFIED,
                     buf, len, true);
    g_free(buf);

    if (bpp <= 8) {
        uint8_t pal[256 * 4];
        for (i = 0; i < 256; i++) {
            pal[i * 4 + 0] = i;
            pal[i * 4 + 1] = (i * 3) & 0xff;
            pal[i * 4 + 2] = (i * 7) & 0xff;
            pal[i * 4 + 3] = 0;
        }
        address_space_rw(&s->dma_as, s->vcram_base, MEMTXATTRS_UNSPECIFIED,
                         pal, sizeof(pal), true);
    }

    s->invalidate = true;
}

static uint64_t bcm2835_fb_read(void *opaque, hwaddr offset, unsigned size)
{
    BCM2835FBState *s = opaque;
    uint32_t res = 0;

    switch (offset) {
    case MBOX_AS_DATA:
        res = MBOX_CHAN_FB;
        s->pending = false;
        qemu_set_irq(s->mbox_irq, 0);
        break;

    case MBOX_AS_PENDING:
        res = s->pending;
        break;

    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %"HWADDR_PRIx"\n",
                      __func__, offset);
        return 0;
    }

    return res;
}

static void bcm2835_fb_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    BCM2835FBState *s = opaque;

    switch (offset) {
    case MBOX_AS_DATA:
        /* bcm2835_mbox should check our pending status before pushing */
        assert(!s->pending);
        s->pending = true;
        bcm2835_fb_mbox_push(s, value);
        qemu_set_irq(s->mbox_irq, 1);
        break;

    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: Bad offset %"HWADDR_PRIx"\n",
                      __func__, offset);
        return;
    }
}

static const MemoryRegionOps bcm2835_fb_ops = {
    .read = bcm2835_fb_read,
    .write = bcm2835_fb_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static int bcm2835_fb_pre_load(void *opaque)
{
    /*
     * The fields load one at a time straight into config, and the UI
     * thread reads config on the other side throughout.  Odd from the
     * first field to post_load, so a reader retries through the whole
     * load instead of accepting a half-loaded config under a number
     * that never moved.
     */
    BCM2835FBState *s = opaque;

    qatomic_inc(&s->generation);       /* odd: load in flight */

    return 0;
}

static int bcm2835_fb_post_load(void *opaque, int version_id)
{
    /*
     * The generation counter is not part of the snapshot: it exists only to
     * tell the display backend that the config it cached is stale. Move it
     * here so a loaded state forces a re-read.
     *
     * The cached console mapping (fbsection) is not migrated either; it is
     * rebuilt on the next update only when invalidate is set.  A session
     * that had refreshed its console once saved invalidate=false, and the
     * restored process then walked a zeroed section -- a segfault on the
     * first screendump or console refresh after loadvm.
     */
    BCM2835FBState *s = opaque;

    qatomic_inc(&s->generation);       /* even again: the load is
                                        * committed, and it moved, so
                                        * every cached config is stale */
    s->invalidate = true;
    /*
     * A restored machine never passes through bcm2835_fb_reconfigure, so
     * the console would keep its placeholder surface and the first
     * screendump or refresh would draw into it (draw_line saw dst=
     * 0x448fc000, unmapped).  Size it to the restored mode here.
     */
    if (s->config.xres && s->config.yres) {
        qemu_console_resize(s->con, s->config.xres, s->config.yres);
    }
    return 0;
}

static const VMStateDescription vmstate_bcm2835_fb = {
    .name = TYPE_BCM2835_FB,
    .version_id = 1,
    .minimum_version_id = 1,
    .pre_load = bcm2835_fb_pre_load,
    .post_load = bcm2835_fb_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_BOOL(lock, BCM2835FBState),
        VMSTATE_BOOL(invalidate, BCM2835FBState),
        VMSTATE_BOOL(pending, BCM2835FBState),
        VMSTATE_UINT32(config.xres, BCM2835FBState),
        VMSTATE_UINT32(config.yres, BCM2835FBState),
        VMSTATE_UINT32(config.xres_virtual, BCM2835FBState),
        VMSTATE_UINT32(config.yres_virtual, BCM2835FBState),
        VMSTATE_UINT32(config.xoffset, BCM2835FBState),
        VMSTATE_UINT32(config.yoffset, BCM2835FBState),
        VMSTATE_UINT32(config.bpp, BCM2835FBState),
        VMSTATE_UINT32(config.base, BCM2835FBState),
        VMSTATE_UNUSED(8), /* Was pitch and size */
        VMSTATE_UINT32(config.pixo, BCM2835FBState),
        VMSTATE_UINT32(config.alpha, BCM2835FBState),
        VMSTATE_END_OF_LIST()
    }
};

static const GraphicHwOps vgafb_ops = {
    .invalidate  = fb_invalidate_display,
    .gfx_update  = fb_update_display,
};

static void bcm2835_fb_init(Object *obj)
{
    BCM2835FBState *s = BCM2835_FB(obj);

    memory_region_init_io(&s->iomem, obj, &bcm2835_fb_ops, s, TYPE_BCM2835_FB,
                          0x10);
    sysbus_init_mmio(SYS_BUS_DEVICE(s), &s->iomem);
    sysbus_init_irq(SYS_BUS_DEVICE(s), &s->mbox_irq);
}

static void bcm2835_fb_reset(DeviceState *dev)
{
    BCM2835FBState *s = BCM2835_FB(dev);

    s->pending = false;

    /* A reset is a writer like any other, and the UI thread renders
     * through resets: the protocol applies, not just the arithmetic. */
    qatomic_inc(&s->generation);      /* odd: write in flight */
    smp_wmb();
    s->config = s->initial_config;
    smp_wmb();
    qatomic_inc(&s->generation);      /* even: committed */

    s->invalidate = true;
    s->lock = false;
}

static void bcm2835_fb_realize(DeviceState *dev, Error **errp)
{
    BCM2835FBState *s = BCM2835_FB(dev);
    Object *obj;

    if (s->vcram_base == 0) {
        error_setg(errp, "%s: required vcram-base property not set", __func__);
        return;
    }

    obj = object_property_get_link(OBJECT(dev), "dma-mr", &error_abort);

    /* Fill in the parts of initial_config that are not set by QOM properties */
    s->initial_config.xres_virtual = s->initial_config.xres;
    s->initial_config.yres_virtual = s->initial_config.yres;
    s->initial_config.xoffset = 0;
    s->initial_config.yoffset = 0;
    s->initial_config.base = s->vcram_base + BCM2835_FB_OFFSET;

    s->dma_mr = MEMORY_REGION(obj);
    address_space_init(&s->dma_as, s->dma_mr, TYPE_BCM2835_FB "-memory");

    bcm2835_fb_reset(dev);

#ifdef CONFIG_LINUX
    if (g_strcmp0(getenv("PI4_LINUX_CURSOR"), "1") == 0) {
        s->overlay = g_new0(Pi4Overlay, 1);
    }
#endif
    s->con = qemu_graphic_console_create(dev, 0, &vgafb_ops, s);
    qemu_console_resize(s->con, s->config.xres, s->config.yres);
}

static const Property bcm2835_fb_props[] = {
    DEFINE_PROP_UINT32("vcram-base", BCM2835FBState, vcram_base, 0),/*required*/
    DEFINE_PROP_UINT32("vcram-size", BCM2835FBState, vcram_size,
                       DEFAULT_VCRAM_SIZE),
    DEFINE_PROP_UINT32("xres", BCM2835FBState, initial_config.xres, 640),
    DEFINE_PROP_UINT32("yres", BCM2835FBState, initial_config.yres, 480),
    DEFINE_PROP_UINT32("bpp", BCM2835FBState, initial_config.bpp, 16),
    DEFINE_PROP_BOOL("reverse-pixel-order", BCM2835FBState,
                     reverse_pixel_order, false),
    DEFINE_PROP_UINT32("pixo", BCM2835FBState,
                       initial_config.pixo, 1), /* 1=RGB, 0=BGR */
    DEFINE_PROP_UINT32("alpha", BCM2835FBState,
                       initial_config.alpha, 2), /* alpha ignored */
};

static int bcm2835_synthfb_impl(int bpp, int xres, int yres)
{
    Object *obj = object_resolve_path_type("", TYPE_BCM2835_FB, NULL);

    if (!obj) {
        return 0;
    }
    bcm2835_fb_synth_mode(BCM2835_FB(obj), bpp, xres, yres);
    return 1;
}

/* The xres/yres properties describe power-on defaults. For absolute
 * pointer coordinates read all three live values in one BQL operation. */
static char *bcm2835_active_mode(Object *obj, Error **errp)
{
    BCM2835FBState *s = BCM2835_FB(obj);

    return g_strdup_printf("%ux%ux%u", s->config.xres, s->config.yres,
                           s->config.bpp);
}

static void bcm2835_fb_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    /* the monitor's synthfb command reaches the device through this
     * registration: nothing link-time, which the archives reorder */
    hmp_register_synthfb(bcm2835_synthfb_impl);
    device_class_set_props(dc, bcm2835_fb_props);
    object_class_property_add_str(klass, "active-mode", bcm2835_active_mode, NULL);
    dc->realize = bcm2835_fb_realize;
    device_class_set_legacy_reset(dc, bcm2835_fb_reset);
    dc->vmsd = &vmstate_bcm2835_fb;
}

static const TypeInfo bcm2835_fb_info = {
    .name          = TYPE_BCM2835_FB,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(BCM2835FBState),
    .class_init    = bcm2835_fb_class_init,
    .instance_init = bcm2835_fb_init,
#ifdef CONFIG_LINUX
    .instance_finalize = bcm2835_fb_finalize,
#endif
};

static void bcm2835_fb_register_types(void)
{
    type_register_static(&bcm2835_fb_info);
}

type_init(bcm2835_fb_register_types)
