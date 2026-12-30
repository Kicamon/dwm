/* Companion to regression.py. Only the runner supplies TEST_DISPLAY. */
#define _POSIX_C_SOURCE 200809L
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define CHECK(expr) do { if (!(expr)) { \
        fprintf(stderr, "driver.c:%d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)
#define WAIT(expr) do { for (int tries = 0; !(expr); tries++) { \
        CHECK(tries < 1000 && #expr); delay(10); \
} } while (0)

static Display *d;
static Window root, bar;
static Atom tray;

static void delay(int ms) {
        nanosleep(&(struct timespec){ .tv_nsec = ms * 1000000L }, NULL);
}

static Atom atom(const char *name) {
        return XInternAtom(d, name, False);
}

static XWindowAttributes attrs(Window w) {
        XWindowAttributes a;
        CHECK(XGetWindowAttributes(d, w, &a));
        return a;
}

/* First 32-bit value, or item count for list properties. */
static unsigned long property(Window w, const char *name, int count) {
        Atom type;
        int format;
        unsigned long n, left;
        unsigned char *data = NULL;
        CHECK(XGetWindowProperty(d, w, atom(name), 0, 4096, False, AnyPropertyType,
                                 &type, &format, &n, &left, &data) == Success);
        CHECK(!left && (!n || format == 32));
        unsigned long value = count ? n : (n ? *(unsigned long *)data : 0);
        XFree(data);
        return value;
}

static Window active(void) { return property(root, "_NET_ACTIVE_WINDOW", 0); }
static int clients(void) { return property(root, "_NET_CLIENT_LIST", 1); }

static int state(Window w, int expected) {
        return property(w, "WM_STATE", 0) == (unsigned)expected &&
               attrs(w).map_state == (expected == NormalState ? IsViewable : IsUnmapped);
}

static Window window(void) {
        Window w = XCreateSimpleWindow(d, root, 20, 50, 160, 100, 0, 0, 0);
        XStoreName(d, w, "test");
        return w;
}

static Window map(void) {
        Window w = window();
        Atom protocol = atom("WM_DELETE_WINDOW");
        XSetWMProtocols(d, w, &protocol, 1);
        XMapWindow(d, w);
        return w;
}

static Window managed(void) {
        Window w = map();
        WAIT(active() == w && state(w, NormalState));
        return w;
}

static void key(KeySym sym, int shift) {
        KeyCode mod = XKeysymToKeycode(d, XK_Super_L);
        KeyCode sh = XKeysymToKeycode(d, XK_Shift_L);
        KeyCode k = XKeysymToKeycode(d, sym);
        int super = sym != XK_Escape && sym != XK_Return;
        CHECK(mod && sh && k);
        if (super) XTestFakeKeyEvent(d, mod, True, 0);
        if (shift) XTestFakeKeyEvent(d, sh, True, 0);
        XTestFakeKeyEvent(d, k, True, 0);
        XTestFakeKeyEvent(d, k, False, 0);
        if (shift) XTestFakeKeyEvent(d, sh, False, 0);
        if (super) XTestFakeKeyEvent(d, mod, False, 0);
        XSync(d, False);
}

/* An observable round trip through dwm, not just through the X server. */
static void toggle_bar(void) {
        key(XK_f, 1);
        WAIT(attrs(bar).y < 0);
        key(XK_f, 1);
        WAIT(attrs(bar).y >= 0);
}

static void click(const char *text, int button) {
        XWindowAttributes a = attrs(bar);
        XStoreName(d, root, text);
        XFlush(d);
        delay(150); /* clickstatusbar debounces for 100 ms */
        XTestFakeMotionEvent(d, 0, a.x + a.width - 25, a.y + a.height / 2, 0);
        XTestFakeButtonEvent(d, button, True, 0);
        XTestFakeButtonEvent(d, button, False, 0);
        toggle_bar();
}

static void status(void) {
        struct stat log;
        char text[2048];
        click("^sdate^^c#abcdef^calendar^d^", Button3);
        WAIT(stat("clicks", &log) == 0 && log.st_size >= 9);
        click("^c#zzzzzz^invalid color", Button1);
        click("plain final text", Button1);
        click("^sabcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN^long signal", Button1);
        click("^scpu/foo^bad signal", Button1);
        click("truncated ^c#ff0000", Button1);
        click("truncated ^b#", Button1);
        click("truncated ^s", Button1);
        memset(text, 'x', sizeof text);
        strcpy(text + 256, "^d^");
        click(text, Button1);
        memset(text, 'x', sizeof text);
        memcpy(text + 1018, "^b#123456^", 10); /* cut inside the color at 1023 */
        text[sizeof text - 1] = 0;
        click(text, Button1);
        click("^smem^memory ^scpu^^b#334455^processor", Button1);
        WAIT(stat("clicks", &log) == 0 && log.st_size >= 17);
}

static void hidden(void) {
        Window a = managed();
        key(XK_i, 0);
        WAIT(state(a, IconicState));
        Window b = managed();
        key(XK_i, 0);
        WAIT(state(b, IconicState));
        XDestroyWindow(d, b);
        WAIT(clients() == 1);
        key(XK_i, 1);
        WAIT(active() == a && state(a, NormalState));
}

/* The first window was already iconic when dwm started. Restore it from
 * its title rather than popping the more recently hidden second window. */
static void iconic(Window first) {
        WAIT(clients() == 1 && state(first, IconicState));
        Window second = managed();
        key(XK_i, 0);
        WAIT(state(second, IconicState));
        XWindowAttributes a = attrs(bar);
        XTestFakeMotionEvent(d, 0, a.x + 3 * a.width / 4, a.y + a.height / 2, 0);
        XTestFakeButtonEvent(d, Button3, True, 0);
        XTestFakeButtonEvent(d, Button3, False, 0);
        WAIT(state(first, NormalState));
        CHECK(state(second, IconicState));
        key(XK_i, 1);
        WAIT(state(second, NormalState));
}

static void tags(void) {
        key(XK_f, 1); /* the first tag has a hidden bar */
        WAIT(attrs(bar).y < 0);
        key(XK_2, 0);
        WAIT(attrs(bar).y >= 0);
        KeyCode ctrl = XKeysymToKeycode(d, XK_Control_L);
        CHECK(ctrl);
        for (int i = 0; i < 2; ++i) {
                XTestFakeKeyEvent(d, ctrl, True, 0);
                key(XK_1, 0); /* add/remove tag one from the current view */
                XTestFakeKeyEvent(d, ctrl, False, 0);
                WAIT((attrs(bar).y < 0) == (i == 0));
        }
        key(XK_1, 0);
        WAIT(attrs(bar).y < 0);
}

static void many(void) {
        enum { N = 102 };
        Window wins[N];
        key(XK_space, 1); /* grid */
        for (int i = 0; i < N; i++) wins[i] = map();
        WAIT(clients() == N && active() == wins[N-1]);
        key(XK_l, 0);
        WAIT(active() && active() != wins[N-1]);
        Window selected = active();
        int x = attrs(selected).x;
        key(XK_h, 1);
        WAIT(attrs(selected).x < x);
        key(XK_o, 0);
        toggle_bar();
        for (int i = 0; i < N; i++)
                CHECK(state(wins[i], wins[i] == selected ? NormalState : IconicState));
        /* WM_DELETE_WINDOW is deliberately not acknowledged: focusstack must
         * cycle through the hidden clients while all N are still managed. */
        key(XK_q, 1);
        WAIT(active() && active() != selected);
        key(XK_o, 0);
        toggle_bar();
        CHECK(clients() == N);
        for (int i = 0; i < N; i++) CHECK(state(wins[i], NormalState));
}

static void check_thumbnails(Window overlay) {
        Window r, parent, *children;
        unsigned n;
        CHECK(XQueryTree(d, overlay, &r, &parent, &children, &n));
        CHECK(parent == root && n == 2); /* only the two non-hidden clients */
        for (unsigned i = 0; i < n; i++)
                CHECK(attrs(children[i]).map_state == IsViewable);
        XFree(children);
}

/* Snapshot under a short server grab so preview windows cannot disappear
 * between QueryTree and GetWindowAttributes. Count all root children for
 * leak checks, or only visible overlays when checking preview mode. */
static unsigned tree(int previews) {
        unsigned n, visible = 0;
        Window r, parent, *children;
        XGrabServer(d);
        CHECK(XQueryTree(d, root, &r, &parent, &children, &n));
        Window owner = XGetSelectionOwner(d, tray);
        for (unsigned i = 0; i < n && (previews || !bar); i++) {
                Window w = children[i];
                XWindowAttributes a = attrs(w);
                if (a.map_state != IsViewable || w == owner) continue;
                if (!bar && a.override_redirect && a.width > 800) bar = w;
                if (previews && w != bar && !property(w, "WM_STATE", 0)) {
                        CHECK(a.override_redirect);
                        check_thumbnails(w);
                        visible++;
                }
        }
        XFree(children);
        XUngrabServer(d);
        XFlush(d);
        return previews ? visible : n;
}

static void preview(void) {
        unsigned baseline = tree(0);
        Window h = managed();
        key(XK_i, 0);
        WAIT(state(h, IconicState));
        Window a = managed(), b = managed();
        key(XK_Tab, 0);
        WAIT(tree(1) == 1);
        key(XK_Escape, 0);
        WAIT(tree(1) == 0 && state(a, NormalState) && state(b, NormalState));
        CHECK(state(h, IconicState) && clients() == 3);
        key(XK_Tab, 0);
        WAIT(tree(1) == 1);
        key(XK_Tab, 0); /* move selection from b to a */
        key(XK_Return, 0);
        WAIT(tree(1) == 0 && active() == a && state(a, NormalState) && state(b, NormalState));
        key(XK_Tab, 0);
        WAIT(tree(1) == 1);
        XDestroyWindow(d, b);
        Window c = map();
        WAIT(tree(1) == 0 && clients() == 3 && state(c, NormalState));
        CHECK(state(a, NormalState) && state(h, IconicState));
        XDestroyWindow(d, h);
        XDestroyWindow(d, a);
        XDestroyWindow(d, c);
        WAIT(!clients() && tree(0) == baseline);
}

static void embed(Window icon, long mapped) {
        long info[] = { 0, mapped };
        Atom type = atom("_XEMBED_INFO");
        XChangeProperty(d, icon, type, type, 32, PropModeReplace, (unsigned char *)info, 2);
}

static Window systray(void) {
        Window owner = XGetSelectionOwner(d, tray);
        CHECK(owner);
        Window icon = window();
        XResizeWindow(d, icon, 30000, 1);
        embed(icon, 1);
        XEvent event = { .xclient = { .type = ClientMessage, .window = owner,
                .message_type = atom("_NET_SYSTEM_TRAY_OPCODE"), .format = 32,
                .data.l = { CurrentTime, 0, icon } } };
        CHECK(XSendEvent(d, owner, False, NoEventMask, &event));
        CHECK(XSendEvent(d, owner, False, NoEventMask, &event)); /* duplicate request */
        WAIT(attrs(icon).map_state == IsViewable);
        CHECK(attrs(icon).width <= attrs(bar).height && attrs(bar).width > 0);
        Window r, parent, *children;
        unsigned n;
        CHECK(XQueryTree(d, icon, &r, &parent, &children, &n) && parent == owner);
        XFree(children);
        embed(icon, 0);
        toggle_bar();
        CHECK(attrs(icon).map_state == IsUnmapped);
        embed(icon, 1);
        WAIT(attrs(icon).map_state == IsViewable);
        return icon;
}

int main(int argc, char **argv) {
        const char *display = getenv("TEST_DISPLAY");
        CHECK(argc == 2 && display && display[0] == ':' && !getenv("DISPLAY"));
        CHECK((d = XOpenDisplay(display)));
        root = DefaultRootWindow(d);
        tray = atom("_NET_SYSTEM_TRAY_S0");
        Window owner = None, first = None, icon = None;
        if (!strcmp(argv[1], "iconic")) {
                first = window();
                Atom wmstate = atom("WM_STATE");
                long data[] = { IconicState, None };
                XChangeProperty(d, first, wmstate, wmstate, 32, PropModeReplace,
                                (unsigned char *)data, 2);
        }
        if (!strcmp(argv[1], "occupied")) {
                owner = window();
                XSetSelectionOwner(d, tray, owner, CurrentTime);
                CHECK(XGetSelectionOwner(d, tray) == owner);
        }
        XWarpPointer(d, None, root, 0, 0, 0, 0, 0, 0);
        XSync(d, False);
        puts("ready");
        fflush(stdout);
        WAIT(property(root, "_NET_SUPPORTING_WM_CHECK", 0));
        CHECK(tree(0) && bar);
        if (owner) {
                toggle_bar();
                CHECK(XGetSelectionOwner(d, tray) == owner);
        } else if (!strcmp(argv[1], "tray")) icon = systray();
        else if (first) iconic(first);
        else if (!strcmp(argv[1], "tags")) tags();
        else if (!strcmp(argv[1], "status")) status();
        else if (!strcmp(argv[1], "hidden")) hidden();
        else if (!strcmp(argv[1], "many")) many();
        else if (!strcmp(argv[1], "preview")) preview();
        else if (!strcmp(argv[1], "exit")) managed();
        else return 1;
        key(XK_e, 1);
        puts("quit");
        fflush(stdout);
        CHECK(getchar() == EOF);
        CHECK(!active() && !property(root, "_NET_SUPPORTING_WM_CHECK", 0));
        if (icon) {
                Window r, parent, *children;
                unsigned n;
                CHECK(XQueryTree(d, icon, &r, &parent, &children, &n) && parent == root);
                XFree(children);
                CHECK(attrs(icon).map_state == IsUnmapped);
        }
        XCloseDisplay(d);
        return 0;
}
