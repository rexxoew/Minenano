#include "fbdev.h"

#include <linux/fb.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static uint32_t channel(uint8_t value, unsigned length, unsigned offset) {
    if (!length || length > 8 || offset + length > 32) return 0;
    const uint32_t max_value = (1u << length) - 1u;
    return ((uint32_t)value * max_value / 255u) << offset;
}

int fbdev_open(Fbdev *fb, const char *path) {
    struct fb_fix_screeninfo fixed;
    struct fb_var_screeninfo variable;
    memset(fb, 0, sizeof(*fb));
    fb->fd = -1;

    fb->fd = open(path, O_RDWR | O_CLOEXEC);
    if (fb->fd < 0) return -1;
    if (ioctl(fb->fd, FBIOGET_FSCREENINFO, &fixed) < 0 ||
        ioctl(fb->fd, FBIOGET_VSCREENINFO, &variable) < 0) {
        fbdev_close(fb);
        return -1;
    }
    if (variable.xres == 0 || variable.yres == 0 ||
        (variable.bits_per_pixel != 16 && variable.bits_per_pixel != 24 &&
         variable.bits_per_pixel != 32) || fixed.line_length == 0 ||
        fixed.smem_len == 0) {
        fbdev_close(fb);
        return -1;
    }
    const uint64_t pixel_bytes = variable.bits_per_pixel / 8;
    const uint64_t row_end = ((uint64_t)variable.yoffset + variable.yres) *
                             fixed.line_length;
    const uint64_t horizontal_end = ((uint64_t)variable.xoffset +
                                     variable.xres) * pixel_bytes;
    if (horizontal_end > fixed.line_length || row_end > fixed.smem_len) {
        fbdev_close(fb);
        return -1;
    }

    fb->width = (int)variable.xres;
    fb->height = (int)variable.yres;
    fb->bits_per_pixel = (int)variable.bits_per_pixel;
    fb->line_length = (int)fixed.line_length;
    fb->xoffset = (int)variable.xoffset;
    fb->yoffset = (int)variable.yoffset;
    fb->red_offset = variable.red.offset;
    fb->red_length = variable.red.length;
    fb->green_offset = variable.green.offset;
    fb->green_length = variable.green.length;
    fb->blue_offset = variable.blue.offset;
    fb->blue_length = variable.blue.length;
    fb->transp_offset = variable.transp.offset;
    fb->transp_length = variable.transp.length;
    fb->mapped_length = fixed.smem_len;

    fb->mapped = mmap(NULL, fb->mapped_length, PROT_READ | PROT_WRITE,
                      MAP_SHARED, fb->fd, 0);
    if (fb->mapped == MAP_FAILED) {
        fb->mapped = NULL;
        fbdev_close(fb);
        return -1;
    }
    fb->pixels = (uint32_t *)calloc((size_t)fb->width * fb->height,
                                    sizeof(uint32_t));
    if (!fb->pixels) {
        fbdev_close(fb);
        return -1;
    }
    return 0;
}

void fbdev_present(Fbdev *fb) {
    const int bytes_per_pixel = fb->bits_per_pixel / 8;
    const size_t pitch = (size_t)fb->line_length;

    /* Fast path for standard 16-bit RGB565 (RG Nano default) */
    if (fb->bits_per_pixel == 16 && fb->red_offset == 11 && fb->red_length == 5 &&
        fb->green_offset == 5 && fb->green_length == 6 &&
        fb->blue_offset == 0 && fb->blue_length == 5) {
        for (int y = 0; y < fb->height; ++y) {
            const size_t row = ((size_t)(y + fb->yoffset) * pitch) +
                               (size_t)fb->xoffset * 2;
            uint16_t *dest = (uint16_t *)(fb->mapped + row);
            const uint32_t *src = &fb->pixels[(size_t)y * fb->width];
            for (int x = 0; x < fb->width; ++x) {
                const uint32_t rgb = src[x];
                dest[x] = (uint16_t)((((rgb >> 16) & 0xf8) << 8) |
                                     (((rgb >> 8) & 0xfc) << 3) |
                                     ((rgb & 0xf8) >> 3));
            }
        }
        return;
    }

    /* Fast path for 32-bit XRGB8888 */
    if (fb->bits_per_pixel == 32 && fb->red_offset == 16 && fb->red_length == 8 &&
        fb->green_offset == 8 && fb->green_length == 8 &&
        fb->blue_offset == 0 && fb->blue_length == 8) {
        for (int y = 0; y < fb->height; ++y) {
            const size_t row = ((size_t)(y + fb->yoffset) * pitch) +
                               (size_t)fb->xoffset * 4;
            uint32_t *dest = (uint32_t *)(fb->mapped + row);
            const uint32_t *src = &fb->pixels[(size_t)y * fb->width];
            memcpy(dest, src, (size_t)fb->width * sizeof(uint32_t));
        }
        return;
    }

    /* Robust fallback for arbitrary bitfield configurations */
    for (int y = 0; y < fb->height; ++y) {
        const size_t row = ((size_t)(y + fb->yoffset) * pitch) +
                           (size_t)fb->xoffset * bytes_per_pixel;
        for (int x = 0; x < fb->width; ++x) {
            const uint32_t rgb = fb->pixels[(size_t)y * fb->width + x];
            uint32_t value = channel((uint8_t)(rgb >> 16), fb->red_length,
                                     fb->red_offset) |
                             channel((uint8_t)(rgb >> 8), fb->green_length,
                                     fb->green_offset) |
                             channel((uint8_t)rgb, fb->blue_length,
                                     fb->blue_offset);
            if (fb->transp_length && fb->transp_length <= 8 &&
                fb->transp_offset <= 24)
                value |= ((1u << fb->transp_length) - 1u) << fb->transp_offset;
            unsigned char *pixel = fb->mapped + row + (size_t)x * bytes_per_pixel;
            for (int byte = 0; byte < bytes_per_pixel; ++byte)
                pixel[byte] = (unsigned char)(value >> (8 * byte));
        }
    }
}

void fbdev_close(Fbdev *fb) {
    free(fb->pixels);
    fb->pixels = NULL;
    if (fb->mapped) munmap(fb->mapped, fb->mapped_length);
    fb->mapped = NULL;
    if (fb->fd >= 0) close(fb->fd);
    fb->fd = -1;
}
