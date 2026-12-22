#if !defined(TTY_C)
#define TTY_C

#include "cbase.h"

#include "st.h"
#include "config.h"
#include "handlers.c"

#if defined(__INCLUDE_LEVEL__) && (__INCLUDE_LEVEL__ == 0)
#define TESTING_tty 1
#elif !defined(TESTING_tty)
#define TESTING_tty 0
#endif

static void
stty(char **args) {
    char cmd[_POSIX_ARG_MAX];
    char *s;
    int64 n;
    char *argv[256];
    int32 argc = 0;
    char *cmd_end;
    char *arg_start;
    pid_t pid2;

    ASSERT(args[0]);

    if ((n = strlen32(CONF_STTY_ARGS)) > SIZEOF(cmd) - 1) {
        error("CONF_STTY_ARGS is too long.\n");
        fatal(EXIT_FAILURE);
    }
    memcpy64(cmd, CONF_STTY_ARGS, n + 1);

    cmd_end = cmd + n;
    arg_start = cmd;
    while (arg_start < cmd_end) {
        char *arg_end;

        while ((arg_start < cmd_end) && (*arg_start == ' ')) {
            arg_start += 1;
        }
        if (arg_start >= cmd_end) {
            break;
        }
        if (argc >= LENGTH(argv)) {
            break;
        }

        argv[argc] = arg_start;
        argc += 1;

        arg_end = memchr64(arg_start, ' ', cmd_end - arg_start);
        if (arg_end == NULL) {
            break;
        }

        *arg_end = '\0';
        arg_start = arg_end + 1;
    }

    for (char **p = args; p && (s = *p); p += 1) {
        if (argc >= LENGTH(argv)) {
            break;
        }
        argv[argc++] = s;
    }
    argv[argc] = NULL;

    switch (pid2 = fork()) {
    case -1:
        error("Error forking: %s.\n", strerror(errno));
        fatal(EXIT_FAILURE);
    case 0:
        execvp(argv[0], argv);
        {
            char cmd2[4096];
            STRING_FROM_ARRAY(cmd2, " ", argv, argc);
            error("Error executing\n\n%s\n\n%s.\n", cmd2, strerror(errno));
            _exit(EXIT_FAILURE);
        }
    default:
        waitpid(pid2, NULL, 0);
        break;
    }

    return;
}

static noreturn void
exec_shell(char *cmd, char **args) {
    char *SHELL;
    char *arg;
    struct passwd *pw;

    errno = 0;
    pw = getpwuid(getuid());
    if (pw == NULL) {
        if (errno) {
            error("getpwuid: %s\n", strerror(errno));
            exit(EXIT_FAILURE);
        } else {
            error("who are you?\n");
            exit(EXIT_FAILURE);
        }
    }

    GETENV(SHELL);
    if (SHELL == NULL) {
        if (pw->pw_shell[0]) {
            SHELL = pw->pw_shell;
        } else {
            SHELL = cmd;
        }
    }

    if (args) {
        program = args[0];
        arg = NULL;
    } else {
        if (CONF_UTMP) {
            program = CONF_UTMP;
            arg = NULL;
        } else {
            program = SHELL;
            arg = NULL;
        }
    }
    DEFAULT(args, ((char *[]){program, arg, NULL}));

    unsetenv("COLUMNS");
    unsetenv("LINES");
    unsetenv("TERMCAP");
    setenv("LOGNAME", pw->pw_name, 1);
    setenv("USER", pw->pw_name, 1);
    setenv("SHELL", SHELL, 1);
    setenv("HOME", pw->pw_dir, 1);
    setenv("TERM", CONF_TERM_NAME, 1);

    signal(SIGCHLD, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGALRM, SIG_DFL);

    execvp(program, args);
    _exit(1);
}

static int32
tty_new(char *line, char *cmd, char *out, char **args) {
    int32 amaster;
    int32 aslave;

    if (out) {
        term.mode |= TERM_MODE_PRINT;
        io_fd = strequal(out, "-") ? 1 : open(out, O_WRONLY | O_CREAT, 0666);
        if (io_fd < 0) {
            error("Error opening %s:%s\n", out, strerror(errno));
        }
    }

    if (opt_rawfile) {
        raw_fd = open(opt_rawfile,
                      O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (raw_fd < 0) {
            error("Error opening %s: %s\n", opt_rawfile, strerror(errno));
        }
    }

    if (line) {
        if ((cmd_fd = open(line, O_RDWR)) < 0) {
            error("open line '%s' failed: %s\n", line, strerror(errno));
            exit(EXIT_FAILURE);
        }
        xdup2(cmd_fd, 0);
        stty(args);
        return cmd_fd;
    }

    /* seems to work fine on linux, openbsd and freebsd */
    if (openpty(&amaster, &aslave, NULL, NULL, NULL) < 0) {
        error("openpty failed: %s\n", strerror(errno));
        exit(EXIT_FAILURE);
    }

    switch (st_pid = fork()) {
    case -1:
        error("fork failed: %s\n", strerror(errno));
        exit(EXIT_FAILURE);
    case 0:
        XCLOSE(&io_fd);
        XCLOSE(&amaster);
        setsid();
        xdup2(aslave, STDIN_FILENO);
        xdup2(aslave, STDOUT_FILENO);
        xdup2(aslave, STDERR_FILENO);
        if (ioctl(aslave, TIOCSCTTY, NULL) < 0) {
            error("ioctl TIOCSCTTY failed: %s\n", strerror(errno));
            exit(EXIT_FAILURE);
        }
        if (aslave > 2) {
            XCLOSE(&aslave);
        }
#if defined(__OpenBSD__)
        if (pledge("stdio getpw proc exec", NULL) == -1) {
            error("pledge\n");
            exit(EXIT_FAILURE);
        }
#endif
        exec_shell(cmd, args);
    default:
#if defined(__OpenBSD__)
        if (pledge("stdio rpath tty proc exec", NULL) == -1) {
            error("pledge\n");
            exit(EXIT_FAILURE);
        }
#endif
        XCLOSE(&aslave);
        cmd_fd = amaster;
        signal(SIGCHLD, handler_sigchld);
        break;
    }
    return cmd_fd;
}

static int64
tty_read(void) {
    static char buffer[BUFSIZ];
    static int32 copied = 0;
    int64 ret;
    int32 written;

    /* append read bytes to unprocessed bytes */
    if (copied >= LENGTH(buffer)) {
        copied = 0;
    }

    if (twrite_aborted) {
        ret = 1;
    } else {
        ret = read64(cmd_fd, buffer + copied, LENGTH(buffer) - copied);
    }

    switch (ret) {
    case 0:
        exit(0);
    case -1:
        error("couldn't read from CONF_SHELl: %s\n", strerror(errno));
        exit(EXIT_FAILURE);
    default:
        if (twrite_aborted == 0) {
            if (raw_fd >= 0 && xwrite(raw_fd, buffer + copied, ret) < 0) {
                error("Error writing to %s: %s\n",
                      opt_rawfile, strerror(errno));
                XCLOSE(&raw_fd);
            }
            copied += ret;
        }
        written = term_write(buffer, copied, 0);
        copied -= written;
        /* keep any incomplete UTF-8 byte sequence for the next call */
        if (copied > 0) {
            memmove64(buffer, buffer + written, copied);
        }
        return ret;
    }
}

static void
tty_write(char *s, int64 n, int32 may_echo) {
    user_scroll_down(&((union Arg){.i = term.scrolled_up}));

    if (may_echo && term_mode_is_set(TERM_MODE_ECHOO)) {
        term_write(s, (int32)n, 1);
    }

    if (!term_mode_is_set(TERM_MODE_CRLF)) {
        tty_write_raw(s, n);
        return;
    }

    /* This is similar to how the kernel handles ONLCR for ttys */
    while (n > 0) {
        char *next;
        if (*s == '\r') {
            next = s + 1;
            tty_write_raw("\r\n", 2);
        } else {
            next = memchr64(s, '\r', n);
            DEFAULT(next, s + n);
            tty_write_raw(s, (int64)(next - s));
        }
        n -= (int64)(next - s);
        s = next;
    }
    return;
}

static void
tty_write_raw(char *s, int64 n) {
    int64 lim = 256;

    /*
     * Remember that we are using a pty, which might be a modem line.
     * Writing too much will clog the line. That's why we are doing this dance.
     */
    while (n > 0) {
        fd_set write_fd;
        fd_set read_fd;
        FD_ZERO(&write_fd);
        FD_ZERO(&read_fd);
        FD_SET(cmd_fd, &write_fd);
        FD_SET(cmd_fd, &read_fd);

        /* Check if we can write. */
        if (pselect(cmd_fd + 1, &read_fd, &write_fd, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) {
                continue;
            }
            error("select failed: %s\n", strerror(errno));
            exit(EXIT_FAILURE);
        }
        if (FD_ISSET(cmd_fd, &write_fd)) {
            /*
             * Only write the bytes written by tty_write() or the
             * default of 256. This seems to be a reasonable value
             * for a serial line. Bigger values might clog the I/O.
             */
            int64 size = ((n < lim) ? n : lim);
            int64 r;
            if ((r = write64(cmd_fd, s, size)) < 0) {
                error("write error on tty: %s\n", strerror(errno));
                exit(EXIT_FAILURE);
            }
            if (r < n) {
                /*
                 * We weren't able to write out everything.
                 * This means the buffer is getting full
                 * again. Empty it.
                 */
                if (n < lim) {
                    lim = tty_read();
                }
                n -= r;
                s += r;
            } else {
                /* All bytes have been written. */
                break;
            }
        }
        if (FD_ISSET(cmd_fd, &read_fd)) {
            lim = tty_read();
        }
    }
    return;
}

static void
tty_resize(int32 tty_width, int32 tty_height) {
    struct winsize winsize;

    winsize.ws_row = (uint16)term.nrows;
    winsize.ws_col = (uint16)term.ncols;
    winsize.ws_xpixel = (uint16)tty_width;
    winsize.ws_ypixel = (uint16)tty_height;
    if (ioctl(cmd_fd, TIOCSWINSZ, &winsize) < 0) {
        error("Couldn't set window size: %s\n", strerror(errno));
    }
    return;
}

static void
tty_hangup(void) {
    /* Send SIGHUP to CONF_SHELl */
    kill(st_pid, SIGHUP);
    return;
}

#if 0 == TESTING_tty
static inline void
tty_functions_sink(void) {
    (void)tty_functions_sink;
    (void)stty;
    (void)exec_shell;
    (void)tty_new;
    (void)tty_read;
    (void)tty_write;
    (void)tty_write_raw;
    (void)tty_resize;
    (void)tty_hangup;
    return;
}
#endif
#if TESTING_tty
#define CBASE_IMPLEMENT
#include "cbase.h"

#include "st.c"
#include "x.c"
#include "user.c"

int
main(void) {
    {
        int32 master;
        int32 slave;

        if (openpty(&master, &slave, NULL, NULL, NULL) == 0) {
            cmd_fd = master;
            term_allocate();
            tty_resize(800, 600);
            XCLOSE(&master);
            XCLOSE(&slave);
        }
        ASSERT(true);
    }

    if (fork() == 0) {
        int32 master;
        int32 slave;
        char *args[] = {"-a", NULL};

        if (openpty(&master, &slave, NULL, NULL, NULL) == 0) {
            xdup2(slave, 0);
            stty(args);
            XCLOSE(&master);
            XCLOSE(&slave);
        }
        exit(EXIT_SUCCESS);
    }
    wait(NULL);

    if (fork() == 0) {
        char *args[] = {"true", NULL};

        tty_new(NULL, "true", NULL, args);
        exit(EXIT_SUCCESS);
    }
    wait(NULL);

    if (fork() == 0) {
        int32 master;
        int32 slave;

        term_allocate();
        if (openpty(&master, &slave, NULL, NULL, NULL) == 0) {
            cmd_fd = master;
            write(slave, "test", 4);
            tty_read();
            XCLOSE(&master);
            XCLOSE(&slave);
        }
        exit(EXIT_SUCCESS);
    }
    wait(NULL);

    if (fork() == 0) {
        int32 master;
        int32 slave;

        term_allocate();
        if (openpty(&master, &slave, NULL, NULL, NULL) == 0) {
            cmd_fd = master;
            tty_write_raw("hello", 5);
            XCLOSE(&master);
            XCLOSE(&slave);
        }
        exit(EXIT_SUCCESS);
    }
    wait(NULL);

    if (fork() == 0) {
        int32 master;
        int32 slave;

        term_allocate();
        if (openpty(&master, &slave, NULL, NULL, NULL) == 0) {
            cmd_fd = master;
            tty_write("hello\rworld", 11, 0);
            XCLOSE(&master);
            XCLOSE(&slave);
        }
        exit(EXIT_SUCCESS);
    }
    wait(NULL);

    {
        char raw_path[] = "/tmp/st2_test_raw_XXXXXX";
        char *output = "a\033[3b\xFF\t";
        char logged[32];
        int32 status = 0;
        int32 fd = mkstemp(raw_path);

        ASSERT_GE(fd, 0);
        if (fork() == 0) {
            int32 pipefd[2];

            term_allocate();
            term_reset();
            if (pipe(pipefd) < 0) {
                exit(EXIT_FAILURE);
            }
            cmd_fd = pipefd[0];
            raw_fd = open(raw_path, O_WRONLY);
            write64(pipefd[1], output, 7);
            tty_read();
            exit(EXIT_SUCCESS);
        }
        wait(&status);
        ASSERT_EQ(status, 0);
        ASSERT_EQ(read64(fd, logged, SIZEOF(logged)), 7);
        ASSERT_EQ(memcmp64(logged, output, 7), 0);
        XCLOSE(&fd);
        unlink(raw_path);
    }

    st_pid = fork();
    if (st_pid == 0) {
        sleep(1);
        exit(EXIT_SUCCESS);
    }
    tty_hangup();
    wait(NULL);
    ASSERT(true);

    exit(EXIT_SUCCESS);
}

#endif /* TESTING_tty */

#endif /* TTY_C */
