// sixel.c (part of mintty)
// originally written by kmiya@cluti
// (https://github.com/saitoha/sixel/blob/master/fromsixel.c) Licensed under the
// terms of the GNU General Public License v3 or later.

#if !defined(SIXEL_C)
#define SIXEL_C

#include "cbase.h"

#include "st.h"
#include "sixel.h"

#if defined(__INCLUDE_LEVEL__) && (__INCLUDE_LEVEL__ == 0)
#define TESTING_sixel 1
#elif !defined(TESTING_sixel)
#define TESTING_sixel 0
#endif

static uint32 hls2rgb(uint32 hue, uint32 lum, uint32 sat);

#define SIXEL_RGB(r, g, b)                                                   \
    ((255u << 24) + (((uint32)r) << 16) + (((uint32)g) << 8) +  ((uint32)b))
#define SIXEL_PALVAL(n, a, m)                                                \
    (((n)*(a) + ((m) / 2)) / (m))
#define SIXEL_XRGB(r, g, b)                                                  \
    SIXEL_RGB(SIXEL_PALVAL(r, 255, 100),                                     \
              SIXEL_PALVAL(g, 255, 100),                                     \
              SIXEL_PALVAL(b, 255, 100))

static uint32 sixel_default_color_table[] = {
    SIXEL_XRGB(0, 0, 0),     //  0 Black
    SIXEL_XRGB(20, 20, 80),  //  1 Blue
    SIXEL_XRGB(80, 13, 13),  //  2 Red
    SIXEL_XRGB(20, 80, 20),  //  3 Green
    SIXEL_XRGB(80, 20, 80),  //  4 Magenta
    SIXEL_XRGB(20, 80, 80),  //  5 Cyan
    SIXEL_XRGB(80, 80, 20),  //  6 Yellow
    SIXEL_XRGB(53, 53, 53),  //  7 Gray 50%
    SIXEL_XRGB(26, 26, 26),  //  8 Gray 25%
    SIXEL_XRGB(33, 33, 60),  //  9 Blue*
    SIXEL_XRGB(60, 26, 26),  // 10 Red*
    SIXEL_XRGB(33, 60, 33),  // 11 Green*
    SIXEL_XRGB(60, 33, 60),  // 12 Magenta*
    SIXEL_XRGB(33, 60, 60),  // 13 Cyan*
    SIXEL_XRGB(60, 60, 33),  // 14 Yellow*
    SIXEL_XRGB(80, 80, 80),  // 15 Gray 75%
};

static void
sixel_image_free(ImageList *image) {
    if (image->pixmap) {
        XFreePixmap(x_window.display, image->pixmap);
    }
    if (image->clipmask) {
        XFreePixmap(x_window.display, image->clipmask);
    }
    if (image->pixels) {
        int64 pixels_size = image->width*image->height*SIZEOF(*image->pixels);
        free2(image->pixels, pixels_size);
    }
    free2(image, SIZEOF(*image));
    return;
}

static void
sixel_image_delete(ImageList *image) {
    if (image->prev) {
        image->prev->next = image->next;
    } else {
        term.images = image->next;
    }
    if (image->next) {
        image->next->prev = image->prev;
    }
    sixel_image_free(image);
    return;
}

static void
sixel_image_default_pallete(SixelImage *sixel_image) {
    int32 n = 1;

    /* palette initialization */
    for (int32 i = 1; i < 17; i += 1) {
        sixel_image->palette[i] = sixel_default_color_table[i - 1];
    }
    n = 17;

    /* colors 17-232 are a 6x6x6 color cube */
    for (int32 r = 0; r < 6; r += 1) {
        for (int32 g = 0; g < 6; g += 1) {
            for (int32 b = 0; b < 6; b += 1) {
                sixel_image->palette[n] = SIXEL_RGB(r*51, g*51, b*51);
                n += 1;
            }
        }
    }

    /* colors 233-256 are a grayscale ramp */
    for (int32 i = 0; i < 24; i += 1) {
        sixel_image->palette[n] = SIXEL_RGB(i*11, i*11, i*11);
        n += 1;
    }

    return;
}

static int32
sixel_image_init(SixelImage *sixel_image,
                 int32 width, int32 height,
                 int32 fg_color, int32 bg_color,
                 bool use_private_register) {
    int64 size;

    size = width*height*SIZEOF(*(sixel_image->data));
    sixel_image->width = width;
    sixel_image->height = height;
    sixel_image->data = malloc2(size);
    sixel_image->ncolors = 2;
    sixel_image->use_private_register = use_private_register;

    if (sixel_image->data == NULL) {
        return -1;
    }
    memset64(sixel_image->data, 0, size);

    sixel_image->palette[0] = (uint32)bg_color;

    if (sixel_image->use_private_register) {
        sixel_image->palette[1] = (uint32)fg_color;
    }

    sixel_image->palette_modified = false;

    return 0;
}

static int32
sixel_image_buffer_resize(SixelImage *sixel_image, int32 width, int32 height) {
    int32 status = (-1);
    int64 size;
    uint16 *alt_buffer;
    int32 min_height;
    int64 old_size;

    size = width*height*SIZEOF(uint16);
    alt_buffer = malloc2(size);
    if (alt_buffer == NULL) {
        old_size = sixel_image->width*sixel_image->height*SIZEOF(uint16);
        free2(sixel_image->data, old_size);
        sixel_image->data = NULL;
        status = (-1);
        goto end;
    }

    if (height > sixel_image->height) {
        min_height = sixel_image->height;
    } else {
        min_height = height;
    }

    if (width > sixel_image->width) { /* if width is extended */
        for (int32 n = 0; n < min_height; n += 1) {
            /* copy from source sixel_image */
            memcpy64(alt_buffer + width*n,
                     sixel_image->data + sixel_image->width*n,
                     sixel_image->width*SIZEOF(uint16));
            /* fill extended area with background color */
            memset64(alt_buffer + width*n + sixel_image->width, 0,
                     (width - sixel_image->width)*SIZEOF(uint16));
        }
    } else {
        for (int32 n = 0; n < min_height; n += 1) {
            /* copy from source sixel_image */
            memcpy64(alt_buffer + width*n,
                     sixel_image->data + sixel_image->width*n,
                     width*SIZEOF(uint16));
        }
    }

    if (height > sixel_image->height) { /* if height is extended */
        /* fill extended area with background color */
        memset64(alt_buffer + width*sixel_image->height, 0,
                 (width*(height - sixel_image->height))*SIZEOF(uint16));
    }

    old_size = sixel_image->width*sixel_image->height*SIZEOF(uint16);
    free2(sixel_image->data, old_size);

    sixel_image->data = alt_buffer;
    sixel_image->width = width;
    sixel_image->height = height;

    status = (0);

end:
    return status;
}

static void
sixel_image_deinit(SixelImage *image) {
    if (image->data) {
        int64 size = image->width*image->height*SIZEOF(*(image->data));
        free2(image->data, size);
    }
    image->data = NULL;
    return;
}

static int32
sixel_parser_init(SixelState *sixel_state, bool transparent,
                  uint32 fg_color, uint32 bg_color,
                  bool use_private_register,
                  int32 cell_width, int32 cell_height) {
    int32 status;

    sixel_state->state = PARSE_STATE_DECSIXEL;
    sixel_state->pos_x = 0;
    sixel_state->pos_y = 0;
    sixel_state->max_x = 0;
    sixel_state->max_y = 0;
    sixel_state->attributed_pan = 2;
    sixel_state->attributed_pad = 1;
    sixel_state->attributed_ph = 0;
    sixel_state->attributed_pv = 0;
    sixel_state->transparent = transparent;
    sixel_state->repeat_count = 1;
    sixel_state->color_index = 16;
    sixel_state->grid_width = cell_width;
    sixel_state->grid_height = cell_height;
    sixel_state->nparams = 0;
    sixel_state->param = 0;

    /* buffer initialization */
    if (transparent) {
        bg_color = 0;
    }
    status = sixel_image_init(&sixel_state->image,
                              1, 1,
                              (int32)fg_color, (int32)bg_color,
                              use_private_register);

    return status;
}

static int32
sixel_parser_finalize(SixelState *sixel_state, ImageList **new_images,
                      int32 cx, int32 cy, int32 cw, int32 ch) {
    SixelImage *sixel_image = &sixel_state->image;
    int32 w;
    int32 h;
    int32 cols;
    int32 nimages;
    int32 y = 0;
    ImageList *tail;

    if (!sixel_image->data) {
        return -1;
    }

    sixel_state->max_x += 1;
    if (sixel_state->max_x < sixel_state->attributed_ph) {
        sixel_state->max_x = sixel_state->attributed_ph;
    }

    sixel_state->max_y += 1;
    if (sixel_state->max_y < sixel_state->attributed_pv) {
        sixel_state->max_y = sixel_state->attributed_pv;
    }

    if (sixel_image->use_private_register && sixel_image->ncolors > 2
        && !sixel_image->palette_modified) {
        sixel_image_default_pallete(sixel_image);
    }

    w = MIN(sixel_state->max_x, sixel_image->width);
    h = MIN(sixel_state->max_y, sixel_image->height);

    if ((nimages = (h + ch - 1) / ch) <= 0) {
        return -1;
    }

    cols = (w + cw - 1) / cw;

    *new_images = NULL;
    tail = NULL;
    for (int32 i = 0; i < nimages; i += 1) {
        ImageList *image = malloc2(SIZEOF(*image));
        int32 trans = 0;
        uint32 *dst;

        if (tail == NULL) {
            *new_images = tail = image;
            image->prev = image->next = NULL;
        } else {
            tail->next = image;
            image->prev = tail;
            image->next = NULL;
            tail = image;
        }

        image->x = cx;
        image->y = cy + i;
        image->cols = cols;
        image->width = w;
        image->height = MIN(h - ch*i, ch);
        image->pixels = malloc2(image->width*image->height
                                *SIZEOF(*image->pixels));
        image->pixmap = None;
        image->clipmask = None;
        image->cw = cw;
        image->ch = ch;

        dst = image->pixels;
        for (int32 j = 0; j < image->height && (y < h); j += 1) {
            uint16 *src = sixel_state->image.data + sixel_image->width*y;
            int32 x = 0;
            for (; x + 7 < w; x += 8) {
                dst[0] = sixel_state->image.palette[src[0]];
                dst[1] = sixel_state->image.palette[src[1]];
                dst[2] = sixel_state->image.palette[src[2]];
                dst[3] = sixel_state->image.palette[src[3]];
                dst[4] = sixel_state->image.palette[src[4]];
                dst[5] = sixel_state->image.palette[src[5]];
                dst[6] = sixel_state->image.palette[src[6]];
                dst[7] = sixel_state->image.palette[src[7]];
                if (!trans) {
                    if (dst[0] == 0
                        || dst[1] == 0
                        || dst[2] == 0
                        || dst[3] == 0
                        || dst[4] == 0
                        || dst[5] == 0
                        || dst[6] == 0
                        || dst[7] == 0) {
                        trans = 1;
                    }
                }
                src += 8;
                dst += 8;
            }
            for (; x < w; x += 1) {
                uint32 color = sixel_state->image.palette[*src++];
                if (!trans && color == 0) {
                    trans = 1;
                }
                *dst = color;
                dst += 1;
            }
            y += 1;
        }
        image->transparent = (sixel_state->transparent && trans);
    }

    return nimages;
}

/* convert sixel data into indexed pixel bytes and palette data */
static int32
sixel_parser_parse(SixelState *sixel_state, uchar *p, int32 len) {
    SixelImage *sixel_image = &sixel_state->image;
    int32 n = 0;
    int32 sx;
    int32 sy;
    uchar *p0 = p;
    uchar *p2 = p + len;

    if (!sixel_image->data) {
        sixel_state->state = PARSE_STATE_ERROR;
    }

    while (p < p2) {
        switch (sixel_state->state) {
        case PARSE_STATE_ESC:
            goto end;

        case PARSE_STATE_DECSIXEL:
            switch (*p) {
            case '\x1b':
                sixel_state->state = PARSE_STATE_ESC;
                break;
            case '"':
                sixel_state->param = 0;
                sixel_state->nparams = 0;
                sixel_state->state = PARSE_STATE_DECGRA;
                p += 1;
                break;
            case '!':
                sixel_state->param = 0;
                sixel_state->nparams = 0;
                sixel_state->state = PARSE_STATE_DECGRI;
                p += 1;
                break;
            case '#':
                sixel_state->param = 0;
                sixel_state->nparams = 0;
                sixel_state->state = PARSE_STATE_DECGCI;
                p += 1;
                break;
            case '$':
                /* DECGCR Graphics Carriage Return */
                sixel_state->pos_x = 0;
                p += 1;
                break;
            case '-':
                /* DECGNL Graphics Next Line */
                sixel_state->pos_x = 0;
                if (sixel_state->pos_y < DECSIXEL_HEIGHT_MAX - 5 - 6) {
                    sixel_state->pos_y += 6;
                } else {
                    sixel_state->pos_y = DECSIXEL_HEIGHT_MAX + 1;
                }
                p += 1;
                break;
            default:
                if (*p >= '?' && *p <= '~') { /* sixel characters */
                    if ((sixel_image->width
                         < (sixel_state->pos_x + sixel_state->repeat_count)
                         && sixel_image->width < DECSIXEL_WIDTH_MAX)
                        || (sixel_image->height < (sixel_state->pos_y + 6)
                            && sixel_image->height < DECSIXEL_HEIGHT_MAX)) {
                        sx = sixel_image->width*2;
                        sy = sixel_image->height*2;

                        /* Fix infinite loop risk from integer overflow */
                        while ((sx < (sixel_state->pos_x
                                      + sixel_state->repeat_count)
                                && sx < DECSIXEL_WIDTH_MAX)
                               || (sy < (sixel_state->pos_y + 6)
                                   && sy < DECSIXEL_HEIGHT_MAX)) {
                            if (sx < (sixel_state->pos_x
                                      + sixel_state->repeat_count)
                                && sx < DECSIXEL_WIDTH_MAX) {
                                int64 next_sx = sx*2;
                                if (next_sx > DECSIXEL_WIDTH_MAX) {
                                    sx = DECSIXEL_WIDTH_MAX;
                                } else {
                                    sx = (int32)next_sx;
                                }
                            }
                            if (sy < (sixel_state->pos_y + 6)
                                && sy < DECSIXEL_HEIGHT_MAX) {
                                int64 next_sy = sy*2;
                                if (next_sy > DECSIXEL_HEIGHT_MAX) {
                                    sy = DECSIXEL_HEIGHT_MAX;
                                } else {
                                    sy = (int32)next_sy;
                                }
                            }
                        }

                        sx = MIN(sx, DECSIXEL_WIDTH_MAX);
                        sy = MIN(sy, DECSIXEL_HEIGHT_MAX);

                        if (sixel_image_buffer_resize(sixel_image, sx,
                                                      sy) < 0) {
                            error("Error in sixel_image_buffer_resize.\n");
                            sixel_state->state = PARSE_STATE_ERROR;
                            p += 1;
                            break;
                        }
                    }

                    if (sixel_state->color_index > sixel_image->ncolors) {
                        sixel_image->ncolors = sixel_state->color_index;
                    }

                    if (sixel_state->pos_x + sixel_state->repeat_count
                        > sixel_image->width) {
                        sixel_state->repeat_count = sixel_image->width
                                                    - sixel_state->pos_x;
                    }

                    if ((sixel_state->repeat_count > 0)
                        && (sixel_state->pos_y + 5 < sixel_image->height)) {
                        int32 bits = *p - '?';
                        if (bits != 0) {
                            uint16 *data =
                                sixel_image->data
                                + sixel_image->width*sixel_state->pos_y
                                + sixel_state->pos_x;
                            int32 width = sixel_image->width;
                            int32 color_index = sixel_state->color_index;
                            if (sixel_state->repeat_count <= 1) {
                                if (bits & 0x01) {
                                    *data = (uint16)color_index;
                                    n = 0;
                                }
                                data += width;
                                if (bits & 0x02) {
                                    *data = (uint16)color_index;
                                    n = 1;
                                }
                                data += width;
                                if (bits & 0x04) {
                                    *data = (uint16)color_index;
                                    n = 2;
                                }
                                data += width;
                                if (bits & 0x08) {
                                    *data = (uint16)color_index;
                                    n = 3;
                                }
                                data += width;
                                if (bits & 0x10) {
                                    *data = (uint16)color_index;
                                    n = 4;
                                }
                                if (bits & 0x20) {
                                    data[width] = (uint16)color_index;
                                    n = 5;
                                }
                                if (sixel_state->max_x < sixel_state->pos_x) {
                                    sixel_state->max_x = sixel_state->pos_x;
                                }
                            } else {
                                /* sixel_state->repeat_count > 1 */
                                for (int32 i = 0; bits;
                                     bits >>= 1, i += 1, data += width) {
                                    if (bits & 1) {
                                        data[0] = (uint16)color_index;
                                        data[1] = (uint16)color_index;
                                        for (int32 x_pos = 2;
                                             x_pos < sixel_state->repeat_count;
                                             x_pos += 1) {
                                            data[x_pos] = (uint16)color_index;
                                        }
                                        n = i;
                                    }
                                }
                                if (sixel_state->max_x
                                    < (sixel_state->pos_x
                                        + sixel_state->repeat_count - 1)) {
                                    sixel_state->max_x =
                                        sixel_state->pos_x
                                        + sixel_state->repeat_count - 1;
                                }
                            }
                            if (sixel_state->max_y < (sixel_state->pos_y + n)) {
                                sixel_state->max_y = sixel_state->pos_y + n;
                            }
                        }
                    }
                    if (sixel_state->repeat_count > 0) {
                        sixel_state->pos_x += sixel_state->repeat_count;
                    }
                    sixel_state->repeat_count = 1;
                }
                p += 1;
                break;
            }
            break;

        case PARSE_STATE_DECGRA:
            /* DECGRA Set Raster Attributes " Pan; Pad; Ph; Pv */
            if (*p >= '0' && *p <= '9') {
                sixel_state->param = sixel_state->param*10 + *p - '0';
                sixel_state->param = (uint32)MIN(sixel_state->param,
                                                 DECSIXEL_PARAMVALUE_MAX);
                p += 1;
            } else if (*p == ';') {
                if (sixel_state->nparams < DECSIXEL_PARAMS_MAX) {
                    sixel_state->params[sixel_state->nparams] =
                        sixel_state->param;
                    sixel_state->nparams += 1;
                }
                sixel_state->param = 0;
                p += 1;
            } else if (*p == '\x1b') {
                sixel_state->state = PARSE_STATE_ESC;
            } else {
                if (sixel_state->nparams < DECSIXEL_PARAMS_MAX) {
                    sixel_state->params[sixel_state->nparams] =
                        sixel_state->param;
                    sixel_state->nparams += 1;
                }
                if (sixel_state->nparams > 0) {
                    sixel_state->attributed_pad = sixel_state->params[0];
                }
                if (sixel_state->nparams > 1) {
                    sixel_state->attributed_pan = sixel_state->params[1];
                }
                if (sixel_state->nparams > 2 && sixel_state->params[2] > 0) {
                    sixel_state->attributed_ph = (int32)sixel_state->params[2];
                }
                if (sixel_state->nparams > 3 && sixel_state->params[3] > 0) {
                    sixel_state->attributed_pv = (int32)sixel_state->params[3];
                }

                if (DEBUGGING) {
                    error("SIXEL: Finalized Raster Attrs:\n");
                    error("Pad=%u, Pan=%u, Ph=%d, Pv=%d\n",
                          sixel_state->attributed_pad,
                          sixel_state->attributed_pan,
                          sixel_state->attributed_ph,
                          sixel_state->attributed_pv);
                }

                if (sixel_state->attributed_pan <= 0) {
                    sixel_state->attributed_pan = 1;
                }
                if (sixel_state->attributed_pad <= 0) {
                    sixel_state->attributed_pad = 1;
                }

                if (sixel_image->width < sixel_state->attributed_ph
                    || sixel_image->height < sixel_state->attributed_pv) {
                    sx = MAX(sixel_image->width, sixel_state->attributed_ph);
                    sy = MAX(sixel_image->height, sixel_state->attributed_pv);

                    /* the height of the sixel_image buffer must be divisible
                     * by 6
                     * to avoid unnecessary resizing of the sixel_image
                      * buffer when
                     * parsing the last sixel line */
                    sy = (sy + 5) / 6*6;

                    sx = MIN(sx, DECSIXEL_WIDTH_MAX);
                    sy = MIN(sy, DECSIXEL_HEIGHT_MAX);

                    if (sixel_image_buffer_resize(sixel_image, sx, sy) < 0) {
                        error("Error in sixel_image_buffer_resize.\n");
                        sixel_state->state = PARSE_STATE_ERROR;
                        break;
                    }
                }
                sixel_state->state = PARSE_STATE_DECSIXEL;
                sixel_state->param = 0;
                sixel_state->nparams = 0;
            }
            break;

        case PARSE_STATE_DECGRI:
            /* DECGRI Graphics Repeat Introducer ! Pn Ch */
            if (*p >= '0' && *p <= '9') {
                sixel_state->param = sixel_state->param*10 + *p - '0';
                sixel_state->param = (uint32)MIN(sixel_state->param,
                                                 DECSIXEL_PARAMVALUE_MAX);
                p += 1;
            } else if (*p == '\x1b') {
                sixel_state->state = PARSE_STATE_ESC;
            } else {
                sixel_state->repeat_count = (int32)MAX(sixel_state->param, 1);
                sixel_state->state = PARSE_STATE_DECSIXEL;
                sixel_state->param = 0;
                sixel_state->nparams = 0;
            }
            break;

        case PARSE_STATE_DECGCI:
            /* DECGCI Graphics Color Introducer # Pc; Pu; Px; Py; Pz */
            if (*p >= '0' && *p <= '9') {
                sixel_state->param = sixel_state->param*10 + *p - '0';
                sixel_state->param = (uint32)MIN(sixel_state->param,
                                                 DECSIXEL_PARAMVALUE_MAX);
                p += 1;
            } else if (*p == ';') {
                if (sixel_state->nparams < DECSIXEL_PARAMS_MAX) {
                    sixel_state->params[sixel_state->nparams] =
                        sixel_state->param;
                    sixel_state->nparams += 1;
                }
                sixel_state->param = 0;
                p += 1;
            } else if (*p == '\x1b') {
                sixel_state->state = PARSE_STATE_ESC;
            } else {
                sixel_state->state = PARSE_STATE_DECSIXEL;
                if (sixel_state->nparams < DECSIXEL_PARAMS_MAX) {
                    sixel_state->params[sixel_state->nparams] =
                        sixel_state->param;
                    sixel_state->nparams += 1;
                }
                sixel_state->param = 0;

                if (sixel_state->nparams > 0) {
                    sixel_state->color_index = (int32)sixel_state->params[0];
                    if (sixel_state->color_index < 0) {
                        sixel_state->color_index = 0;
                    } else if (sixel_state->color_index
                               >= DECSIXEL_PALETTE_MAX) {
                        sixel_state->color_index = DECSIXEL_PALETTE_MAX - 1;
                    }
                    /* offset by 1 (background) */
                    sixel_state->color_index += 1;
                }

                if (sixel_state->nparams > 4) {
                    sixel_state->image.palette_modified = true;
                    if (sixel_state->params[1] == 1) {
                        /* HLS */
                        sixel_state->params[2] =
                            (uint32)MIN(sixel_state->params[2], 360);
                        sixel_state->params[3] =
                            (uint32)MIN(sixel_state->params[3], 100);
                        sixel_state->params[4] =
                            (uint32)MIN(sixel_state->params[4], 100);

                        if (DEBUGGING) {
                            fmt_fprintf(stderr,
                                    "SIXEL: Defined idx %d = HLS(%u,%u,%u)\n",
                                    sixel_state->color_index,
                                    sixel_state->params[2],
                                    sixel_state->params[3],
                                    sixel_state->params[4]);
                        }

                        sixel_image->palette[sixel_state->color_index] =
                            hls2rgb(sixel_state->params[2],
                                    sixel_state->params[3],
                                    sixel_state->params[4]);
                    } else if (sixel_state->params[1] == 2) {
                        /* RGB */
                        sixel_state->params[2] = MIN(sixel_state->params[2],
                                                     100u);
                        sixel_state->params[3] = MIN(sixel_state->params[3],
                                                     100u);
                        sixel_state->params[4] = MIN(sixel_state->params[4],
                                                     100u);

                        if (DEBUGGING) {
                            fmt_fprintf(stderr,
                                    "SIXEL: Defined idx %d = RGB(%u,%u,%u)\n",
                                    sixel_state->color_index,
                                    sixel_state->params[2],
                                    sixel_state->params[3],
                                    sixel_state->params[4]);
                        }

                        sixel_image->palette[sixel_state->color_index] =
                            SIXEL_XRGB(sixel_state->params[2],
                                       sixel_state->params[3],
                                       sixel_state->params[4]);
                    }
                }
            }
            break;

        case PARSE_STATE_ERROR:
            if (*p == '\x1b') {
                sixel_state->state = PARSE_STATE_ESC;
                goto end;
            }
            p += 1;
            break;

        default:
            p += 1;
            break;
        }
    }

end:
    return (int32)(p - p0);
}

static void
sixel_parser_deinit(SixelState *sixel_state) {
    if (sixel_state) {
        sixel_image_deinit(&sixel_state->image);
    }
    return;
}

static Pixmap
sixel_create_clipmask(uint32 *pixels, int32 width, int32 height) {
    char *clipdata;
    char *dst;
    int32 msb = (XBitmapBitOrder(x_window.display) == MSBFirst);
    uint32 *src = pixels;

    clipdata = dst = malloc2((width + 7) / 8*height);

    for (int32 y = 0; y < height; y += 1) {
        int32 n;

        for (int32 w = width; w > 0; w -= n) {
            char c = 0;
            n = MIN(w, 8);

            if (msb) {
                int32 b = 0x80;
                for (int32 i = 0; i < n; i += 1) {
                    uint32 pixel = *src;
                    src += 1;
                    if (pixel) {
                        c |= (char)b;
                    }
                    b >>= 1;
                }
            } else {
                int32 b = 0x01;
                for (int32 i = 0; i < n; i += 1) {
                    uint32 pixel = *src;
                    src += 1;
                    if (pixel) {
                        c |= (char)b;
                    }
                    b <<= 1;
                }
            }

            *dst = c;
            dst += 1;
        }
    }

    {
        Pixmap clipmask = XCreateBitmapFromData(x_window.display, x_window.win,
                                                clipdata,
                                                (uint32)width, (uint32)height);
        int64 clip_size = (width + 7) / 8*height;
        free2(clipdata, clip_size);
        return clipmask;
    }
}

static uint32
hls2rgb(uint32 hue, uint32 lum, uint32 sat) {
    double lv = lum / 100.0;
    double sv = sat / 100.0;
    double c;
    double x;
    double m;
    double c2;
    double r1;
    double g1;
    double b1;
    int32 r;
    int32 g;
    int32 b;
    int32 hs;

    hue = (hue + 240) % 360;
    if (sat == 0) {
        r = (int32)(lum*255 / 100);
        return SIXEL_RGB(r, r, r);
    }

    if ((c2 = ((2.0*lv) - 1.0)) < 0.0) {
        c2 = -c2;
    }

    if ((hs = (int32)(hue % 120) - 60) < 0) {
        hs = -hs;
    }
    c = (1.0 - c2)*sv;
    x = ((60 - hs) / 60.0)*c;
    m = lv - 0.5*c;

    switch (hue / 60) {
    case 0:
        r1 = c;
        g1 = x;
        b1 = 0.0;
        break;
    case 1:
        r1 = x;
        g1 = c;
        b1 = 0.0;
        break;
    case 2:
        r1 = 0.0;
        g1 = c;
        b1 = x;
        break;
    case 3:
        r1 = 0.0;
        g1 = x;
        b1 = c;
        break;
    case 4:
        r1 = x;
        g1 = 0.0;
        b1 = c;
        break;
    case 5:
        r1 = c;
        g1 = 0.0;
        b1 = x;
        break;
    default:
        return SIXEL_RGB(255, 255, 255);
    }

    r = (int32)((r1 + m)*255.0 + 0.5);
    g = (int32)((g1 + m)*255.0 + 0.5);
    b = (int32)((b1 + m)*255.0 + 0.5);

    if (r < 0) {
        r = 0;
    } else if (r > 255) {
        r = 255;
    }
    if (g < 0) {
        g = 0;
    } else if (g > 255) {
        g = 255;
    }
    if (b < 0) {
        b = 0;
    } else if (b > 255) {
        b = 255;
    }
    return SIXEL_RGB(r, g, b);
}

#if 0 == TESTING_sixel
static inline void
sixel_functions_sink(void) {
    (void)sixel_functions_sink;
    (void)sixel_image_free;
    (void)sixel_image_delete;
    (void)sixel_image_default_pallete;
    (void)sixel_image_init;
    (void)sixel_image_buffer_resize;
    (void)sixel_image_deinit;
    (void)sixel_parser_init;
    (void)sixel_parser_finalize;
    (void)sixel_parser_parse;
    (void)sixel_parser_deinit;
    (void)sixel_create_clipmask;
    (void)hls2rgb;
    return;
}
#endif
#if TESTING_sixel
#define CBASE_IMPLEMENT
#include "cbase.h"

#include "st.c"
#include "user.c"

int
main(void) {
    ASSERT_EQ(hls2rgb(  0,   0,   0), SIXEL_RGB(0,     0,   0));
    ASSERT_EQ(hls2rgb(  0, 100,   0), SIXEL_RGB(255, 255, 255));
    ASSERT_EQ(hls2rgb(120,  50, 100), SIXEL_RGB(255,   0,   0));
    ASSERT_EQ(hls2rgb(240,  50, 100), SIXEL_RGB(  0, 255,   0));
    ASSERT_EQ(hls2rgb(  0,  50, 100), SIXEL_RGB(  0,   0, 255));
    ASSERT_EQ(hls2rgb(180,  50, 100), SIXEL_RGB(255, 255,   0));
    ASSERT_EQ(hls2rgb(300,  50, 100), SIXEL_RGB(  0, 255, 255));
    ASSERT_EQ(hls2rgb( 60,  50, 100), SIXEL_RGB(255,   0, 255));
    ASSERT_EQ(hls2rgb(  0,  50,   0), SIXEL_RGB(127, 127, 127));
    ASSERT_EQ(hls2rgb(  0,   0, 100), SIXEL_RGB(0,     0,   0));
    ASSERT_EQ(hls2rgb(  0, 100, 100), SIXEL_RGB(255, 255, 255));

    {
        SixelImage img;
        int32 status;

        status = sixel_image_init(&img, 10, 10, 1, 0, 1);
        ASSERT_EQ(status, 0);
        ASSERT_EQ(img.width, 10);
        ASSERT_EQ(img.height, 10);
        ASSERT(img.use_private_register);
        ASSERT_EQ(img.palette[0], 0);
        ASSERT_EQ(img.palette[1], 1);

        sixel_image_default_pallete(&img);

        status = sixel_image_buffer_resize(&img, 20, 20);
        ASSERT_EQ(status, 0);
        ASSERT_EQ(img.width, 20);
        ASSERT_EQ(img.height, 20);

        sixel_image_deinit(&img);
        ASSERT_EQ((void *)img.data, NULL);
    }

    {
        SixelState state;
        int32 status;
        uchar buf[] = "\x1b";
        ImageList *new_images;
        int32 nimages;

        status = sixel_parser_init(&state, 0, 1, 0, 1, 10, 20);
        ASSERT_EQ(status, 0);
        ASSERT(state.state == PARSE_STATE_DECSIXEL);

        sixel_image_default_pallete(&state.image);

        sixel_parser_parse(&state, buf, 1);
        ASSERT(state.state == PARSE_STATE_ESC);

        new_images = NULL;
        nimages = sixel_parser_finalize(&state, &new_images, 0, 0, 10, 20);
        ASSERT_GT(nimages, -2);

        if (new_images) {
            sixel_image_delete(new_images);
        }

        sixel_parser_deinit(&state);
    }

    exit(EXIT_SUCCESS);
}

#endif /* TESTING_sixel */

#endif /* SIXEL_C */
