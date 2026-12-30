/* See LICENSE file for copyright and license details. */
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

void *ecalloc(size_t nmemb, size_t size) {
        void *p;

        if (!(p = calloc(nmemb, size)))
                die("calloc:");
        return p;
}

void die(const char *fmt, ...) {
        int saved_errno = errno;
        va_list ap;

        if (!fmt)
                exit(EXIT_FAILURE);
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);

        if (fmt[0] && fmt[strlen(fmt) - 1] == ':') {
                fprintf(stderr, " %s\n", strerror(saved_errno));
        } else {
                fputc('\n', stderr);
        }

        exit(1);
}

/* Export the same configuration root to dwm, its shortcuts and status scripts. */
const char *dwmroot(void) {
        const char *root = getenv("DWM"), *base = getenv("XDG_CONFIG_HOME");
        char path[PATH_MAX];
        int n, xdg = base && *base;

        if (root && *root)
                return root;
        if (!xdg)
                base = getenv("HOME");
        if (!base || !*base)
                return NULL;
        n = snprintf(path, sizeof path, "%s%s/dwm", base, xdg ? "" : "/.config");
        if (n < 0 || n >= (int)sizeof path || setenv("DWM", path, 1) < 0)
                return NULL;
        return getenv("DWM");
}

unsigned int get_tag_bit_position(unsigned int tags) {
        unsigned int i;
        for (i = 1; tags; i++, tags >>= 1)
                if (tags & 1u)
                        return i;
        return 0;
}
