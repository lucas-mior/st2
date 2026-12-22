#define CBASE_IMPLEMENT
#include "cbase.h"

#include "arg.h"
#include "st.h"
#include "st.c"
#include "boxdraw.c"
#include "sixel.c"
#include "x.c"
#include "user.c"

#include <Imlib2.h>
#include "config.h"

static noreturn void usage(void);

static void (*handler[LASTEvent])(XEvent *) = {
    [KeyPress]         = handler_key_press,
    [ClientMessage]    = handler_client_message,
    [ConfigureNotify]  = handler_configure_notify,
    [VisibilityNotify] = handler_visibility,
    [UnmapNotify]      = handler_unmap,
    [Expose]           = handler_expose,
    [FocusIn]          = handler_focus,
    [FocusOut]         = handler_focus,
    [MotionNotify]     = handler_button_motion,
    [ButtonPress]      = handler_button_press,
    [ButtonRelease]    = handler_button_release,
    [SelectionClear]   = handler_selection_clear,
    [SelectionNotify]  = handler_selection_notify,
    [PropertyNotify]   = handler_prop_notify,
    [SelectionRequest] = handler_selection_request,
};

int32
main(int32 argc, char *argv[]) {
    x_window.left_offset = 0;
    x_window.top_offset = 0;
    x_window.is_fixed = False;
    x_set_cursor((int32)CONF_CURSOR_SHAPE);

    program = argv[0];
    if ((program_path = realpath(program, NULL)) == NULL) {
        error("Error getting realpath of program %s: %s.\n",
              program, strerror(errno));
        program_path = program;
    }

    ARGBEGIN {
    case 'a':
        CONF_ALLOW_ALT_SCREEN = 0;
        break;
    case 'A':
        CONF_ALPHA = strtod(EARGF(usage()), NULL);
        LIMIT(CONF_ALPHA, 0.0, 1.0);
        break;
    case 'c':
        opt_class = EARGF(usage());
        break;
    case 'e':
        if (argc > 0) {
            argc -= 1;
            argv += 1;
        }
        goto run;
    case 'f':
        opt_font = EARGF(usage());
        break;
    case 'g':
        x_window.geo_mask =
            XParseGeometry(EARGF(usage()),
                           &x_window.left_offset, &x_window.top_offset,
                           (uint32 *)&CONF_NCOLS, (uint32 *)&CONF_NROWS);
        break;
    case 'i':
        x_window.is_fixed = true;
        break;
    case 'o':
        opt_iofile = EARGF(usage());
        break;
    case 'r':
        opt_rawfile = EARGF(usage());
        break;
    case 'l':
        opt_line = EARGF(usage());
        break;
    case 'n':
        opt_name = EARGF(usage());
        break;
    case 't':
    case 'T':
        opt_title = EARGF(usage());
        break;
    case 'w':
        opt_embed = EARGF(usage());
        break;
    default:
        usage();
    }
    ARGEND;

run:
    if (argc > 0) { /* eat all remaining arguments */
        opt_cmd = argv;
    }

    if (!opt_title) {
        if (opt_line || !opt_cmd) {
            opt_title = "st";
        } else {
            opt_title = opt_cmd[0];
        }
    }

    setlocale(LC_CTYPE, "");
    XSetLocaleModifiers("");
    CONF_NCOLS = MAX(CONF_NCOLS, 1);
    CONF_NROWS = MAX(CONF_NROWS, 1);

    term_allocate();
    term_reset();

    {
        Window parent = 0;
        Window root;
        pid_t pid_this = getpid();
        XWindowAttributes attr;
        XVisualInfo visual;
        long pid_x11 = pid_this;

        if (!(x_window.display = XOpenDisplay(NULL))) {
            error("can't open display\n");
            exit(EXIT_FAILURE);
        }
        /* XSynchronize(x_window.display, 1); */
        x_window.screen = XDefaultScreen(x_window.display);

        root = XRootWindow(x_window.display, x_window.screen);
        if (opt_embed) {
            parent = (Window)strtol(opt_embed, NULL, 0);
        }
        if (!parent) {
            parent = root;
        }

        if (XMatchVisualInfo(x_window.display, x_window.screen, 32, TrueColor,
                             &visual) != 0) {
            x_window.visual = visual.visual;
            x_window.depth = visual.depth;
        } else {
            XGetWindowAttributes(x_window.display, parent, &attr);
            x_window.visual = attr.visual;
            x_window.depth = attr.depth;
        }

        if (!FcInit()) {
            error("could not init fontconfig.\n");
            exit(EXIT_FAILURE);
        }

        {
            FcPattern *defaults = FcPatternCreate();
            if (defaults == NULL) {
                error("could not create Xft defaults pattern\n");
                exit(EXIT_FAILURE);
            }
            /* Preserve existing display-specific rendering defaults. */
            XftDefaultSubstitute(x_window.display, x_window.screen, defaults);
            FcPatternDel(defaults, XFT_MAX_GLYPH_MEMORY);
            if (!FcPatternAddInteger(defaults, XFT_MAX_GLYPH_MEMORY,
                                     CONF_XFT_CACHE_SIZE)
                || !XftDefaultSet(x_window.display, defaults)) {
                FcPatternDestroy(defaults);
                error("could not configure Xft glyph cache\n");
                exit(EXIT_FAILURE);
            }
        }

        if (opt_font) {
            used_font = opt_font;
        } else {
            used_font = CONF_FONT;
        }
        x_load_fonts(used_font, 0);

        x_load_spare_fonts();

        x_window.color_map = XCreateColormap(x_window.display, parent,
                                             x_window.visual, None);
        x_load_colors();

        /* adjust fixed window geometry */
        term_window.w = 2*term_window.hborderpx + 2*CONF_BORDER_PIXELS
                        + CONF_NCOLS*term_window.cw;
        term_window.h = 2*term_window.vborderpx + 2*CONF_BORDER_PIXELS
                        + CONF_NROWS*term_window.ch;
        if (x_window.geo_mask & XNegative) {
            x_window.left_offset +=
                DisplayWidth(x_window.display, x_window.screen)
                - term_window.w - 2;
        }
        if (x_window.geo_mask & YNegative) {
            x_window.top_offset +=
                DisplayHeight(x_window.display, x_window.screen)
                - term_window.h - 2;
        }

        /* Events */
        x_window.attrs.background_pixel =
            draw_context.colors[CONF_COLOR_BG].pixel;
        x_window.attrs.border_pixel = draw_context.colors[CONF_COLOR_BG].pixel;
        x_window.attrs.bit_gravity = NorthWestGravity;
        x_window.attrs.event_mask = FocusChangeMask
                                    | KeyPressMask | KeyReleaseMask
                                    | ButtonPressMask | ButtonReleaseMask
                                    | ButtonMotionMask
                                    | ExposureMask
                                    | VisibilityChangeMask
                                    | StructureNotifyMask;
        x_window.attrs.colormap = x_window.color_map;

        {
            ulong cw_flags = CWBackPixel
                             | CWBorderPixel
                             | CWBitGravity
                             | CWEventMask
                             | CWColormap;
            x_window.win = XCreateWindow(x_window.display, parent,
                                         x_window.left_offset,
                                         x_window.top_offset,
                                         (uint32)term_window.w,
                                         (uint32)term_window.h,
                                         0, x_window.depth,
                                         InputOutput, x_window.visual,
                                         cw_flags,
                                         &x_window.attrs);
        }

        if (parent != root) {
            XReparentWindow(x_window.display, x_window.win, parent,
                            x_window.left_offset, x_window.top_offset);
        }

        {
            XGCValues xgc_values;
            memset64(&xgc_values, 0, SIZEOF(xgc_values));
            xgc_values.graphics_exposures = False;
            draw_context.graphics = XCreateGC(x_window.display, x_window.win,
                                              GCGraphicsExposures, &xgc_values);
        }
        x_window.drawable = XCreatePixmap(x_window.display, x_window.win,
                                          (uint32)term_window.w,
                                          (uint32)term_window.h,
                                          (uint32)x_window.depth);
        XSetForeground(x_window.display, draw_context.graphics,
                       draw_context.colors[CONF_COLOR_BG].pixel);
        XFillRectangle(x_window.display, x_window.drawable,
                       draw_context.graphics,
                       0, 0, (uint32)term_window.w, (uint32)term_window.h);

        x_window.font_spec_buf =
            malloc2(FONT_SPEC_BUF_SIZE*CONF_NCOLS*SIZEOF(XftGlyphFontSpec));

        x_window.xft_draw = XftDrawCreate(x_window.display, x_window.drawable,
                                          x_window.visual, x_window.color_map);

        /* input methods */
        if (!x_im_open(x_window.display)) {
            XRegisterIMInstantiateCallback(x_window.display, NULL, NULL, NULL,
                                           x_im_instantiate, NULL);
        }

        {
            /* white cursor, black outline */
            XColor xmouse_fg;
            XColor xmouse_bg;
            Cursor cursor =
                XCreateFontCursor(x_window.display, (uint32)CONF_MOUSE_SHAPE);
            XDefineCursor(x_window.display, x_window.win, cursor);

            if (XParseColor(x_window.display, x_window.color_map,
                            CONF_COLORS[CONF_MOUSE_COLOR_FG],
                            &xmouse_fg) == 0) {
                xmouse_fg.red = 0xffff;
                xmouse_fg.green = 0xffff;
                xmouse_fg.blue = 0xffff;
            }

            if (XParseColor(x_window.display, x_window.color_map,
                            CONF_COLORS[CONF_MOUSE_COLOR_BG],
                            &xmouse_bg) == 0) {
                xmouse_bg.red = 0x0000;
                xmouse_bg.green = 0x0000;
                xmouse_bg.blue = 0x0000;
            }

            XRecolorCursor(x_window.display, cursor, &xmouse_fg, &xmouse_bg);
        }

        x_window.xembed = XInternAtom(x_window.display, "_XEMBED", False);
        x_window.wm_delete_win = XInternAtom(x_window.display,
                                             "WM_DELETE_WINDOW", False);
        x_window.net_wm_name = XInternAtom(x_window.display,
                                           "_NET_WM_NAME", False);
        x_window.net_wm_iconname = XInternAtom(x_window.display,
                                               "_NET_WM_ICON_NAME", False);
        XSetWMProtocols(x_window.display, x_window.win, &x_window.wm_delete_win,
                        1);

        x_window.net_wm_pid = XInternAtom(x_window.display, "_NET_WM_PID",
                                          False);

        XChangeProperty(x_window.display, x_window.win, x_window.net_wm_pid,
                        XA_CARDINAL, 32, PropModeReplace,
                        (uchar *)&pid_x11, 1);

        term_window.mode = WIN_MODE_NUMLOCK;
        x_set_title(NULL);
        x_hints();
        XMapWindow(x_window.display, x_window.win);
        XSync(x_window.display, False);

        clock_gettime(CLOCK_MONOTONIC, &xsel.tclick1);
        clock_gettime(CLOCK_MONOTONIC, &xsel.tclick2);

        xsel.primary = NULL;
        xsel.clipboard = NULL;
        xsel.clipboard_len = 0;
        if ((xsel.xtarget = XInternAtom(x_window.display, "UTF8_STRING",
                                        0)) == None) {
            xsel.xtarget = XA_STRING;
        }
        xsel.clipboard_target = xsel.xtarget;

        boxdraw_xinit(x_window.display,
                      x_window.color_map, x_window.xft_draw, x_window.visual);
    }

    {
        char buffer[SIZEOF(int64)*8 + 1];
        SNPRINTF(buffer, "%llu", (ullong)x_window.win);
        setenv("WINDOWID", buffer, 1);
    }
    selection.mode = SELECTION_IDLE;
    selection.snap = 0;
    selection.ob.x = -1;

    {
        XEvent xevent;
        int32 w = term_window.w;
        int32 h = term_window.h;
        fd_set read_fd;
        int32 xfd = XConnectionNumber(x_window.display);
        int32 tty_fd;
        int32 xev;
        bool drawing;
        struct timespec seltv;
        struct timespec *tv;
        struct timespec now;
        struct timespec last_blink;
        struct timespec trigger = {0};
        double timeout;

        do {
            XNextEvent(x_window.display, &xevent);
            if (XFilterEvent(&xevent, None)) {
                continue;
            }
            if (xevent.type == ConfigureNotify) {
                w = xevent.xconfigure.width;
                h = xevent.xconfigure.height;
            }
        } while (xevent.type != MapNotify);

        tty_fd = tty_new(opt_line, CONF_SHELl, opt_iofile, opt_cmd);
        x_configure_resize(w, h);

        timeout = -1;
        drawing = false;
        last_blink = (struct timespec){0};

        while (1) {
            int32 tty_in;
            FD_ZERO(&read_fd);
            FD_SET(tty_fd, &read_fd);
            FD_SET(xfd, &read_fd);

            if (XPending(x_window.display) || ttyread_pending()) {
                timeout = 0;
            }

            seltv.tv_sec = (long)(timeout / 1E3);
            seltv.tv_nsec = (long)(1E6*(timeout - 1E3*(double)seltv.tv_sec));
            if (timeout >= 0) {
                tv = &seltv;
            } else {
                tv = NULL;
            }

            if (pselect(MAX(xfd, tty_fd) + 1, &read_fd,
                        NULL, NULL, tv, NULL) < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error("select failed: %s\n", strerror(errno));
                exit(EXIT_FAILURE);
            }
            clock_gettime(CLOCK_MONOTONIC, &now);

            tty_in = FD_ISSET(tty_fd, &read_fd) || ttyread_pending();
            if (tty_in) {
                tty_read();
            }

            xev = 0;
            while (XPending(x_window.display)) {
                xev = 1;
                XNextEvent(x_window.display, &xevent);
                if (XFilterEvent(&xevent, None)) {
                    continue;
                }
                if (handler[xevent.type]) {
                    (handler[xevent.type])(&xevent);
                }
            }

            if (tty_in || xev) {
                if (!drawing) {
                    trigger = now;
                    drawing = true;
                }
                timeout = (CONF_LATENCY_MAX - timediff_ms(now, trigger))
                          / CONF_LATENCY_MAX*CONF_LATENCY_MIN;
                if (timeout > 0) {
                    continue;
                }
            }

            if (tinsync(su_timeout)) {
                /*
                 * on synchronized-update draw-suspension: don't reset
                 * drawing so that we draw ASAP once we can (just after
                 * ESU). it won't be too soon because we already can
                 * draw now but we skip. we set timeout > 0 to draw on
                 * SU-timeout even without new content.
                 */
                timeout = CONF_LATENCY_MIN;
                continue;
            }

            timeout = -1;
            if (CONF_BLINK_TIMEOUT && term_attr_set(ATTR_BLINK)) {
                timeout = CONF_BLINK_TIMEOUT - timediff_ms(now, last_blink);
                if (timeout <= 0) {
                    if (-timeout > CONF_BLINK_TIMEOUT) {
                        term_window.mode |= WIN_MODE_BLINK;
                    }
                    term_window.mode ^= WIN_MODE_BLINK;
                    term_set_dirt_attr(ATTR_BLINK);
                    last_blink = now;
                    timeout = CONF_BLINK_TIMEOUT;
                }
            }

            draw();

            if (DEBUGGING) {
                check_consistent_state();
            }

            XFlush(x_window.display);
            drawing = false;
        }
    }
}

static inline void UNUSED
main_functions_sink(void) {
    (void)main_functions_sink;
    (void)main;
    (void)usage;
    return;
}
