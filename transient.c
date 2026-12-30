/* cc transient.c -o transient -lX11 */

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdlib.h>
#include <unistd.h>

int main(void) {
        Display *d;
        Window r, f, t = None;
        XSizeHints h = {0};
        Atom protocols, wmdelete;
        XEvent e;

        d = XOpenDisplay(NULL);
        if (!d)
                exit(1);
        r = DefaultRootWindow(d);
        protocols = XInternAtom(d, "WM_PROTOCOLS", False);
        wmdelete = XInternAtom(d, "WM_DELETE_WINDOW", False);

        f = XCreateSimpleWindow(d, r, 100, 100, 400, 400, 0, 0, 0);
        h.min_width = h.max_width = h.min_height = h.max_height = 400;
        h.flags = PMinSize | PMaxSize;
        XSetWMNormalHints(d, f, &h);
        XStoreName(d, f, "floating");
        XSetWMProtocols(d, f, &wmdelete, 1);
        XSelectInput(d, f, ExposureMask | StructureNotifyMask);
        XMapWindow(d, f);

        while (!XNextEvent(d, &e)) {
                if (e.type == DestroyNotify ||
                    (e.type == ClientMessage && e.xclient.message_type == protocols &&
                     e.xclient.format == 32 && (Atom)e.xclient.data.l[0] == wmdelete))
                        break;
                if (e.type == Expose && t == None) {
                        sleep(5);
                        t = XCreateSimpleWindow(d, r, 50, 50, 100, 100, 0, 0, 0);
                        XSetTransientForHint(d, t, f);
                        XStoreName(d, t, "transient");
                        XSetWMProtocols(d, t, &wmdelete, 1);
                        XSelectInput(d, t, StructureNotifyMask);
                        XMapWindow(d, t);
                }
        }

        XCloseDisplay(d);
        exit(0);
}
