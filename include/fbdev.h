#ifndef MINENANO_FBDEV_H
#define MINENANO_FBDEV_H

#include <stdint.h>

typedef struct {
    int fd;
    int width;
    int height;
    int bits_per_pixel;
    int line_length;
    int xoffset;
    int yoffset;
    unsigned red_offset, red_length;
    unsigned green_offset, green_length;
    unsigned blue_offset, blue_length;
    unsigned transp_offset, transp_length;
    unsigned char *mapped;
    unsigned long mapped_length;
    uint32_t *pixels;
} Fbdev;

int fbdev_open(Fbdev *fb, const char *path);
void fbdev_present(Fbdev *fb);
void fbdev_close(Fbdev *fb);

#endif
