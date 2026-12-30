/* See LICENSE file for copyright and license details.
 *
 * dynamic window manager is designed like any other X client as well. It is
 * driven through handling X events. In contrast to other X clients, a window
 * manager selects for SubstructureRedirectMask on the root window, to receive
 * events about window (dis-)appearance. Only one X connection at a time is
 * allowed to select for this event mask.
 *
 * The event handlers of dwm are organized in an array which is accessed
 * whenever a new event has been fetched. This allows event dispatching
 * in O(1) time.
 *
 * Each child of the root window is called a client, except windows which have
 * set the override_redirect flag. Clients are organized in a linked client
 * list on each monitor, the focus history is remembered through a stack list
 * on each monitor. Each client contains a bit array to indicate the tags of a
 * client.
 *
 * Keys and tagging rules are organized as arrays and defined in config.h.
 *
 * To understand everything else, start reading main().
 */
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/extensions/Xrender.h>
#include <X11/keysym.h>
#include <locale.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef XINERAMA
#include <X11/extensions/Xinerama.h>
#endif /* XINERAMA */
#include <X11/Xft/Xft.h>

#include "drw.h"
#include "util.h"

/* macros */
#define BUTTONMASK (ButtonPressMask | ButtonReleaseMask)
#define CLEANMASK(mask)                     \
        (mask & ~(numlockmask | LockMask) & \
         (ShiftMask | ControlMask | Mod1Mask | Mod2Mask | Mod3Mask | Mod4Mask | Mod5Mask))
#define INTERSECT(x, y, w, h, m)                                         \
        (MAX(0, MIN((x) + (w), (m)->wx + (m)->ww) - MAX((x), (m)->wx)) * \
         MAX(0, MIN((y) + (h), (m)->wy + (m)->wh) - MAX((y), (m)->wy)))
#define ISVISIBLE(C) ((C->isglobal || C->tags & C->mon->tagset[C->mon->seltags]))
#define HIDDEN(C) ((getstate(C->win) == IconicState))
#define LENGTH(X) (sizeof X / sizeof X[0])
#define MOUSEMASK (BUTTONMASK | PointerMotionMask)
#define WIDTH(X) ((X)->w + 2 * (X)->bw)
#define HEIGHT(X) ((X)->h + 2 * (X)->bw)
#define TAGMASK ((1 << LENGTH(tags)) - 1)
#define TEXTW(X) (drw_fontset_getwidth(drw, (X)) + lrpad)
#define SYSTEM_TRAY_REQUEST_DOCK 0

/* XEMBED messages */
#define XEMBED_EMBEDDED_NOTIFY 0
#define XEMBED_MAPPED (1 << 0)
#define XEMBED_WINDOW_ACTIVATE 1
#define XEMBED_WINDOW_DEACTIVATE 2

#define VERSION_MAJOR 0
#define VERSION_MINOR 0
#define XEMBED_EMBEDDED_VERSION (VERSION_MAJOR << 16) | VERSION_MINOR

/* enums */
enum { CurNormal, CurResize, CurMove, CurLast }; /* cursor */
enum {
        SchemeNorm, // 普通
        SchemeSel, // 选中的
        SchemeSelGlobal, // 全局并选中的
        SchemeHid, // 隐藏的
        SchemeSystray, // 托盘
        SchemeNormTag, // 普通标签
        SchemeSelTag, // 选中的标签
        SchemeUnderline, // 下划线
        SchemeBarEmpty // 状态栏空白部分
}; /* color schemes */
enum {
        NetSupported,
        NetWMName,
        NetWMState,
        NetWMCheck,
        NetSystemTray,
        NetSystemTrayOP,
        NetSystemTrayOrientation,
        NetWMFullscreen,
        NetActiveWindow,
        NetWMWindowType,
        NetWMWindowTypeDialog,
        NetClientList,
        NetLast
}; /* EWMH atoms */
enum { Manager, Xembed, XembedInfo, XLast }; /* Xembed atoms */
enum { WMProtocols, WMDelete, WMState, WMTakeFocus, WMLast }; /* default atoms */
enum {
        ClkTagBar,
        ClkLtSymbol,
        ClkStatusText,
        ClkWinTitle,
        ClkBarEmpty,
        ClkClientWin,
        ClkRootWin,
        ClkLast
}; /* clicks */
enum { UP, DOWN, LEFT, RIGHT }; /* movewin */
enum { V_EXPAND, V_REDUCE, H_EXPAND, H_REDUCE }; /* resizewins */
enum { PREV, NEXT, RECHANGE, START };

typedef struct {
        int i;
        unsigned int ui;
        float f;
        const void *v;
} Arg;

typedef struct {
        unsigned int click;
        unsigned int mask;
        unsigned int button;
        void (*func)(const Arg *arg);
        const Arg arg;
} Button;

typedef struct Monitor Monitor;
typedef struct Client Client;
typedef struct {
        Window win, source;
        int x, y, w, h;
} Preview;

struct Client {
        char name[256];
        float mina, maxa;
        int x, y, w, h;
        int oldx, oldy, oldw, oldh;
        int basew, baseh, incw, inch, maxw, maxh, minw, minh;
        int bw, oldbw;
        int taskw;
        uint tags;
        int isfixed, isfloating, isurgent, neverfocus, oldstate, isfullscreen, isglobal, isnoborder,
                isscratchpad;
        Client *next;
        Client *snext;
        Client *hnext; /* hidden windows, newest first */
        Monitor *mon;
        Window win;
};

typedef struct {
        unsigned int mod;
        KeySym keysym;
        void (*func)(const Arg *);
        const Arg arg;
} Key;

typedef struct {
        const char *symbol;
        void (*arrange)(Monitor *);
} Layout;

typedef struct Pertag Pertag;
struct Monitor {
        char ltsymbol[16];
        float mfact;
        int nmaster;
        int num;
        int by; /* bar geometry */
        int bt; /* number of tasks */
        int mx, my, mw, mh; /* screen size */
        int wx, wy, ww, wh; /* window area  */
        unsigned int seltags;
        unsigned int sellt;
        unsigned int tagset[2];
        int showbar;
        int topbar;
        Client *clients;
        Client *sel;
        Client *stack;
        Monitor *next;
        Window barwin;
        const Layout *lt[2];
        Pertag *pertag;
};

typedef struct {
        const char *class;
        const char *instance;
        const char *title;
        unsigned int tags;
        int isfloating;
        int isglobal;
        int isnoborder;
        int monitor;
        uint floatposition;
} Rule;

typedef struct Systray Systray;
struct Systray {
        Window win;
        Client *icons;
};

/* function declarations */
static void tile(Monitor *m);
static void magicgrid(Monitor *m);
static void grid(Monitor *m, int gappo, int gappi);

static void applyrules(Client *c);
static int applysizehints(Client *c, int *x, int *y, int *w, int *h, int interact);
static void arrange(Monitor *m);
static void arrangemon(Monitor *m);
static void attach(Client *c);
static void attachstack(Client *c);
static void buttonpress(XEvent *e);
static void checkotherwm(void);
static void cleanup(void);
static void cleanupmon(Monitor *mon);
static void cleanupsystray(void);
static void clientmessage(XEvent *e);
static void configure(Client *c);
static void configurenotify(XEvent *e);
static void configurerequest(XEvent *e);
static void clickstatusbar(const Arg *arg);
static Monitor *createmon(void);
static void destroynotify(XEvent *e);
static void detach(Client *c);
static void detachstack(Client *c);
static Monitor *dirtomon(int dir);

static void drawbar(Monitor *m);
static void drawbars(void);
static int drawstatusbar(int left, int right);

static void enternotify(XEvent *e);
static void expose(XEvent *e);

static void focusin(XEvent *e);
static void focus(Client *c);
static void focusmon(const Arg *arg);
static void focusstack(const Arg *arg);

static void pointerfocuswin(Client *c);

static long getprop32(Window w, Atom prop, Atom type, unsigned int index, long fallback);
static int getrootptr(int *x, int *y);
static long getstate(Window w);
static unsigned int getsystraywidth(void);
static int gettextprop(Window w, Atom atom, char *text, unsigned int size);

static void grabbuttons(Client *c, int focused);
static void grabkeys(void);

static void pointerclient(Client *c);

static void hide(Client *c);
static void show(Client *c);
static void showtag(Client *c);
static void hidewin(const Arg *arg);
static void hideotherwins(const Arg *arg);
static void togglemonocle(const Arg *arg);
static int issinglewin(const Arg *arg);
static void restorewin(const Arg *arg);

static void incnmaster(const Arg *arg);
static void keypress(XEvent *e);
static void killclient(const Arg *arg);
static void forcekillclient(const Arg *arg);

static void manage(Window w, XWindowAttributes *wa);
static void mappingnotify(XEvent *e);
static void maprequest(XEvent *e);
static void motionnotify(XEvent *e);
static void movemouse(const Arg *arg);
static void movewin(const Arg *arg);
static void resizewin(const Arg *arg);
static Client *nexttiled(Client *c);
static void pop(Client *);
static void propertynotify(XEvent *e);
static void quit(const Arg *arg);
static void setup(void);
static void seturgent(Client *c, int urg);
static void sigchld(int unused);
static void spawn(const Arg *arg);
static Monitor *systraytomon(void);

static Monitor *recttomon(int x, int y, int w, int h);
static void removesystrayicon(Client *i);
static void resize(Client *c, int x, int y, int w, int h, int interact);
static void resizebarwin(Monitor *m);
static void resizeclient(Client *c, int x, int y, int w, int h);
static void resizemouse(const Arg *arg);
static void resizerequest(XEvent *e);
static void restack(Monitor *m);

static void run(void);
static void runAutostart(void);
static void scan(void);
static int sendevent(Window w, Atom proto, int m, long d0, long d1, long d2, long d3, long d4);
static void sendmon(Client *c, Monitor *m);
static void setclientstate(Client *c, long state);
static void setfocus(Client *c);
static void selectionclear(XEvent *e);

static void selectlayout(const Arg *arg);
static void setlayout(const Arg *arg);

static void fullscreen(const Arg *arg);
static void setfullscreen(Client *c, int fullscreen);
static void setmfact(const Arg *arg);

static void tag(const Arg *arg);
static void tagmon(const Arg *arg);
static void tagtoleft(const Arg *arg);
static void tagtoright(const Arg *arg);

static void togglebar(const Arg *arg);
static void togglefloating(const Arg *arg);
static void toggleallfloating(const Arg *arg);
static void togglescratch(const Arg *arg);
static void toggleview(const Arg *arg);
static void togglewin(const Arg *arg);
static void toggleglobal(const Arg *arg);

static void unfocus(Client *c, int setfocus);
static void unmanage(Client *c, int destroyed);
static void unmapnotify(XEvent *e);

static void updatebarpos(Monitor *m);
static void updatebars(void);
static void updateclientlist(void);
static int updategeom(void);
static void updatenumlockmask(void);
static void updatesizehints(Client *c);
static void updatestatus(void);
static void initsystray(void);
static void updatesystray(void);
static void updatesystrayiconstate(Client *i);
static void updatetitle(Client *c);
static void updatewindowtype(Client *c);
static void updatewmhints(Client *c);

static void setgap(const Arg *arg);

static void applytagset(void);
static void view(const Arg *arg);
static void viewtoleft(const Arg *arg);
static void viewtoright(const Arg *arg);

static void exchange_client(const Arg *arg);
static void focusdir(const Arg *arg);

static Client *wintoclient(Window w);
static Monitor *wintomon(Window w);
static Client *wintosystrayicon(Window w);
static int xerror(Display *dpy, XErrorEvent *ee);
static int xerrordummy(Display *dpy, XErrorEvent *ee);
static int xerrorstart(Display *dpy, XErrorEvent *ee);
static void zoom(const Arg *arg);
static void previewallwin(const Arg *arg);
static void movecenter(const Arg *Arg);

/* variables */
static Systray *systray = NULL;
static const char broken[] = "broken";
static char stext[1024];
static int screen;
static int sw, sh; /* X display screen geometry width, height */
static int bh; /* bar height */
static int lrpad; /* sum of left and right padding for text */
static int vp; /* vertical padding for bar */
static int sp; /* side padding for bar */
static int (*xerrorxlib)(Display *, XErrorEvent *);
static unsigned int numlockmask = 0;
static void (*handler[LASTEvent])(XEvent *) = { [ButtonPress] = buttonpress,
                                                [ClientMessage] = clientmessage,
                                                [ConfigureRequest] = configurerequest,
                                                [ConfigureNotify] = configurenotify,
                                                [DestroyNotify] = destroynotify,
                                                [EnterNotify] = enternotify,
                                                [Expose] = expose,
                                                [FocusIn] = focusin,
                                                [KeyPress] = keypress,
                                                [MappingNotify] = mappingnotify,
                                                [MapRequest] = maprequest,
                                                [MotionNotify] = motionnotify,
                                                [PropertyNotify] = propertynotify,
                                                [ResizeRequest] = resizerequest,
                                                [SelectionClear] = selectionclear,
                                                [UnmapNotify] = unmapnotify };
static Atom wmatom[WMLast], netatom[NetLast], xatom[XLast];
static int running = 1;
static Cur *cursor[CurLast];
static Clr **scheme;
static Display *dpy;
static Drw *drw;
static Monitor *mons, *selmon;
static Window root, wmcheckwin;

static Client *hiddenstack;

/* configuration, allows nested code to access above variables */
#include "config.h"

struct Pertag {
        unsigned int curtag; /* active settings slot; zero for all tags */
        int nmasters[LENGTH(tags) + 1]; /* number of windows in master area */
        float mfacts[LENGTH(tags) + 1]; /* mfacts per tag */
        unsigned int sellts[LENGTH(tags) + 1]; /* selected layouts */
        const Layout *ltidxs[LENGTH(tags) + 1][2]; /* matrix of tags and layouts indexes  */
        int showbars[LENGTH(tags) + 1]; /* display bar for the current tag */
};

void applyrules(Client *c) {
        const char *class, *instance;
        unsigned int i;
        const Rule *r;
        Monitor *m;
        XClassHint ch = { NULL, NULL };

        /* rule matching */
        c->isfloating = 0;
        c->isglobal = 0;
        c->isnoborder = 0;
        c->isscratchpad = 0;
        c->tags = 0;
        XGetClassHint(dpy, c->win, &ch);
        class = ch.res_class ? ch.res_class : broken;
        instance = ch.res_name ? ch.res_name : broken;

        for (i = 0; i < LENGTH(rules); i++) {
                r = &rules[i];
                // 当rule中定义了一个或多个属性时，只要有一个属性匹配，就认为匹配成功
                if ((r->title && strstr(c->name, r->title)) ||
                    (r->class && strstr(class, r->class)) ||
                    (r->instance && strstr(instance, r->instance))) {
                        c->isfloating = r->isfloating;
                        c->isglobal = r->isglobal;
                        c->isnoborder = r->isnoborder;
                        c->tags |= r->tags;
                        c->bw = c->isnoborder ? 0 : borderpx;
                        for (m = mons; m && m->num != r->monitor; m = m->next)
                                ;
                        if (m)
                                c->mon = m;
                        // 如果设定了floatposition 且未指定xy，设定窗口位置
                        if (r->isfloating && c->x == 0 && c->y == 0) {
                                switch (r->floatposition) {
                                case 1:
                                        c->x = c->mon->wx + gappo;
                                        c->y = c->mon->wy + gappo;
                                        break; // 左上
                                case 2:
                                        c->x = c->mon->wx + (c->mon->ww - WIDTH(c)) / 2 - gappo;
                                        c->y = c->mon->wy + gappo;
                                        break; // 中上
                                case 3:
                                        c->x = c->mon->wx + c->mon->ww - WIDTH(c) - gappo;
                                        c->y = c->mon->wy + gappo;
                                        break; // 右上
                                case 4:
                                        c->x = c->mon->wx + gappo;
                                        c->y = c->mon->wy + (c->mon->wh - HEIGHT(c)) / 2;
                                        break; // 左中
                                case 0: // 默认0，居中
                                        c->x = c->mon->wx + (c->mon->ww - WIDTH(c)) / 2;
                                        c->y = c->mon->wy + (c->mon->wh - HEIGHT(c)) / 2;
                                        break; // 中中
                                case 5:
                                        c->x = c->mon->wx + (c->mon->ww - WIDTH(c)) / 2;
                                        c->y = c->mon->wy + (c->mon->wh - HEIGHT(c)) / 2;
                                        break; // 中中
                                case 6:
                                        c->x = c->mon->wx + c->mon->ww - WIDTH(c) - gappo;
                                        c->y = c->mon->wy + (c->mon->wh - HEIGHT(c)) / 2;
                                        break; // 右中
                                case 7:
                                        c->x = c->mon->wx + gappo;
                                        c->y = c->mon->wy + c->mon->wh - HEIGHT(c) - gappo;
                                        break; // 左下
                                case 8:
                                        c->x = c->mon->wx + (c->mon->ww - WIDTH(c)) / 2;
                                        c->y = c->mon->wy + c->mon->wh - HEIGHT(c) - gappo;
                                        break; // 中下
                                case 9:
                                        c->x = c->mon->wx + c->mon->ww - WIDTH(c) - gappo;
                                        c->y = c->mon->wy + c->mon->wh - HEIGHT(c) - gappo;
                                        break; // 右下
                                }
                        }
                        break; // 有且只会匹配一个第一个符合的rule
                }
        }
        if (!strcmp(c->name, scratchpadname) || !strcmp(class, scratchpadname) ||
            !strcmp(instance, scratchpadname)) {
                c->isscratchpad = 1;
                c->isfloating = 1;
                c->isglobal = 1; // scratchpad is default global
        }
        if (ch.res_class)
                XFree(ch.res_class);
        if (ch.res_name)
                XFree(ch.res_name);
        c->tags = c->tags & TAGMASK ? c->tags & TAGMASK : c->mon->tagset[c->mon->seltags];
}

int applysizehints(Client *c, int *x, int *y, int *w, int *h, int interact) {
        int baseismin;
        Monitor *m = c->mon;

        /* set minimum possible */
        *w = MIN(UINT16_MAX, MAX(1, *w));
        *h = MIN(UINT16_MAX, MAX(1, *h));
        if (interact) {
                if (*x > sw)
                        *x = sw - WIDTH(c);
                if (*y > sh)
                        *y = sh - HEIGHT(c);
                if (*x + *w + 2 * c->bw < 0)
                        *x = 0;
                if (*y + *h + 2 * c->bw < 0)
                        *y = 0;
        } else {
                if (*x >= m->wx + m->ww)
                        *x = m->wx + m->ww - WIDTH(c);
                if (*y >= m->wy + m->wh)
                        *y = m->wy + m->wh - HEIGHT(c);
                if (*x + *w + 2 * c->bw <= m->wx)
                        *x = m->wx;
                if (*y + *h + 2 * c->bw <= m->wy)
                        *y = m->wy;
        }
        if (*h < bh)
                *h = bh;
        if (*w < bh)
                *w = bh;
        if (c->isfloating) {
                /* see last two sentences in ICCCM 4.1.2.3 */
                baseismin = c->basew == c->minw && c->baseh == c->minh;
                if (!baseismin) { /* temporarily remove base dimensions */
                        *w -= c->basew;
                        *h -= c->baseh;
                }
                /* adjust for aspect limits */
                if (*w > 0 && *h > 0 && c->mina > 0 && c->maxa > 0) {
                        if (c->maxa < (float)*w / *h)
                                *w = *h * c->maxa + 0.5;
                        else if (c->mina < (float)*h / *w)
                                *h = *w * c->mina + 0.5;
                }
                if (baseismin) { /* increment calculation requires this */
                        *w -= c->basew;
                        *h -= c->baseh;
                }
                /* adjust for increment value */
                if (c->incw)
                        *w -= *w % c->incw;
                if (c->inch)
                        *h -= *h % c->inch;
                /* restore base dimensions */
                *w = MAX(*w + c->basew, c->minw);
                *h = MAX(*h + c->baseh, c->minh);
                if (c->maxw)
                        *w = MIN(*w, c->maxw);
                if (c->maxh)
                        *h = MIN(*h, c->maxh);
                *w = MAX(1, *w);
                *h = MAX(1, *h);
        }
        return *x != c->x || *y != c->y || *w != c->w || *h != c->h;
}

void arrange(Monitor *m) {
        if (m)
                showtag(m->stack);
        else
                for (m = mons; m; m = m->next)
                        showtag(m->stack);
        if (m) {
                arrangemon(m);
                restack(m);
        } else
                for (m = mons; m; m = m->next)
                        arrangemon(m);
}

void arrangemon(Monitor *m) {
        snprintf(m->ltsymbol, sizeof m->ltsymbol, "%s", m->lt[m->sellt]->symbol);
        if (m->lt[m->sellt]->arrange)
                m->lt[m->sellt]->arrange(m);
}

void attach(Client *c) {
        c->next = c->mon->clients;
        c->mon->clients = c;
}

void attachstack(Client *c) {
        c->snext = c->mon->stack;
        c->mon->stack = c;
}

static int barwidth(Monitor *m) {
        long long w = m->ww - 2LL * sp;
        unsigned int tray = m == systraytomon() ? getsystraywidth() : 0;

        if (tray) {
                w -= tray;
                w -= systrayspadding;
        }
        return MAX(1, w);
}

typedef struct {
        char *text, *signal;
        const char *fg, *bg;
        int w;
} StatusSpan;

typedef struct {
        char text[sizeof stext];
        /* Consecutive nonempty spans require at least two separating carets. */
        StatusSpan spans[sizeof stext / 3 + 1];
        size_t count;
} StatusBar;

static int statuscolor(char *color) {
        static const char hex[] = "0123456789abcdefABCDEF";
        const char *suffix;
        size_t len;

        if (color[0] != '#' || strspn(color + 1, hex) < 6)
                return 0;
        /* Legacy alpha suffixes are ignored on the default RGB visual. */
        suffix = color + 7;
        len = strlen(suffix);
        if (len == 4 && suffix[0] == '0' && (suffix[1] == 'x' || suffix[1] == 'X')) {
                suffix += 2;
                len = 2;
        }
        if ((len != 0 && len != 2 && len != 4) || strspn(suffix, hex) != len)
                return 0;
        color[7] = '\0';
        return 1;
}

/* Return the actual left edge. All span pointers refer to this bounded snapshot. */
static int parsestatusbar(StatusBar *bar, int left, int right) {
        char *p, *start, *end, *code, *signal = NULL;
        const char *fg = NULL, *bg = NULL;
        size_t len = strnlen(stext, sizeof stext - 1);

        memcpy(bar->text, stext, len);
        bar->text[len] = '\0';
        bar->count = 0;
        for (p = bar->text; *p && right > left && bar->count < LENGTH(bar->spans); p = end + 1) {
                start = strchr(p, '^');
                if (start)
                        *start = '\0';
                if (*p) {
                        int w = drw_fontset_getwidth(drw, p);
                        w = MIN(w, right - left);
                        bar->spans[bar->count++] = (StatusSpan){ p, signal, fg, bg, w };
                        right -= w;
                }
                if (!start || !(end = strchr(start + 1, '^')))
                        break;
                *end = '\0';
                code = start + 1;
                if (*code == 's') {
                        signal = code + 1;
                } else if (*code == 'c' && statuscolor(code + 1)) {
                        fg = code + 1;
                } else if (*code == 'b' && statuscolor(code + 1)) {
                        bg = code + 1;
                } else if (!strcmp(code, "d")) {
                        fg = bg = NULL;
                }
        }
        return right;
}

void buttonpress(XEvent *e) {
        unsigned int i, click, occ = 0;
        Arg arg = { 0 };
        StatusBar status;
        Monitor *m;
        XButtonPressedEvent *ev = &e->xbutton;
        Client *c;

        click = ClkRootWin;
        /* focus monitor if necessary */
        if ((m = wintomon(ev->window)) && m != selmon) {
                unfocus(selmon->sel, 1);
                selmon = m;
                focus(NULL);
        }
        if (ev->window == selmon->barwin ||
            (ev->window == root && selmon->showbar &&
             (selmon->topbar ? ev->y <= selmon->wy : ev->y >= selmon->wy + selmon->wh))) {
                int x = 0, width = barwidth(selmon), statusx;
                int px = ev->window == root ? ev->x - selmon->wx - sp : ev->x;
                if (px < 0 || px >= width)
                        return;
                for (c = selmon->clients; c; c = c->next)
                        occ |= c->tags == TAGMASK ? 0 : c->tags;
                for (i = 0; i < LENGTH(tags); i++) {
                        if (!(occ & 1 << i || selmon->tagset[selmon->seltags] & 1 << i))
                                continue;
                        x += TEXTW(tags[i]);
                        if (px < x)
                                break;
                }
                if (i < LENGTH(tags)) {
                        click = ClkTagBar;
                        arg.ui = 1 << i;
                } else if (px < (x += TEXTW(selmon->ltsymbol))) {
                        click = ClkLtSymbol;
                } else if (px >= (statusx = parsestatusbar(&status, x, width))) {
                        click = ClkStatusText;
                        arg.i = px - statusx + 1; /* one-based pixel in the status area */
                        arg.ui = ev->button;
                        arg.v = &status;
                } else {
                        click = ClkBarEmpty;
                        for (c = selmon->clients; c; c = c->next) {
                                if (!ISVISIBLE(c))
                                        continue;
                                x += c->taskw;
                                if (px < x) {
                                        click = ClkWinTitle;
                                        arg.v = c;
                                        break;
                                }
                        }
                }
        } else if ((c = wintoclient(ev->window))) {
                focus(c);
                restack(selmon);
                XAllowEvents(dpy, ReplayPointer, CurrentTime);
                click = ClkClientWin;
        }

        for (i = 0; i < LENGTH(buttons); i++)
                if (click == buttons[i].click && buttons[i].func &&
                    buttons[i].button == ev->button &&
                    CLEANMASK(buttons[i].mask) == CLEANMASK(ev->state))
                        buttons[i].func((click == ClkTagBar || click == ClkWinTitle ||
                                         click == ClkStatusText) &&
                                                        buttons[i].arg.i == 0 ?
                                                &arg :
                                                &buttons[i].arg);
}

void checkotherwm(void) {
        xerrorxlib = XSetErrorHandler(xerrorstart);
        /* this causes an error if some other window manager is running */
        XSelectInput(dpy, DefaultRootWindow(dpy), SubstructureRedirectMask);
        XSync(dpy, False);
        XSetErrorHandler(xerror);
        XSync(dpy, False);
}

void cleanup(void) {
        Arg a = { .ui = ~0 };
        Layout foo = { "", NULL };
        Monitor *m;
        size_t i;

        view(&a);
        selmon->lt[selmon->sellt] = &foo;
        for (m = mons; m; m = m->next)
                while (m->stack)
                        unmanage(m->stack, 0);
        XUngrabKey(dpy, AnyKey, AnyModifier, root);
        while (mons)
                cleanupmon(mons);
        cleanupsystray();
        for (i = 0; i < CurLast; i++)
                drw_cur_free(drw, cursor[i]);
        for (i = 0; i < LENGTH(colors); i++) {
                for (size_t j = 0; j < LENGTH(colors[i]); j++)
                        if (colors[i][j])
                                drw_clr_free(drw, &scheme[i][j]);
                free(scheme[i]);
        }
        free(scheme);
        XDeleteProperty(dpy, root, netatom[NetWMCheck]);
        XDeleteProperty(dpy, root, netatom[NetSupported]);
        XDestroyWindow(dpy, wmcheckwin);
        drw_free(drw);
        XSync(dpy, False);
        XSetInputFocus(dpy, PointerRoot, RevertToPointerRoot, CurrentTime);
        XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
}

void cleanupmon(Monitor *mon) {
        Monitor *m;

        if (mon == mons)
                mons = mons->next;
        else {
                for (m = mons; m && m->next != mon; m = m->next)
                        ;
                m->next = mon->next;
        }
        XUnmapWindow(dpy, mon->barwin);
        XDestroyWindow(dpy, mon->barwin);
        free(mon->pertag);
        free(mon);
}

void cleanupsystray(void) {
        Client *i;

        if (!systray)
                return;
        /* The embedded windows belong to other clients, not to dwm. */
        while ((i = systray->icons)) {
                XSelectInput(dpy, i->win, NoEventMask);
                XUnmapWindow(dpy, i->win);
                XReparentWindow(dpy, i->win, root, 0, 0);
                XRemoveFromSaveSet(dpy, i->win);
                XSetWindowBorderWidth(dpy, i->win, i->oldbw);
                setclientstate(i, WithdrawnState);
                removesystrayicon(i);
        }
        if (systray->win)
                XDestroyWindow(dpy, systray->win);
        free(systray);
        systray = NULL;
}

void selectionclear(XEvent *e) {
        if (systray && e->xselectionclear.selection == netatom[NetSystemTray] &&
            e->xselectionclear.window == systray->win) {
                cleanupsystray();
                drawbars();
        }
}

void clientmessage(XEvent *e) {
        XWindowAttributes wa;
        XClientMessageEvent *cme = &e->xclient;
        Client *c = wintoclient(cme->window);

        if (systray && cme->window == systray->win &&
            cme->message_type == netatom[NetSystemTrayOP]) {
                Window w = cme->data.l[2];
                if (cme->format != 32 || cme->data.l[1] != SYSTEM_TRAY_REQUEST_DOCK ||
                    !w || w == root || w == wmcheckwin || w == systray->win ||
                    wintoclient(w) || wintosystrayicon(w) ||
                    !XGetWindowAttributes(dpy, w, &wa) || wa.root != root ||
                    wa.class != InputOutput || wa.your_event_mask ||
                    (wa.all_event_masks & ResizeRedirectMask))
                        return;
                c = ecalloc(1, sizeof *c);
                c->win = w;
                c->oldbw = wa.border_width;
                c->next = systray->icons;
                systray->icons = c;
                XAddToSaveSet(dpy, w);
                XSelectInput(dpy, w, StructureNotifyMask | PropertyChangeMask | ResizeRedirectMask);
                XSetWindowBorderWidth(dpy, w, 0);
                XSetWindowBackground(dpy, w, scheme[SchemeSystray][ColBg].pixel);
                XReparentWindow(dpy, w, systray->win, 0, 0);
                sendevent(w, xatom[Xembed], NoEventMask, CurrentTime, XEMBED_EMBEDDED_NOTIFY,
                          0, systray->win, XEMBED_EMBEDDED_VERSION);
                updatesystrayiconstate(c);
                return;
        }
        if (!c)
                return;
        if (cme->message_type == netatom[NetWMState]) {
                if (cme->data.l[1] == netatom[NetWMFullscreen] ||
                    cme->data.l[2] == netatom[NetWMFullscreen])
                        setfullscreen(c, (cme->data.l[0] == 1 /* _NET_WM_STATE_ADD    */
                                          || (cme->data.l[0] == 2 /* _NET_WM_STATE_TOGGLE */ &&
                                              !c->isfullscreen)));
        } else if (cme->message_type == netatom[NetActiveWindow]) {
                if (c != selmon->sel && !c->isurgent)
                        seturgent(c, 1);
                if (c == selmon->sel)
                        return;
                // 若不是当前显示器 则跳转到对应显示器
                if (c->mon != selmon) {
                        focusmon(&(Arg){ .i = +1 });
                }
                // 若不是当前tag 则跳转到对应tag
                if (!ISVISIBLE(c)) {
                        view(&(Arg){ .ui = c->tags });
                }
        }
}

void configure(Client *c) {
        XConfigureEvent ce;

        ce.type = ConfigureNotify;
        ce.display = dpy;
        ce.event = c->win;
        ce.window = c->win;
        ce.x = c->x;
        ce.y = c->y;
        ce.width = c->w;
        ce.height = c->h;
        ce.border_width = c->bw;
        ce.above = None;
        ce.override_redirect = False;
        XSendEvent(dpy, c->win, False, StructureNotifyMask, (XEvent *)&ce);
}

void configurenotify(XEvent *e) {
        Monitor *m;
        Client *c;
        XConfigureEvent *ev = &e->xconfigure;
        int dirty;

        /* TODO: updategeom handling sucks, needs to be simplified */
        if (ev->window == root) {
                dirty = (sw != ev->width || sh != ev->height);
                sw = ev->width;
                sh = ev->height;
                if (updategeom() || dirty) {
                        drw_resize(drw, sw, bh);
                        updatebars();
                        for (m = mons; m; m = m->next) {
                                for (c = m->clients; c; c = c->next)
                                        if (c->isfullscreen)
                                                resizeclient(c, m->mx, m->my, m->mw, m->mh);
                                resizebarwin(m);
                        }
                        updatesystray();
                        focus(NULL);
                        arrange(NULL);
                }
        }
}

void configurerequest(XEvent *e) {
        Client *c;
        Monitor *m;
        XConfigureRequestEvent *ev = &e->xconfigurerequest;
        XWindowChanges wc;

        if ((c = wintoclient(ev->window))) {
                if (ev->value_mask & CWBorderWidth)
                        c->bw = ev->border_width;
                else if (c->isfloating) {
                        m = c->mon;
                        if (ev->value_mask & CWX) {
                                c->oldx = c->x;
                                c->x = m->mx + ev->x;
                        }
                        if (ev->value_mask & CWY) {
                                c->oldy = c->y;
                                c->y = m->my + ev->y;
                        }
                        if (ev->value_mask & CWWidth) {
                                c->oldw = c->w;
                                c->w = ev->width;
                        }
                        if (ev->value_mask & CWHeight) {
                                c->oldh = c->h;
                                c->h = ev->height;
                        }
                        if ((c->x + c->w) > m->mx + m->mw && c->isfloating)
                                c->x = m->mx +
                                       (m->mw / 2 - WIDTH(c) / 2); /* center in x direction */
                        if ((c->y + c->h) > m->my + m->mh && c->isfloating)
                                c->y = m->my +
                                       (m->mh / 2 - HEIGHT(c) / 2); /* center in y direction */
                        if ((ev->value_mask & (CWX | CWY)) &&
                            !(ev->value_mask & (CWWidth | CWHeight)))
                                configure(c);
                        if (ISVISIBLE(c))
                                XMoveResizeWindow(dpy, c->win, c->x, c->y, c->w, c->h);
                } else
                        configure(c);
        } else {
                wc.x = ev->x;
                wc.y = ev->y;
                wc.width = ev->width;
                wc.height = ev->height;
                wc.border_width = ev->border_width;
                wc.sibling = ev->above;
                wc.stack_mode = ev->detail;
                XConfigureWindow(dpy, ev->window, ev->value_mask, &wc);
        }
        XSync(dpy, False);
}

Monitor *createmon(void) {
        Monitor *m;
        unsigned int i;

        m = ecalloc(1, sizeof(Monitor));
        m->tagset[0] = m->tagset[1] = 1;
        m->mfact = mfact;
        m->nmaster = nmaster;
        m->showbar = showbar;
        m->topbar = topbar;
        m->lt[0] = &layouts[0];
        m->lt[1] = &layouts[1 % LENGTH(layouts)];
        snprintf(m->ltsymbol, sizeof m->ltsymbol, "%s", layouts[0].symbol);
        m->pertag = ecalloc(1, sizeof(Pertag));
        m->pertag->curtag = 1;

        for (i = 0; i <= LENGTH(tags); i++) {
                m->pertag->nmasters[i] = m->nmaster;
                m->pertag->mfacts[i] = m->mfact;

                m->pertag->ltidxs[i][0] = m->lt[0];
                m->pertag->ltidxs[i][1] = m->lt[1];
                m->pertag->sellts[i] = m->sellt;

                m->pertag->showbars[i] = m->showbar;
        }

        return m;
}

void destroynotify(XEvent *e) {
        Client *c;
        XDestroyWindowEvent *ev = &e->xdestroywindow;

        if ((c = wintoclient(ev->window)))
                unmanage(c, 1);
        else if ((c = wintosystrayicon(ev->window))) {
                removesystrayicon(c);
                updatesystray();
                drawbar(systraytomon());
        }
}

void detach(Client *c) {
        Client **tc;

        for (tc = &c->mon->clients; *tc && *tc != c; tc = &(*tc)->next)
                ;
        *tc = c->next;
}

void detachstack(Client *c) {
        Client **tc, *t;

        for (tc = &c->mon->stack; *tc && *tc != c; tc = &(*tc)->snext)
                ;
        *tc = c->snext;

        if (c == c->mon->sel) {
                for (t = c->mon->stack; t && !ISVISIBLE(t); t = t->snext)
                        ;
                c->mon->sel = t;
        }
}

Monitor *dirtomon(int dir) {
        Monitor *m = NULL;

        if (dir > 0) {
                if (!(m = selmon->next))
                        m = mons;
        } else if (selmon == mons)
                for (m = mons; m->next; m = m->next)
                        ;
        else
                for (m = mons; m->next != selmon; m = m->next)
                        ;
        return m;
}

void drawbar(Monitor *m) {
        int x, w, width, statusx, tasks = 0;
        unsigned int i, occ = 0, urg = 0, scm;
        Client *c;
        int boxw = 2;

        if (!m->showbar)
                return;
        width = barwidth(m);

        // 判断tag显示数量
        for (c = m->clients; c; c = c->next) {
                if (ISVISIBLE(c))
                        tasks++;
                occ |= c->tags == TAGMASK ? 0 : c->tags;
                if (c->isurgent)
                        urg |= c->tags;
        }

        // 绘制TAGS
        x = 0;

        for (i = 0; i < LENGTH(tags); i++) {
                /* do not draw vacant tags */
                if (!(occ & 1 << i || m->tagset[m->seltags] & 1 << i))
                        continue;

                w = TEXTW(tags[i]);
                drw_setscheme(
                        drw, scheme[m->tagset[m->seltags] & 1 << i ? SchemeSelTag : SchemeNormTag]);
                drw_text(drw, x, 0, w, bh, lrpad / 2, tags[i], urg & 1 << i);
                if (m->tagset[m->seltags] & 1 << i) {
                        drw_setscheme(drw, scheme[SchemeUnderline]);
                        if (w + lrpad > 4)
                                drw_rect(drw, x + 2, bh - boxw, w + lrpad - 4, boxw, 1, 0);
                }
                x += w;
        }

        // 绘制模式图标
        w = TEXTW(m->ltsymbol);
        drw_setscheme(drw, scheme[SchemeNorm]);
        x = drw_text(drw, x, 0, w, bh, lrpad / 2, m->ltsymbol, 0);

        // 绘制TASKS
        statusx = drawstatusbar(x, width);
        w = tasks ? MAX(0, statusx - x) / tasks : 0;

        for (c = m->clients; c; c = c->next) {
                // 判断是否需要绘制 && 判断颜色设置
                if (!ISVISIBLE(c))
                        continue;
                c->taskw = w;
                if (!w)
                        continue;
                if (m->sel == c)
                        scm = SchemeSel;
                else if (HIDDEN(c))
                        scm = SchemeHid;
                else
                        scm = SchemeNorm;
                drw_setscheme(drw, scheme[scm]);

                // 绘制TASK
                x = drw_text(drw, x, 0, w, bh, lrpad / 2, c->name, 0);
        }
        if (statusx > x) {
                drw_setscheme(drw, scheme[SchemeBarEmpty]);
                drw_rect(drw, x, 0, statusx - x, bh, 1, 1);
        }

        m->bt = tasks;
        drw_map(drw, m->barwin, 0, 0, width, bh);

        resizebarwin(m);
}

void drawbars(void) {
        Monitor *m;

        for (m = mons; m; m = m->next)
                drawbar(m);
}

int drawstatusbar(int left, int right) {
        StatusBar status;
        int start = parsestatusbar(&status, left, right), x = start;
        Clr local[2];

        drw_setscheme(drw, local);
        for (size_t i = 0; i < status.count; i++) {
                const StatusSpan *span = &status.spans[i];
                int fg = drw_clr_create(drw, &local[ColFg], span->fg);
                int bg = drw_clr_create(drw, &local[ColBg], span->bg);
                if (!fg)
                        local[ColFg] = scheme[SchemeNorm][ColFg];
                if (!bg)
                        local[ColBg] = scheme[SchemeNorm][ColBg];
                drw_text(drw, x, 0, span->w, bh, 0, span->text, 0);
                x += span->w;
                if (fg)
                        drw_clr_free(drw, &local[ColFg]);
                if (bg)
                        drw_clr_free(drw, &local[ColBg]);
        }
        drw_setscheme(drw, scheme[SchemeNorm]);
        return start;
}

void clickstatusbar(const Arg *arg) {
        static const char allowed[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                      "abcdefghijklmnopqrstuvwxyz0123456789_-";
        static long long lastclick;
        const StatusBar *status = arg->v;
        char *button, *signal = NULL;
        int offset = arg->i;
        struct timeval tv;

        if (!status || offset <= 0)
                return;
        for (size_t i = 0; i < status->count; i++) {
                if (offset <= status->spans[i].w) {
                        signal = status->spans[i].signal;
                        break;
                }
                offset -= status->spans[i].w;
        }
        if (!signal || !*signal || strlen(signal) >= 20 || signal[strspn(signal, allowed)])
                return;
        switch (arg->ui) {
        case Button1: button = "L"; break;
        case Button2: button = "M"; break;
        case Button3: button = "R"; break;
        case Button4: button = "U"; break;
        case Button5: button = "D"; break;
        default: return;
        }

        if (gettimeofday(&tv, NULL) < 0)
                return;
        long long now = tv.tv_sec * 1000LL + tv.tv_usec / 1000;
        if (now - lastclick < 100)
                return;
        lastclick = now;
        char *argv[] = { "dwm_statusbar", signal, button, NULL };
        spawn(&(Arg){ .v = argv });
}

void enternotify(XEvent *e) {
        Client *c;
        Monitor *m;
        XCrossingEvent *ev = &e->xcrossing;

        if ((ev->mode != NotifyNormal || ev->detail == NotifyInferior) && ev->window != root)
                return;
        c = wintoclient(ev->window);
        m = c ? c->mon : wintomon(ev->window);
        if (m != selmon) {
                unfocus(selmon->sel, 1);
                selmon = m;
        } else if (!c || c == selmon->sel)
                return;
        focus(c);
}

void expose(XEvent *e) {
        Monitor *m;
        XExposeEvent *ev = &e->xexpose;

        if (ev->count == 0 && (m = wintomon(ev->window))) {
                drawbar(m);
                if (m == selmon)
                        updatesystray();
        }
}

void focus(Client *c) {
        if (!c || !ISVISIBLE(c) || HIDDEN(c))
                for (c = selmon->stack; c && (!ISVISIBLE(c) || HIDDEN(c)); c = c->snext)
                        ;
        if (selmon->sel && selmon->sel != c)
                unfocus(selmon->sel, 0);
        if (c) {
                if (c->mon != selmon)
                        selmon = c->mon;
                if (c->isurgent)
                        seturgent(c, 0);
                detachstack(c);
                attachstack(c);
                grabbuttons(c, 1);
                XSetWindowBorder(
                        dpy, c->win,
                        scheme[c->isglobal ? SchemeSelGlobal : SchemeSel][ColBorder].pixel);
                setfocus(c);
        } else {
                XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
                XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
        }
        selmon->sel = c;
        drawbars();
}

/* there are some broken focus acquiring clients needing extra handling */
void focusin(XEvent *e) {
        XFocusChangeEvent *ev = &e->xfocus;

        if (selmon->sel && ev->window != selmon->sel->win)
                setfocus(selmon->sel);
}

void focusmon(const Arg *arg) {
        Monitor *m;

        if (!mons->next)
                return;
        if ((m = dirtomon(arg->i)) == selmon)
                return;
        unfocus(selmon->sel, 0);
        selmon = m;
        focus(NULL);
        pointerfocuswin(NULL);
}

void focusstack(const Arg *arg) {
        Client *c, *first = NULL, *last = NULL, *prev = NULL, *next = NULL;
        Client *current = selmon->sel ? selmon->sel : selmon->clients;
        int issingle = issinglewin(NULL);

        for (c = selmon->clients; c; c = c->next) {
                if (!ISVISIBLE(c) || (!issingle && HIDDEN(c)))
                        continue;
                if (!first)
                        first = c;
                if (c == current)
                        prev = last;
                if (last == current)
                        next = c;
                last = c;
        }
        if (!first)
                return;
        if (arg && arg->i == -1)
                c = prev ? prev : last;
        else
                c = next ? next : first;

        if (issingle)
                hideotherwins(&(Arg){ .v = c });
        else {
                pointerfocuswin(c);
                restack(selmon);
        }
}

void pointerfocuswin(Client *c) {
        if (c) {
                XWarpPointer(dpy, None, root, 0, 0, 0, 0, c->x + c->w / 2, c->y + c->h / 2);
                focus(c);
        } else
                XWarpPointer(dpy, None, root, 0, 0, 0, 0, selmon->wx + selmon->ww / 3,
                             selmon->wy + selmon->wh / 2);
}

void pointerclient(Client *c) {
        if (c) {
                XWarpPointer(dpy, None, root, 0, 0, 0, 0, c->x + c->w / 2, c->y + c->h / 2);
                focus(c);
        } else
                XWarpPointer(dpy, None, root, 0, 0, 0, 0, selmon->wx + selmon->ww / 3,
                             selmon->wy + selmon->wh / 2);
}

/* Format 32 properties are returned as an array of longs by Xlib. */
long getprop32(Window w, Atom prop, Atom type, unsigned int index, long fallback) {
        int format;
        unsigned long n, extra;
        unsigned char *p = NULL;
        Atom actual;

        if (XGetWindowProperty(dpy, w, prop, 0L, index + 1, False, type, &actual, &format,
                               &n, &extra, &p) == Success &&
            actual == type && format == 32 && n > index && p)
                fallback = ((long *)p)[index];
        if (p)
                XFree(p);
        return fallback;
}

int getrootptr(int *x, int *y) {
        int di;
        unsigned int dui;
        Window dummy;

        return XQueryPointer(dpy, root, &dummy, &dummy, x, y, &di, &di, &dui);
}

long getstate(Window w) {
        return getprop32(w, wmatom[WMState], wmatom[WMState], 0, -1);
}

unsigned int getsystraywidth(void) {
        int w = 0, limit;
        Client *i;

        if (!systray)
                return 0;
        /* Reserve at least one pixel for the bar; only count complete icon slots. */
        limit = systraytomon()->ww - 2 * sp - (int)systrayspadding - 1;
        for (i = systray->icons; i; i = i->next) {
                if (!i->tags)
                        continue;
                if (w + bh + 2 * (int)systrayspacing > limit)
                        break;
                w += bh + systrayspacing;
        }
        return w ? w + systrayspacing : 0;
}

int gettextprop(Window w, Atom atom, char *text, unsigned int size) {
        char **list = NULL;
        int n;
        XTextProperty name;

        if (!text || size == 0)
                return 0;
        text[0] = '\0';
        if (!XGetTextProperty(dpy, w, &name, atom))
                return 0;
        if (name.value && name.nitems && name.format == 8) {
                if (name.encoding == XA_STRING) {
                        size_t len = MIN(name.nitems, size - 1);
                        memcpy(text, name.value, len);
                        text[len] = '\0';
                } else {
                        if (XmbTextPropertyToTextList(dpy, &name, &list, &n) >= Success &&
                            list && n > 0 && *list)
                                snprintf(text, size, "%s", *list);
                        if (list)
                                XFreeStringList(list);
                }
        }
        XFree(name.value);
        return text[0] != '\0';
}

void grabbuttons(Client *c, int focused) {
        updatenumlockmask();
        {
                unsigned int i, j;
                unsigned int modifiers[] = { 0, LockMask, numlockmask, numlockmask | LockMask };
                XUngrabButton(dpy, AnyButton, AnyModifier, c->win);
                if (!focused)
                        XGrabButton(dpy, AnyButton, AnyModifier, c->win, False, BUTTONMASK,
                                    GrabModeSync, GrabModeSync, None, None);
                for (i = 0; i < LENGTH(buttons); i++)
                        if (buttons[i].click == ClkClientWin)
                                for (j = 0; j < LENGTH(modifiers); j++)
                                        XGrabButton(dpy, buttons[i].button,
                                                    buttons[i].mask | modifiers[j], c->win, False,
                                                    BUTTONMASK, GrabModeAsync, GrabModeSync, None,
                                                    None);
        }
}

void grabkeys(void) {
        updatenumlockmask();
        {
                unsigned int i, j;
                unsigned int modifiers[] = { 0, LockMask, numlockmask, numlockmask | LockMask };
                KeyCode code;

                XUngrabKey(dpy, AnyKey, AnyModifier, root);
                for (i = 0; i < LENGTH(keys); i++)
                        if ((code = XKeysymToKeycode(dpy, keys[i].keysym)))
                                for (j = 0; j < LENGTH(modifiers); j++)
                                        XGrabKey(dpy, code, keys[i].mod | modifiers[j], root, True,
                                                 GrabModeAsync, GrabModeAsync);
        }
}

static void removehidden(Client *c) {
        Client **link;

        for (link = &hiddenstack; *link && *link != c; link = &(*link)->hnext)
                ;
        if (*link) {
                *link = c->hnext;
                c->hnext = NULL;
        }
}

static void pushhidden(Client *c) {
        removehidden(c);
        c->hnext = hiddenstack;
        hiddenstack = c;
}

void hide(Client *c) {
        if (!c || HIDDEN(c))
                return;

        Window w = c->win;
        XWindowAttributes ra, ca;

        // more or less taken directly from blackbox's hide() function
        XGrabServer(dpy);
        if (!XGetWindowAttributes(dpy, root, &ra) || !XGetWindowAttributes(dpy, w, &ca)) {
                XUngrabServer(dpy);
                return;
        }
        // prevent UnmapNotify events
        XSelectInput(dpy, root, ra.your_event_mask & ~SubstructureNotifyMask);
        XSelectInput(dpy, w, ca.your_event_mask & ~StructureNotifyMask);
        XUnmapWindow(dpy, w);
        setclientstate(c, IconicState);
        XSelectInput(dpy, root, ra.your_event_mask);
        XSelectInput(dpy, w, ca.your_event_mask);
        XUngrabServer(dpy);

        pushhidden(c);
        focus(c->snext);
        arrange(c->mon);
}

void hideotherwins(const Arg *arg) {
        Client *c = (Client *)arg->v, *tc = NULL;
        for (tc = selmon->clients; tc; tc = tc->next)
                if (tc != c && ISVISIBLE(tc))
                        hide(tc);
        show(c);
        focus(c);
}

void togglemonocle(const Arg *arg) {
        Client *c;
        if (issinglewin(NULL) || !selmon->sel) {
                for (c = selmon->clients; c; c = c->next)
                        if (ISVISIBLE(c))
                                show(c);
        } else {
                hideotherwins(&(Arg){ .v = selmon->sel });
        }
}

void incnmaster(const Arg *arg) {
        int nmaster = selmon->nmaster + arg->i;
        if (selmon->bt <= 1)
                nmaster = 1;
        else if (nmaster > 3)
                nmaster = 1;
        selmon->nmaster = selmon->pertag->nmasters[selmon->pertag->curtag] = MAX(nmaster, 1);
        arrange(selmon);
}

#ifdef XINERAMA
static int isuniquegeom(XineramaScreenInfo *unique, size_t n, XineramaScreenInfo *info) {
        while (n--)
                if (unique[n].x_org == info->x_org && unique[n].y_org == info->y_org &&
                    unique[n].width == info->width && unique[n].height == info->height)
                        return 0;
        return 1;
}
#endif /* XINERAMA */

void keypress(XEvent *e) {
        unsigned int i;
        KeySym keysym;
        XKeyEvent *ev;

        ev = &e->xkey;
        keysym = XkbKeycodeToKeysym(dpy, (KeyCode)ev->keycode, 0, 0);
        for (i = 0; i < LENGTH(keys); i++)
                if (keysym == keys[i].keysym && CLEANMASK(keys[i].mod) == CLEANMASK(ev->state) &&
                    keys[i].func)
                        keys[i].func(&(keys[i].arg));
}

void killclient(const Arg *arg) {
        Client *c;
        int n = 0;

        if (!selmon->sel)
                return;
        if (!sendevent(selmon->sel->win, wmatom[WMDelete], NoEventMask, wmatom[WMDelete],
                       CurrentTime, 0, 0, 0)) {
                XGrabServer(dpy);
                XSetErrorHandler(xerrordummy);
                XSetCloseDownMode(dpy, DestroyAll);
                XKillClient(dpy, selmon->sel->win);
                XSync(dpy, False);
                XSetErrorHandler(xerror);
                XUngrabServer(dpy);
        }
        for (c = selmon->clients; c; c = c->next)
                if (ISVISIBLE(c) && !HIDDEN(c))
                        n++;
        if (n <= 1)
                focusstack(NULL);
}

void forcekillclient(const Arg *arg) {
        Client *c = selmon->sel;
        if (!c)
                return;
        killclient(arg); /* may focus another previously hidden client */
        unmanage(c, 1);
}

void managefloating(Client *c) {
        Client *tc;
        int d1 = 0, d2 = 0, tx, ty;
        int tryed = 0;
        while (tryed++ < 10) {
                int dw, dh, existed = 0;
                dw = (c->mon->ww / 20) * d1, dh = (c->mon->wh / 20) * d2;
                tx = c->x + dw, ty = c->y + dh;
                for (tc = c->mon->clients; tc; tc = tc->next) {
                        if (ISVISIBLE(tc) && !HIDDEN(tc) && tc != c && tc->x == tx && tc->y == ty) {
                                existed = 1;
                                break;
                        }
                }
                if (!existed) {
                        c->x = tx;
                        c->y = ty;
                        break;
                } else {
                        while (d1 == 0)
                                d1 = rand() % 7 - 3;
                        while (d2 == 0)
                                d2 = rand() % 7 - 3;
                }
        }
}

void manage(Window w, XWindowAttributes *wa) {
        Client *c, *t = NULL;
        Window trans = None;
        XWindowChanges wc;

        c = ecalloc(1, sizeof(Client));
        c->win = w;
        /* geometry */
        c->x = c->oldx = wa->x;
        c->y = c->oldy = wa->y;
        c->w = c->oldw = wa->width;
        c->h = c->oldh = wa->height;
        c->oldbw = wa->border_width;
        c->bw = borderpx;

        updatetitle(c);
        if (XGetTransientForHint(dpy, w, &trans) && (t = wintoclient(trans))) {
                c->mon = t->mon;
                c->tags = t->tags;
        } else {
                c->mon = selmon;
                applyrules(c);
        }
        wc.border_width = c->bw;

        if (c->x + WIDTH(c) > c->mon->mx + c->mon->mw)
                c->x = c->mon->mx + c->mon->mw - WIDTH(c);
        if (c->y + HEIGHT(c) > c->mon->my + c->mon->mh)
                c->y = c->mon->my + c->mon->mh - HEIGHT(c);
        c->x = MAX(c->x, c->mon->mx);
        /* only fix client y-offset, if the client center might cover the bar */
        c->y = MAX(c->y, ((c->mon->by == c->mon->my) && (c->x + (c->w / 2) >= c->mon->wx) &&
                          (c->x + (c->w / 2) < c->mon->wx + c->mon->ww)) ?
                                 bh :
                                 c->mon->my);

        if (c->isfloating) {
                if (c->x == 0 && c->y == 0) {
                        c->x = c->mon->wx + (c->mon->ww - c->w) / 2;
                        c->y = c->mon->wy + (c->mon->wh - c->h) / 2;
                }
                managefloating(c);
        }

        XConfigureWindow(dpy, w, CWBorderWidth, &wc);
        XSetWindowBorder(dpy, w, scheme[SchemeNorm][ColBorder].pixel);
        configure(c); /* propagates border_width, if size doesn't change */
        updatewindowtype(c);
        updatesizehints(c);
        updatewmhints(c);
        XSelectInput(dpy, w,
                     EnterWindowMask | FocusChangeMask | PropertyChangeMask | StructureNotifyMask);
        grabbuttons(c, 0);
        if (!c->isfloating)
                c->isfloating = c->oldstate = trans != None || c->isfixed;
        if (c->isfloating)
                XRaiseWindow(dpy, c->win);
        attach(c);
        attachstack(c);
        XChangeProperty(dpy, root, netatom[NetClientList], XA_WINDOW, 32, PropModeAppend,
                        (unsigned char *)&(c->win), 1);
        XMoveResizeWindow(dpy, c->win, c->x + 2 * sw, c->y, c->w,
                          c->h); /* some windows require this */
        int iconic = HIDDEN(c);
        if (iconic)
                pushhidden(c);
        else {
                setclientstate(c, NormalState);
                if (c->mon == selmon)
                        unfocus(selmon->sel, 0);
                c->mon->sel = c;
        }
        arrange(c->mon);
        if (!iconic)
                XMapWindow(dpy, c->win);
        focus(NULL);
}

void mappingnotify(XEvent *e) {
        XMappingEvent *ev = &e->xmapping;

        XRefreshKeyboardMapping(ev);
        if (ev->request == MappingKeyboard)
                grabkeys();
}

void maprequest(XEvent *e) {
        static XWindowAttributes wa;
        XMapRequestEvent *ev = &e->xmaprequest;
        if (wintosystrayicon(ev->window)) {
                updatesystray();
                return;
        }

        if (!XGetWindowAttributes(dpy, ev->window, &wa))
                return;
        if (wa.override_redirect)
                return;
        if (!wintoclient(ev->window))
                manage(ev->window, &wa);
}

void motionnotify(XEvent *e) {
        static Monitor *mon = NULL;
        Monitor *m;
        XMotionEvent *ev = &e->xmotion;

        if (ev->window != root)
                return;
        if ((m = recttomon(ev->x_root, ev->y_root, 1, 1)) != mon && mon) {
                unfocus(selmon->sel, 1);
                selmon = m;
                focus(NULL);
        }
        mon = m;
}

void movemouse(const Arg *arg) {
        int x, y, ocx, ocy, nx, ny;
        Client *c;
        Monitor *m;
        XEvent ev;
        Time lasttime = 0;

        if (!(c = selmon->sel))
                return;
        if (c->isfullscreen) /* no support moving fullscreen windows by mouse */
                return;
        restack(selmon);
        ocx = c->x;
        ocy = c->y;
        if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync, None,
                         cursor[CurMove]->cursor, CurrentTime) != GrabSuccess)
                return;
        if (!getrootptr(&x, &y)) {
                XUngrabPointer(dpy, CurrentTime);
                return;
        }
        do {
                XMaskEvent(dpy, MOUSEMASK | ExposureMask | SubstructureRedirectMask, &ev);
                switch (ev.type) {
                case ConfigureRequest:
                case Expose:
                case MapRequest:
                        handler[ev.type](&ev);
                        break;
                case MotionNotify:
                        if ((ev.xmotion.time - lasttime) <= (1000 / 120))
                                continue;
                        lasttime = ev.xmotion.time;

                        nx = ocx + (ev.xmotion.x - x);
                        ny = ocy + (ev.xmotion.y - y);
                        if (abs(selmon->wx - nx) < snap)
                                nx = selmon->wx;
                        else if (abs((selmon->wx + selmon->ww) - (nx + WIDTH(c))) < snap)
                                nx = selmon->wx + selmon->ww - WIDTH(c);
                        if (abs(selmon->wy - ny) < snap)
                                ny = selmon->wy;
                        else if (abs((selmon->wy + selmon->wh) - (ny + HEIGHT(c))) < snap)
                                ny = selmon->wy + selmon->wh - HEIGHT(c);
                        if (!c->isfloating && (abs(nx - c->x) > snap || abs(ny - c->y) > snap)) {
                                c->isfloating = 1;
                                arrange(selmon);
                                if (ev.xmotion.x - nx < c->w / 2 && ev.xmotion.y - ny < c->h / 2 &&
                                    (c->w > selmon->ww * 0.5 || c->h > selmon->wh * 0.5)) {
                                        resize(c, nx, ny, c->w > selmon->ww * 0.5 ? c->w / 2 : c->w,
                                               c->h > selmon->wh * 0.5 ? c->h / 2 : c->h, 0);
                                        break;
                                }
                        }
                        if (c->isfloating)
                                resize(c, nx, ny, c->w, c->h, 1);
                        break;
                }
        } while (ev.type != ButtonRelease);
        XUngrabPointer(dpy, CurrentTime);
        if ((m = recttomon(c->x, c->y, c->w, c->h)) != selmon) {
                sendmon(c, m);
                selmon = m;
                focus(NULL);
        }
}

void movewin(const Arg *arg) {
        Client *c, *tc;
        int nx, ny;
        int buttom, top, left, right, tar;
        c = selmon->sel;
        if (!c || c->isfullscreen)
                return;
        if (!c->isfloating)
                togglefloating(NULL);
        nx = c->x;
        ny = c->y;
        switch (arg->ui) {
        case UP:
                tar = -99999;
                top = c->y;
                ny -= c->mon->wh / 4;
                for (tc = c->mon->clients; tc; tc = tc->next) {
                        // 若浮动tc c的顶边会穿过tc的底边
                        if (!ISVISIBLE(tc) || !tc->isfloating || tc == c)
                                continue;
                        if (c->x + WIDTH(c) < tc->x || c->x > tc->x + WIDTH(tc))
                                continue;
                        buttom = tc->y + HEIGHT(tc) + gappi;
                        if (top > buttom && ny < buttom) {
                                tar = MAX(tar, buttom);
                        };
                }
                ny = tar == -99999 ? ny : tar;
                ny = MAX(ny, c->mon->wy + gappo);
                break;
        case DOWN:
                tar = 99999;
                buttom = c->y + HEIGHT(c);
                ny += c->mon->wh / 4;
                for (tc = c->mon->clients; tc; tc = tc->next) {
                        // 若浮动tc c的底边会穿过tc的顶边
                        if (!ISVISIBLE(tc) || !tc->isfloating || tc == c)
                                continue;
                        if (c->x + WIDTH(c) < tc->x || c->x > tc->x + WIDTH(tc))
                                continue;
                        top = tc->y - gappi;
                        if (buttom < top && (ny + HEIGHT(c)) > top) {
                                tar = MIN(tar, top - HEIGHT(c));
                        };
                }
                ny = tar == 99999 ? ny : tar;
                ny = MIN(ny, c->mon->wy + c->mon->wh - gappo - HEIGHT(c));
                break;
        case LEFT:
                tar = -99999;
                left = c->x;
                nx -= c->mon->ww / 6;
                for (tc = c->mon->clients; tc; tc = tc->next) {
                        // 若浮动tc c的左边会穿过tc的右边
                        if (!ISVISIBLE(tc) || !tc->isfloating || tc == c)
                                continue;
                        if (c->y + HEIGHT(c) < tc->y || c->y > tc->y + HEIGHT(tc))
                                continue;
                        right = tc->x + WIDTH(tc) + gappi;
                        if (left > right && nx < right) {
                                tar = MAX(tar, right);
                        };
                }
                nx = tar == -99999 ? nx : tar;
                nx = MAX(nx, c->mon->wx + gappo);
                break;
        case RIGHT:
                tar = 99999;
                right = c->x + WIDTH(c);
                nx += c->mon->ww / 6;
                for (tc = c->mon->clients; tc; tc = tc->next) {
                        // 若浮动tc c的右边会穿过tc的左边
                        if (!ISVISIBLE(tc) || !tc->isfloating || tc == c)
                                continue;
                        if (c->y + HEIGHT(c) < tc->y || c->y > tc->y + HEIGHT(tc))
                                continue;
                        left = tc->x - gappi;
                        if (right < left && (nx + WIDTH(c)) > left) {
                                tar = MIN(tar, left - WIDTH(c));
                        };
                }
                nx = tar == 99999 ? nx : tar;
                nx = MIN(nx, c->mon->wx + c->mon->ww - gappo - WIDTH(c));
                break;
        }
        resize(c, nx, ny, c->w, c->h, 1);
        pointerfocuswin(c);
        restack(selmon);
}

void resizewin(const Arg *arg) {
        Client *c, *tc;
        int nh, nw;
        int buttom, top, left, right, tar;
        c = selmon->sel;
        if (!c || c->isfullscreen)
                return;
        if (!c->isfloating)
                togglefloating(NULL);
        nw = c->w;
        nh = c->h;
        switch (arg->ui) {
        case H_EXPAND: // 右
                tar = 99999;
                right = c->x + WIDTH(c);
                nw += selmon->ww / 16;
                for (tc = c->mon->clients; tc; tc = tc->next) {
                        // 若浮动tc c的右边会穿过tc的左边
                        if (!ISVISIBLE(tc) || !tc->isfloating || tc == c)
                                continue;
                        if (c->y + HEIGHT(c) < tc->y || c->y > tc->y + HEIGHT(tc))
                                continue;
                        left = tc->x - gappi;
                        if (right < left && (c->x + nw) > left) {
                                tar = MIN(tar, left - c->x - 2 * c->bw);
                        };
                }
                nw = tar == 99999 ? nw : tar;
                if (c->x + nw + gappo + 2 * c->bw > selmon->wx + selmon->ww)
                        nw = selmon->wx + selmon->ww - c->x - gappo - 2 * c->bw;
                break;
        case H_REDUCE: // 左
                nw -= selmon->ww / 16;
                nw = MAX(nw, selmon->ww / 10);
                break;
        case V_EXPAND: // 下
                tar = -99999;
                buttom = c->y + HEIGHT(c);
                nh += selmon->wh / 8;
                for (tc = c->mon->clients; tc; tc = tc->next) {
                        // 若浮动tc c的底边会穿过tc的顶边
                        if (!ISVISIBLE(tc) || !tc->isfloating || tc == c)
                                continue;
                        if (c->x + WIDTH(c) < tc->x || c->x > tc->x + WIDTH(tc))
                                continue;
                        top = tc->y - gappi;
                        if (buttom < top && (c->y + nh) > top) {
                                tar = MAX(tar, top - c->y - 2 * c->bw);
                        };
                }
                nh = tar == -99999 ? nh : tar;
                if (c->y + nh + gappo + 2 * c->bw > selmon->wy + selmon->wh)
                        nh = selmon->wy + selmon->wh - c->y - gappo - 2 * c->bw;
                break;
        case V_REDUCE: // 上
                nh -= selmon->wh / 8;
                nh = MAX(nh, selmon->wh / 10);
                break;
        }
        resize(c, c->x, c->y, nw, nh, 1);
        XWarpPointer(dpy, None, root, 0, 0, 0, 0, c->x + c->w - 2 * c->bw, c->y + c->h - 2 * c->bw);
        restack(selmon);
}

Client *nexttiled(Client *c) {
        for (; c && (c->isfloating || !ISVISIBLE(c) || HIDDEN(c)); c = c->next)
                ;
        return c;
}

void pop(Client *c) {
        detach(c);
        c->next = c->mon->clients;
        c->mon->clients = c;
        focus(c);
        arrange(c->mon);
        pointerfocuswin(c);
}

void propertynotify(XEvent *e) {
        Client *c;
        Window trans;
        XPropertyEvent *ev = &e->xproperty;

        if ((c = wintosystrayicon(ev->window))) {
                if (ev->atom == xatom[XembedInfo])
                        updatesystrayiconstate(c);
                return;
        }
        if ((ev->window == root) && (ev->atom == XA_WM_NAME))
                updatestatus();
        else if (ev->state == PropertyDelete)
                return; /* ignore */
        else if ((c = wintoclient(ev->window))) {
                switch (ev->atom) {
                default:
                        break;
                case XA_WM_TRANSIENT_FOR:
                        if (!c->isfloating && (XGetTransientForHint(dpy, c->win, &trans)) &&
                            (c->isfloating = (wintoclient(trans)) != NULL))
                                arrange(c->mon);
                        break;
                case XA_WM_NORMAL_HINTS:
                        updatesizehints(c);
                        break;
                case XA_WM_HINTS:
                        updatewmhints(c);
                        drawbars();
                        break;
                }
                if (ev->atom == XA_WM_NAME || ev->atom == netatom[NetWMName]) {
                        updatetitle(c);
                        if (c == c->mon->sel)
                                drawbar(c->mon);
                }
                if (ev->atom == netatom[NetWMWindowType])
                        updatewindowtype(c);
        }
}

void quit(const Arg *arg) {
        running = 0;
}

Monitor *recttomon(int x, int y, int w, int h) {
        Monitor *m, *r = selmon;
        int a, area = 0;

        for (m = mons; m; m = m->next)
                if ((a = INTERSECT(x, y, w, h, m)) > area) {
                        area = a;
                        r = m;
                }
        return r;
}

void removesystrayicon(Client *i) {
        Client **ii;

        if (!systray || !i)
                return;
        for (ii = &systray->icons; *ii && *ii != i; ii = &(*ii)->next)
                ;
        if (*ii) {
                *ii = i->next;
                free(i);
        }
}

void resize(Client *c, int x, int y, int w, int h, int interact) {
        if (applysizehints(c, &x, &y, &w, &h, interact)) {
                resizeclient(c, x, y, w, h);
        }
}

void resizebarwin(Monitor *m) {
        XMoveResizeWindow(dpy, m->barwin, m->wx + sp, m->by + vp, barwidth(m), bh);
}

void resizeclient(Client *c, int x, int y, int w, int h) {
        XWindowChanges wc;

        c->oldx = c->x;
        c->x = wc.x = x;
        c->oldy = c->y;
        c->y = wc.y = y;
        c->oldw = c->w;
        c->w = wc.width = w;
        c->oldh = c->h;
        c->h = wc.height = h;
        wc.border_width = c->bw;

        if (((nexttiled(c->mon->clients) == c && !nexttiled(c->next))) && !c->isfullscreen &&
            !c->isfloating) {
                c->w = wc.width += c->bw * 2;
                c->h = wc.height += c->bw * 2;
                wc.border_width = 0;
        }
        XConfigureWindow(dpy, c->win, CWX | CWY | CWWidth | CWHeight | CWBorderWidth, &wc);
        configure(c);
        XSync(dpy, False);
}

void resizemouse(const Arg *arg) {
        int ocx, ocy, nw, nh;
        Client *c;
        Monitor *m;
        XEvent ev;
        Time lasttime = 0;

        if (!(c = selmon->sel))
                return;
        if (c->isfullscreen) /* no support resizing fullscreen windows by mouse */
                return;
        restack(selmon);
        ocx = c->x;
        ocy = c->y;
        if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync, None,
                         cursor[CurResize]->cursor, CurrentTime) != GrabSuccess)
                return;
        XWarpPointer(dpy, None, c->win, 0, 0, 0, 0, c->w + c->bw - 1, c->h + c->bw - 1);
        do {
                XMaskEvent(dpy, MOUSEMASK | ExposureMask | SubstructureRedirectMask, &ev);
                switch (ev.type) {
                case ConfigureRequest:
                case Expose:
                case MapRequest:
                        handler[ev.type](&ev);
                        break;
                case MotionNotify:
                        if ((ev.xmotion.time - lasttime) <= (1000 / 120))
                                continue;
                        lasttime = ev.xmotion.time;

                        nw = MAX(ev.xmotion.x - ocx - 2 * c->bw + 1, 1);
                        nh = MAX(ev.xmotion.y - ocy - 2 * c->bw + 1, 1);
                        if (c->mon->wx + nw >= selmon->wx &&
                            c->mon->wx + nw <= selmon->wx + selmon->ww &&
                            c->mon->wy + nh >= selmon->wy &&
                            c->mon->wy + nh <= selmon->wy + selmon->wh) {
                                if (!c->isfloating &&
                                    (abs(nw - c->w) > snap || abs(nh - c->h) > snap)) {
                                        c->isfloating = 1;
                                        arrange(selmon);
                                }
                        }
                        if (c->isfloating)
                                resize(c, c->x, c->y, nw, nh, 1);
                        break;
                }
        } while (ev.type != ButtonRelease);
        XWarpPointer(dpy, None, c->win, 0, 0, 0, 0, c->w + c->bw - 1, c->h + c->bw - 1);
        XUngrabPointer(dpy, CurrentTime);
        while (XCheckMaskEvent(dpy, EnterWindowMask, &ev))
                ;
        if ((m = recttomon(c->x, c->y, c->w, c->h)) != selmon) {
                sendmon(c, m);
                selmon = m;
                focus(NULL);
        }
}

void resizerequest(XEvent *e) {
        if (wintosystrayicon(e->xresizerequest.window))
                updatesystray();
}

void restack(Monitor *m) {
        Client *c;
        XEvent ev;
        XWindowChanges wc;

        drawbar(m);
        if (!m->sel)
                return;
        if (m->sel->isfloating)
                XRaiseWindow(dpy, m->sel->win);
        wc.stack_mode = Below;
        wc.sibling = m->barwin;
        for (c = m->stack; c; c = c->snext)
                if (!c->isfloating && ISVISIBLE(c)) {
                        XConfigureWindow(dpy, c->win, CWSibling | CWStackMode, &wc);
                        wc.sibling = c->win;
                }
        XSync(dpy, False);
        while (XCheckMaskEvent(dpy, EnterWindowMask, &ev))
                ;
}

void run(void) {
        XEvent ev;
        /* main event loop */
        XSync(dpy, False);
        while (running && !XNextEvent(dpy, &ev))
                if (ev.type < LASTEvent && handler[ev.type])
                        handler[ev.type](&ev); /* call handler */
}

void runAutostart(void) {
        if (dwmroot())
                spawn(&(Arg)SHCMD(autostartscript));
}

void scan(void) {
        unsigned int i, num;
        Window d1, d2, *wins = NULL;
        XWindowAttributes wa;

        if (XQueryTree(dpy, root, &d1, &d2, &wins, &num)) {
                for (i = 0; i < num; i++) {
                        if (!XGetWindowAttributes(dpy, wins[i], &wa) || wa.override_redirect ||
                            XGetTransientForHint(dpy, wins[i], &d1))
                                continue;
                        if (wa.map_state == IsViewable || getstate(wins[i]) == IconicState)
                                manage(wins[i], &wa);
                }
                for (i = 0; i < num; i++) { /* now the transients */
                        if (!XGetWindowAttributes(dpy, wins[i], &wa) || wa.override_redirect)
                                continue;
                        if (XGetTransientForHint(dpy, wins[i], &d1) &&
                            (wa.map_state == IsViewable || getstate(wins[i]) == IconicState))
                                manage(wins[i], &wa);
                }
                if (wins)
                        XFree(wins);
        }
}

void sendmon(Client *c, Monitor *m) {
        if (c->mon == m)
                return;
        unfocus(c, 1);
        detach(c);
        detachstack(c);
        c->mon = m;
        c->tags = m->tagset[m->seltags]; /* assign tags of target monitor */
        attach(c);
        attachstack(c);
        focus(NULL);
        arrange(NULL);
}

void setclientstate(Client *c, long state) {
        long data[] = { state, None };

        XChangeProperty(dpy, c->win, wmatom[WMState], wmatom[WMState], 32, PropModeReplace,
                        (unsigned char *)data, 2);
}

void tagtoleft(const Arg *arg) {
        if (selmon->sel != NULL &&
            __builtin_popcount(selmon->tagset[selmon->seltags] & TAGMASK) == 1 &&
            selmon->tagset[selmon->seltags] > 1) {
                tag(&(Arg){ .ui = selmon->tagset[selmon->seltags] >> 1 });
        }
}

void tagtoright(const Arg *arg) {
        if (selmon->sel != NULL &&
            __builtin_popcount(selmon->tagset[selmon->seltags] & TAGMASK) == 1 &&
            selmon->tagset[selmon->seltags] & (TAGMASK >> 1)) {
                tag(&(Arg){ .ui = selmon->tagset[selmon->seltags] << 1 });
        }
}

int sendevent(Window w, Atom proto, int mask, long d0, long d1, long d2, long d3, long d4) {
        int n;
        Atom *protocols, mt;
        int exists = 0;
        XEvent ev;

        if (proto == wmatom[WMTakeFocus] || proto == wmatom[WMDelete]) {
                mt = wmatom[WMProtocols];
                if (XGetWMProtocols(dpy, w, &protocols, &n)) {
                        while (!exists && n--)
                                exists = protocols[n] == proto;
                        XFree(protocols);
                }
        } else {
                exists = True;
                mt = proto;
        }
        if (exists) {
                ev.type = ClientMessage;
                ev.xclient.window = w;
                ev.xclient.message_type = mt;
                ev.xclient.format = 32;
                ev.xclient.data.l[0] = d0;
                ev.xclient.data.l[1] = d1;
                ev.xclient.data.l[2] = d2;
                ev.xclient.data.l[3] = d3;
                ev.xclient.data.l[4] = d4;
                XSendEvent(dpy, w, False, mask, &ev);
        }
        return exists;
}

void setfocus(Client *c) {
        if (!c->neverfocus) {
                XSetInputFocus(dpy, c->win, RevertToPointerRoot, CurrentTime);
                XChangeProperty(dpy, root, netatom[NetActiveWindow], XA_WINDOW, 32, PropModeReplace,
                                (unsigned char *)&(c->win), 1);
        }
        sendevent(c->win, wmatom[WMTakeFocus], NoEventMask, wmatom[WMTakeFocus], CurrentTime, 0, 0,
                  0);
}

void setfullscreen(Client *c, int fullscreen) {
        if (fullscreen && !c->isfullscreen) {
                XChangeProperty(dpy, c->win, netatom[NetWMState], XA_ATOM, 32, PropModeReplace,
                                (unsigned char *)&netatom[NetWMFullscreen], 1);
                c->isfullscreen = 1;
                c->oldstate = c->isfloating;
                c->oldbw = c->bw;
                c->bw = 0;
                c->isfloating = 1;
                resizeclient(c, c->mon->mx, c->mon->my, c->mon->mw, c->mon->mh);
                XRaiseWindow(dpy, c->win);
        } else if (!fullscreen && c->isfullscreen) {
                XChangeProperty(dpy, c->win, netatom[NetWMState], XA_ATOM, 32, PropModeReplace,
                                (unsigned char *)0, 0);
                c->isfullscreen = 0;
                c->isfloating = c->oldstate;
                c->bw = c->oldbw;
                c->x = c->oldx;
                c->y = c->oldy;
                c->w = c->oldw;
                c->h = c->oldh;
                resizeclient(c, c->x, c->y, c->w, c->h);
                arrange(c->mon);
        }
}

void fullscreen(const Arg *arg) {
        if (selmon->sel) {
                if (selmon->showbar)
                        setfullscreen(selmon->sel, 1);
                else
                        setfullscreen(selmon->sel, 0);
        }
        togglebar(arg);
}

void selectlayout(const Arg *arg) {
        const Layout *cur = selmon->lt[selmon->sellt];
        const Layout *target = cur == arg->v ? &layouts[0] : arg->v;
        setlayout(&(Arg){ .v = target });
}

void setlayout(const Arg *arg) {
        if (arg->v != selmon->lt[selmon->sellt])
                selmon->sellt = selmon->pertag->sellts[selmon->pertag->curtag] ^= 1;
        if (arg->v)
                selmon->lt[selmon->sellt] =
                        selmon->pertag->ltidxs[selmon->pertag->curtag][selmon->sellt] =
                                (Layout *)arg->v;
        arrange(selmon);
}

void setmfact(const Arg *arg) {
        float f;

        if (!arg)
                return;
        f = arg->f < 1.0 ? arg->f + selmon->mfact : arg->f - 1.0;
        if (f < 0.05 || f > 0.95)
                return;
        selmon->mfact = selmon->pertag->mfacts[selmon->pertag->curtag] = f;
        arrange(selmon);
}

void setup(void) {
        int i;
        XSetWindowAttributes wa;
        Atom utf8string;

        /* clean up any zombies immediately */
        sigchld(0);

        /* init screen */
        screen = DefaultScreen(dpy);
        sw = DisplayWidth(dpy, screen);
        sh = DisplayHeight(dpy, screen);
        root = RootWindow(dpy, screen);
        drw = drw_create(dpy, screen, root, sw, sh);
        if (!drw_fontset_create(drw, fonts, LENGTH(fonts)))
                die("no fonts could be loaded.");
        lrpad = drw->fonts->h;
        bh = drw->fonts->h + 2;
        sp = sidepad;
        vp = (topbar == 1) ? vertpad : -vertpad;
        updategeom();
        /* init atoms */
        utf8string = XInternAtom(dpy, "UTF8_STRING", False);
        wmatom[WMProtocols] = XInternAtom(dpy, "WM_PROTOCOLS", False);
        wmatom[WMDelete] = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
        wmatom[WMState] = XInternAtom(dpy, "WM_STATE", False);
        wmatom[WMTakeFocus] = XInternAtom(dpy, "WM_TAKE_FOCUS", False);
        netatom[NetActiveWindow] = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
        netatom[NetSupported] = XInternAtom(dpy, "_NET_SUPPORTED", False);
        netatom[NetSystemTray] = XInternAtom(dpy, "_NET_SYSTEM_TRAY_S0", False);
        netatom[NetSystemTrayOP] = XInternAtom(dpy, "_NET_SYSTEM_TRAY_OPCODE", False);
        netatom[NetSystemTrayOrientation] = XInternAtom(dpy, "_NET_SYSTEM_TRAY_ORIENTATION", False);
        netatom[NetWMName] = XInternAtom(dpy, "_NET_WM_NAME", False);
        netatom[NetWMState] = XInternAtom(dpy, "_NET_WM_STATE", False);
        netatom[NetWMCheck] = XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", False);
        netatom[NetWMFullscreen] = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
        netatom[NetWMWindowType] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
        netatom[NetWMWindowTypeDialog] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DIALOG", False);
        netatom[NetClientList] = XInternAtom(dpy, "_NET_CLIENT_LIST", False);
        xatom[Manager] = XInternAtom(dpy, "MANAGER", False);
        xatom[Xembed] = XInternAtom(dpy, "_XEMBED", False);
        xatom[XembedInfo] = XInternAtom(dpy, "_XEMBED_INFO", False);
        /* init cursors */
        cursor[CurNormal] = drw_cur_create(drw, XC_left_ptr);
        cursor[CurResize] = drw_cur_create(drw, XC_sizing);
        cursor[CurMove] = drw_cur_create(drw, XC_fleur);
        /* init appearance */
        scheme = ecalloc(LENGTH(colors), sizeof *scheme);
        for (i = 0; i < LENGTH(colors); i++)
                scheme[i] = drw_scm_create(drw, colors[i], LENGTH(colors[i]));
        updatebars();
        initsystray();
        updatestatus();
        /* supporting window for NetWMCheck */
        wmcheckwin = XCreateSimpleWindow(dpy, root, 0, 0, 1, 1, 0, 0, 0);
        XChangeProperty(dpy, wmcheckwin, netatom[NetWMCheck], XA_WINDOW, 32, PropModeReplace,
                        (unsigned char *)&wmcheckwin, 1);
        XChangeProperty(dpy, wmcheckwin, netatom[NetWMName], utf8string, 8, PropModeReplace,
                        (unsigned char *)"dwm", 3);
        XChangeProperty(dpy, root, netatom[NetWMCheck], XA_WINDOW, 32, PropModeReplace,
                        (unsigned char *)&wmcheckwin, 1);
        /* EWMH support per view */
        XChangeProperty(dpy, root, netatom[NetSupported], XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)netatom, NetLast);
        XDeleteProperty(dpy, root, netatom[NetClientList]);
        /* select events */
        wa.cursor = cursor[CurNormal]->cursor;
        wa.event_mask = SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask |
                        PointerMotionMask | EnterWindowMask | LeaveWindowMask |
                        StructureNotifyMask | PropertyChangeMask;
        XChangeWindowAttributes(dpy, root, CWEventMask | CWCursor, &wa);
        XSelectInput(dpy, root, wa.event_mask);
        grabkeys();
        focus(NULL);
}

void seturgent(Client *c, int urg) {
        XWMHints *wmh;

        c->isurgent = urg;
        if (!(wmh = XGetWMHints(dpy, c->win)))
                return;
        wmh->flags = urg ? (wmh->flags | XUrgencyHint) : (wmh->flags & ~XUrgencyHint);
        XSetWMHints(dpy, c->win, wmh);
        XFree(wmh);
}

void show(Client *c) {
        if (!c || !HIDDEN(c))
                return;

        XMapWindow(dpy, c->win);
        setclientstate(c, NormalState);
        removehidden(c);
        arrange(c->mon);
}

void showtag(Client *c) {
        if (!c)
                return;
        if (ISVISIBLE(c)) {
                // 将可见的client从屏幕边缘移动到屏幕内
                XMoveWindow(dpy, c->win, c->x, c->y);
                if (c->isfloating && !c->isfullscreen)
                        resize(c, c->x, c->y, c->w, c->h, 0);
                showtag(c->snext);
        } else {
                // 将不可见的client移动到屏幕之外
                showtag(c->snext);
                // 判断tags是不是2的次方根,从而判断窗口是不是只是属于一个tag
                unsigned int c_is_one_tag = 1;
                if (c->tags & (c->tags - 1)) { // 去掉一个1，判断是否为0
                        c_is_one_tag = 0;
                }
                // 通过get_tag_bit_position 解析tags,判断要移动的窗口属于哪个tag
                // 如果要移动的窗口只属于一个tag而且他在当前监视器所在tag的右边,就往右边隐藏
                if (c_is_one_tag == 1 && get_tag_bit_position(c->tags) > c->mon->pertag->curtag) {
                        XMoveWindow(dpy, c->win, c->mon->mx + c->mon->mw, c->y);
                } else {
                        XMoveWindow(dpy, c->win, WIDTH(c) * -1.0, c->y);
                }
        }
}

void sigchld(int unused) {
        if (signal(SIGCHLD, sigchld) == SIG_ERR)
                die("can't install SIGCHLD handler:");
        while (0 < waitpid(-1, NULL, WNOHANG))
                ;
}

void spawn(const Arg *arg) {
        if (fork() == 0) {
                if (dpy)
                        close(ConnectionNumber(dpy));
                setsid();
                execvp(((char **)arg->v)[0], (char **)arg->v);
                fprintf(stderr, "dwm: execvp %s", ((char **)arg->v)[0]);
                perror(" failed");
                _exit(EXIT_FAILURE);
        }
}

void tag(const Arg *arg) {
        if (selmon->sel && !selmon->sel->isglobal && arg->ui & TAGMASK) {
                selmon->sel->tags = arg->ui & TAGMASK;
                focus(NULL);
                arrange(selmon);
                view(&(Arg){ .ui = arg->ui });
        } else
                view(arg);
}

void tagmon(const Arg *arg) {
        if (!selmon->sel || !mons->next)
                return;
        sendmon(selmon->sel, dirtomon(arg->i));
        focusmon(&(Arg){ .i = +1 });
        if (selmon->sel && selmon->sel->isfloating) {
                resize(selmon->sel, selmon->mx + (selmon->mw - selmon->sel->w) / 2,
                       selmon->my + (selmon->mh - selmon->sel->h) / 2, selmon->sel->w,
                       selmon->sel->h, 0);
        }
        pointerfocuswin(selmon->sel);
}

void togglebar(const Arg *arg) {
        selmon->showbar = selmon->pertag->showbars[selmon->pertag->curtag] = !selmon->showbar;
        updatebarpos(selmon);
        resizebarwin(selmon);
        arrange(selmon);
        updatesystray();
}

void togglefloating(const Arg *arg) {
        if (!selmon->sel)
                return;
        if (selmon->sel->isfullscreen) {
                fullscreen(NULL);
                if (selmon->sel->isfloating)
                        return;
        }

        selmon->sel->isfloating = !selmon->sel->isfloating || selmon->sel->isfixed;

        if (selmon->sel->isfloating) {
                selmon->sel->x = selmon->wx + selmon->ww / 6,
                selmon->sel->y = selmon->wy + selmon->wh / 6, managefloating(selmon->sel);
                resize(selmon->sel, selmon->sel->x, selmon->sel->y, selmon->ww / 3 * 2,
                       selmon->wh / 3 * 2, 0);
        }

        arrange(selmon);
        pointerfocuswin(selmon->sel);
}

void toggleallfloating(const Arg *arg) {
        Client *c = NULL;
        int somefloating = 0;

        if (!selmon->sel || selmon->sel->isfullscreen)
                return;

        for (c = selmon->clients; c; c = c->next)
                if (ISVISIBLE(c) && !HIDDEN(c) && c->isfloating) {
                        somefloating = 1;
                        break;
                }

        if (somefloating) {
                for (c = selmon->clients; c; c = c->next)
                        if (ISVISIBLE(c) && !HIDDEN(c))
                                c->isfloating = 0;
                arrange(selmon);
        } else {
                for (c = selmon->clients; c; c = c->next)
                        if (ISVISIBLE(c) && !HIDDEN(c)) {
                                c->isfloating = 1;
                                resize(c, c->x + 2 * snap, c->y + 2 * snap,
                                       MAX(c->w - 4 * snap, snap), MAX(c->h - 4 * snap, snap), 0);
                        }
        }
        pointerfocuswin(selmon->sel);
}

void togglescratch(const Arg *arg) {
        Client *c;
        Monitor *m;
        unsigned int found = 0;

        for (m = mons; m && !found; m = m->next)
                for (c = m->clients; c && !(found = c->isscratchpad); c = c->next)
                        ;
        if (found) {
                if (c->mon == selmon) // 在同屏幕则toggle win状态
                        togglewin(&(Arg){ .v = c });
                else { // 不在同屏幕则将win移到当前屏幕 并显示
                        sendmon(c, selmon);
                        show(c);
                        focus(c);
                        if (c->isfloating) {
                                resize(c, selmon->mx + (selmon->mw - selmon->sel->w) / 2,
                                       selmon->my + (selmon->mh - selmon->sel->h) / 2,
                                       selmon->sel->w, selmon->sel->h, 0);
                        }
                        pointerfocuswin(c);
                }
        } else
                spawn(arg);
}

void restorewin(const Arg *arg) {
        Client *c;

        for (c = hiddenstack; c; c = c->hnext)
                if (ISVISIBLE(c) && HIDDEN(c)) {
                        show(c);
                        focus(c);
                        restack(selmon);
                        return;
                }
}

void hidewin(const Arg *arg) {
        if (!selmon->sel)
                return;
        Client *c = (Client *)selmon->sel;
        hide(c);
}

int issinglewin(const Arg *arg) {
        Client *c = NULL;
        int cot = 0;

        for (c = selmon->clients; c; c = c->next) {
                if (ISVISIBLE(c) && !HIDDEN(c))
                        cot++;
                if (cot > 1)
                        return 0;
        }
        return 1;
}

void togglewin(const Arg *arg) {
        Client *c = (Client *)arg->v;
        if (c == selmon->sel)
                hide(c);
        else {
                if (HIDDEN(c))
                        show(c);
                focus(c);
                restack(selmon);
        }
}

void toggleview(const Arg *arg) {
        unsigned int newtagset = selmon->tagset[selmon->seltags] ^ (arg->ui & TAGMASK);

        if (newtagset) {
                selmon->tagset[selmon->seltags] = newtagset;
                applytagset();
        }
}

void toggleglobal(const Arg *arg) {
        if (!selmon->sel)
                return;
        if (selmon->sel->isscratchpad) // is scratchpad always global
                return;
        selmon->sel->isglobal ^= 1;
        selmon->sel->tags = selmon->sel->isglobal ? TAGMASK : selmon->tagset[selmon->seltags];
        focus(NULL);
        arrange(selmon);
}

void unfocus(Client *c, int setfocus) {
        if (!c)
                return;
        grabbuttons(c, 0);
        XSetWindowBorder(dpy, c->win, scheme[SchemeNorm][ColBorder].pixel);
        if (setfocus) {
                XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
                XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
        }
}

void unmanage(Client *c, int destroyed) {
        Monitor *m = c->mon;
        XWindowChanges wc;

        detach(c);
        detachstack(c);
        removehidden(c);
        if (!destroyed) {
                wc.border_width = c->oldbw;
                XGrabServer(dpy); /* avoid race conditions */
                XSetErrorHandler(xerrordummy);
                XConfigureWindow(dpy, c->win, CWBorderWidth, &wc); /* restore border */
                XUngrabButton(dpy, AnyButton, AnyModifier, c->win);
                /* Leave iconic windows discoverable by the next WM's scan. */
                if (running || !HIDDEN(c))
                        setclientstate(c, WithdrawnState);
                XSync(dpy, False);
                XSetErrorHandler(xerror);
                XUngrabServer(dpy);
        }
        free(c);
        focus(NULL);
        updateclientlist();
        arrange(m);
}

void unmapnotify(XEvent *e) {
        Client *c;
        XUnmapEvent *ev = &e->xunmap;

        if ((c = wintoclient(ev->window))) {
                if (ev->send_event)
                        setclientstate(c, WithdrawnState);
                else
                        unmanage(c, 0);
        } else if ((c = wintosystrayicon(ev->window)) && c->tags) {
                updatesystray();
        }
}

void updatebars(void) {
        Monitor *m;
        XSetWindowAttributes wa = { .override_redirect = True,
                                    .background_pixmap = ParentRelative,
                                    .event_mask = ButtonPressMask | ExposureMask };
        XClassHint ch = { "dwm", "dwm" };
        for (m = mons; m; m = m->next) {
                if (m->barwin)
                        continue;
                m->barwin = XCreateWindow(dpy, root, m->wx, m->by, MAX(1, m->ww), bh, 0,
                                          DefaultDepth(dpy, screen), CopyFromParent,
                                          DefaultVisual(dpy, screen),
                                          CWOverrideRedirect | CWBackPixmap | CWEventMask, &wa);
                XDefineCursor(dpy, m->barwin, cursor[CurNormal]->cursor);
                resizebarwin(m);
                XMapRaised(dpy, m->barwin);
                XSetClassHint(dpy, m->barwin, &ch);
        }
}

void updatebarpos(Monitor *m) {
        m->wy = m->my;
        m->wh = m->mh;
        if (m->showbar) {
                m->wh = MAX(1, m->wh - vertpad - bh);
                m->by = m->topbar ? m->wy : m->wy + m->wh + vertpad;
                m->wy = m->topbar ? m->wy + bh + vp : m->wy;
        } else
                m->by = -bh - vp;
}

void updateclientlist() {
        Client *c;
        Monitor *m;

        XDeleteProperty(dpy, root, netatom[NetClientList]);
        for (m = mons; m; m = m->next)
                for (c = m->clients; c; c = c->next)
                        XChangeProperty(dpy, root, netatom[NetClientList], XA_WINDOW, 32,
                                        PropModeAppend, (unsigned char *)&(c->win), 1);
}

int updategeom(void) {
        int dirty = 0, n = 0;
        Monitor **next = &mons, *m;
        Client *c;
#ifdef XINERAMA
        int nn = 0;
        XineramaScreenInfo *info = NULL;

        if (XineramaIsActive(dpy))
                info = XineramaQueryScreens(dpy, &nn);
        /* Head coordinates can be stale while the root is being resized. */
        for (int i = 0; info && i < nn; i++) {
                XineramaScreenInfo head = info[i];
                int right = MIN(sw, head.x_org + head.width);
                int bottom = MIN(sh, head.y_org + head.height);
                head.x_org = MAX(0, head.x_org);
                head.y_org = MAX(0, head.y_org);
                if (right <= head.x_org || bottom <= head.y_org)
                        continue;
                head.width = right - head.x_org;
                head.height = bottom - head.y_org;
                if (isuniquegeom(info, n, &head))
                        info[n++] = head;
        }
#endif /* XINERAMA */

        /* An empty or failed screen query still leaves one root-sized monitor. */
        for (int i = 0; i < MAX(n, 1); i++) {
                int x = 0, y = 0, w = sw, h = sh;
#ifdef XINERAMA
                if (n) {
                        x = info[i].x_org;
                        y = info[i].y_org;
                        w = info[i].width;
                        h = info[i].height;
                }
#endif /* XINERAMA */
                if (!*next) {
                        *next = createmon();
                        dirty = 1;
                }
                m = *next;
                if (m->mx != x || m->my != y || m->mw != w || m->mh != h) {
                        dirty = 1;
                        m->num = i;
                        m->mx = m->wx = x;
                        m->my = m->wy = y;
                        m->mw = m->ww = w;
                        m->mh = m->wh = h;
                        updatebarpos(m);
                }
                next = &m->next;
        }
#ifdef XINERAMA
        if (info)
                XFree(info);
#endif /* XINERAMA */
        while ((m = *next)) {
                dirty = 1;
                while ((c = m->clients)) {
                        m->clients = c->next;
                        detachstack(c);
                        c->mon = mons;
                        attach(c);
                        attachstack(c);
                }
                if (m == selmon)
                        selmon = mons;
                cleanupmon(m);
        }
        if (dirty) {
                selmon = mons;
                selmon = wintomon(root);
        }
        return dirty;
}

void updatenumlockmask(void) {
        unsigned int i, j;
        XModifierKeymap *modmap;

        numlockmask = 0;
        if (!(modmap = XGetModifierMapping(dpy)))
                return;
        for (i = 0; i < 8; i++)
                for (j = 0; j < modmap->max_keypermod; j++)
                        if (modmap->modifiermap[i * modmap->max_keypermod + j] ==
                            XKeysymToKeycode(dpy, XK_Num_Lock))
                                numlockmask = (1 << i);
        XFreeModifiermap(modmap);
}

void updatesizehints(Client *c) {
        long msize;
        XSizeHints size;

        if (!XGetWMNormalHints(dpy, c->win, &size, &msize))
                /* size is uninitialized, ensure that size.flags aren't used */
                size.flags = PSize;
        if (size.flags & PBaseSize) {
                c->basew = size.base_width;
                c->baseh = size.base_height;
        } else if (size.flags & PMinSize) {
                c->basew = size.min_width;
                c->baseh = size.min_height;
        } else
                c->basew = c->baseh = 0;
        if (size.flags & PResizeInc) {
                c->incw = size.width_inc;
                c->inch = size.height_inc;
        } else
                c->incw = c->inch = 0;
        if (size.flags & PMaxSize) {
                c->maxw = size.max_width;
                c->maxh = size.max_height;
        } else
                c->maxw = c->maxh = 0;
        if (size.flags & PMinSize) {
                c->minw = size.min_width;
                c->minh = size.min_height;
        } else if (size.flags & PBaseSize) {
                c->minw = size.base_width;
                c->minh = size.base_height;
        } else
                c->minw = c->minh = 0;
        /* Window dimensions are CARD16 on the X wire, but size hints are signed. */
        c->basew = MIN(UINT16_MAX, MAX(0, c->basew));
        c->baseh = MIN(UINT16_MAX, MAX(0, c->baseh));
        c->minw = MIN(UINT16_MAX, MAX(0, c->minw));
        c->minh = MIN(UINT16_MAX, MAX(0, c->minh));
        c->maxw = MIN(UINT16_MAX, MAX(0, c->maxw));
        c->maxh = MIN(UINT16_MAX, MAX(0, c->maxh));
        if ((size.flags & PAspect) && size.min_aspect.x > 0 && size.min_aspect.y > 0 &&
            size.max_aspect.x > 0 && size.max_aspect.y > 0) {
                c->mina = (float)size.min_aspect.y / size.min_aspect.x;
                c->maxa = (float)size.max_aspect.x / size.max_aspect.y;
        } else
                c->maxa = c->mina = 0.0;
        c->isfixed = (c->maxw && c->maxh && c->maxw == c->minw && c->maxh == c->minh);
}

void updatestatus(void) {
        Monitor *m;
        if (!gettextprop(root, XA_WM_NAME, stext, sizeof(stext)))
                strcpy(stext, "^c#2D1B46^^b#335566^:) ^d^"); // 默认的状态栏文本
        for (m = mons; m; m = m->next)
                drawbar(m);
        updatesystray();
}

void initsystray(void) {
        XSetWindowAttributes wa = { .override_redirect = True,
                                    .background_pixel = scheme[SchemeSystray][ColBg].pixel };
        unsigned long horizontal = 0;
        Window owner;

        if (!showsystray)
                return;
        /* Check and claim atomically; do not replace a running tray manager. */
        XGrabServer(dpy);
        owner = XGetSelectionOwner(dpy, netatom[NetSystemTray]);
        if (!owner) {
                systray = ecalloc(1, sizeof *systray);
                systray->win = XCreateWindow(dpy, root, 0, 0, 1, bh, 0, CopyFromParent,
                                             InputOutput, CopyFromParent,
                                             CWOverrideRedirect | CWBackPixel, &wa);
                XChangeProperty(dpy, systray->win, netatom[NetSystemTrayOrientation], XA_CARDINAL,
                                32, PropModeReplace, (unsigned char *)&horizontal, 1);
                XSetSelectionOwner(dpy, netatom[NetSystemTray], systray->win, CurrentTime);
                owner = XGetSelectionOwner(dpy, netatom[NetSystemTray]);
        }
        XUngrabServer(dpy);
        if (!systray || owner == None || owner != systray->win) {
                fprintf(stderr, "dwm: unable to obtain system tray.\n");
                cleanupsystray();
                showsystray = 0;
                return;
        }
        sendevent(root, xatom[Manager], StructureNotifyMask, CurrentTime,
                  netatom[NetSystemTray], systray->win, 0, 0);
}

void updatesystrayiconstate(Client *i) {
        /* A missing property means a legacy icon; zero flags explicitly hide it. */
        long flags = getprop32(i->win, xatom[XembedInfo], xatom[XembedInfo], 1, XEMBED_MAPPED);
        i->tags = flags & XEMBED_MAPPED;
        setclientstate(i, i->tags ? NormalState : WithdrawnState);
        sendevent(i->win, xatom[Xembed], NoEventMask, CurrentTime,
                  i->tags ? XEMBED_WINDOW_ACTIVATE : XEMBED_WINDOW_DEACTIVATE, 0, 0, 0);
        updatesystray();
        drawbar(systraytomon());
}

void updatesystray(void) {
        Client *i;
        Monitor *m;
        int w, x, pad = MIN(3, (bh - 1) / 2);

        if (!systray)
                return;
        m = systraytomon();
        w = getsystraywidth();
        /* Use fixed square slots, independent of client geometry and size hints. */
        x = systrayspacing;
        for (i = systray->icons; i; i = i->next) {
                if (!i->tags || x + bh > w) {
                        XUnmapWindow(dpy, i->win);
                        continue;
                }
                XMoveResizeWindow(dpy, i->win, x + pad, pad, bh - 2 * pad, bh - 2 * pad);
                XMapWindow(dpy, i->win);
                x += bh + systrayspacing;
        }
        if (w && m->showbar) {
                XMoveResizeWindow(dpy, systray->win, m->wx + m->ww - sp - w, m->by + vp, w, bh);
                XMapRaised(dpy, systray->win);
        } else
                XUnmapWindow(dpy, systray->win);
}

void updatetitle(Client *c) {
        if (!gettextprop(c->win, netatom[NetWMName], c->name, sizeof c->name))
                gettextprop(c->win, XA_WM_NAME, c->name, sizeof c->name);
        if (c->name[0] == '\0') /* hack to mark broken clients */
                strcpy(c->name, broken);
}

void updatewindowtype(Client *c) {
        Atom state = getprop32(c->win, netatom[NetWMState], XA_ATOM, 0, None);
        Atom wtype = getprop32(c->win, netatom[NetWMWindowType], XA_ATOM, 0, None);

        if (state == netatom[NetWMFullscreen])
                setfullscreen(c, 1);
        if (wtype == netatom[NetWMWindowTypeDialog])
                c->isfloating = 1;
}

void updatewmhints(Client *c) {
        XWMHints *wmh;

        if ((wmh = XGetWMHints(dpy, c->win))) {
                if (c == selmon->sel && wmh->flags & XUrgencyHint) {
                        wmh->flags &= ~XUrgencyHint;
                        XSetWMHints(dpy, c->win, wmh);
                } else
                        c->isurgent = (wmh->flags & XUrgencyHint) ? 1 : 0;
                if (wmh->flags & InputHint)
                        c->neverfocus = !wmh->input;
                else
                        c->neverfocus = 0;
                XFree(wmh);
        }
}

void setgap(const Arg *arg) {
        int limit = MAX(0, MIN(selmon->ww, selmon->wh) / 2);
        long long inner = arg->i ? (long long)gappi + arg->i : _gappi;
        long long outer = arg->i ? (long long)gappo + arg->i : _gappo;

        gappi = MIN(limit, MAX(0, inner));
        gappo = MIN(limit, MAX(0, outer));
        arrange(selmon);
}

static void applytagset(void) {
        Pertag *p = selmon->pertag;
        unsigned int mask = selmon->tagset[selmon->seltags];
        unsigned int tag = mask == TAGMASK ? 0 : get_tag_bit_position(mask);

        p->curtag = tag;
        selmon->nmaster = p->nmasters[tag];
        selmon->mfact = p->mfacts[tag];
        selmon->sellt = p->sellts[tag];
        selmon->lt[0] = p->ltidxs[tag][0];
        selmon->lt[1] = p->ltidxs[tag][1];
        if (selmon->showbar != p->showbars[tag])
                togglebar(NULL);
        focus(NULL);
        arrange(selmon);
}

void view(const Arg *arg) {
        Client *c;
        int n = 0;

        selmon->seltags ^= 1; /* toggle sel tagset */
        if (arg->ui & TAGMASK)
                selmon->tagset[selmon->seltags] = arg->ui & TAGMASK;
        applytagset();

        // 若当前tag无窗口 且附加了v参数 则执行
        if (arg->v) {
                for (c = selmon->clients; c; c = c->next)
                        if (c->tags & arg->ui && !HIDDEN(c) && !c->isglobal)
                                n++;
                if (n == 0) {
                        spawn(&(Arg){ .v = (const char *[]){ "/bin/sh", "-c", arg->v, NULL } });
                }
        }
}

void viewtoleft(const Arg *arg) {
        unsigned int target = selmon->tagset[selmon->seltags], pre;
        Client *c;
        while (1) {
                pre = target;
                target >>= 1;
                if (target == pre)
                        return;

                for (c = selmon->clients; c; c = c->next) {
                        if (c->isglobal && c->tags == TAGMASK)
                                continue;
                        if (c->tags & target &&
                            __builtin_popcount(selmon->tagset[selmon->seltags] & TAGMASK) == 1 &&
                            selmon->tagset[selmon->seltags] > 1) {
                                view(&(Arg){ .ui = target });
                                return;
                        }
                }
        }
}

void viewtoright(const Arg *arg) {
        unsigned int target = selmon->tagset[selmon->seltags];
        Client *c;
        while (1) {
                target = target == 0 ? 1 : target << 1;
                if (!(target & TAGMASK))
                        return;

                for (c = selmon->clients; c; c = c->next) {
                        if (c->isglobal && c->tags == TAGMASK)
                                continue;
                        if (c->tags & target &&
                            __builtin_popcount(selmon->tagset[selmon->seltags] & TAGMASK) == 1 &&
                            selmon->tagset[selmon->seltags] & (TAGMASK >> 1)) {
                                view(&(Arg){ .ui = target });
                                return;
                        }
                }
        }
}

/* Reserve room for the minimum client size before distributing gaps. */
static void fitgaps(Monitor *m, int cols, int rows, int *outer, int *inner) {
        int cell = bh + 2 * (int)borderpx;
        long long sparew = m->ww - (long long)cols * cell;
        long long spareh = m->wh - (long long)rows * cell;

        *outer = MAX(0, MIN(*outer, MIN(sparew, spareh) / 2));
        if (cols > 1)
                *inner = MIN(*inner, (sparew - 2 * *outer) / (cols - 1));
        if (rows > 1)
                *inner = MIN(*inner, (spareh - 2 * *outer) / (rows - 1));
        *inner = (cols == 1 && rows == 1) ? 0 : MAX(0, *inner);
}

void tile(Monitor *m) {
        int i, n, masters, stacks, mw, mh, sh, my, sy;
        int outer = gappo, inner = gappi;
        Client *c;

        for (n = 0, c = nexttiled(m->clients); c; c = nexttiled(c->next), n++)
                ;
        if (n == 0)
                return;

        masters = MIN(n, MAX(0, m->nmaster));
        stacks = n - masters;
        fitgaps(m, masters && stacks ? 2 : 1, MAX(masters, stacks), &outer, &inner);
        int width = m->ww - 2 * outer, height = MAX(1, m->wh - 2 * outer);
        int split = masters && stacks ? inner : 0;
        mw = masters ? width : 0;
        if (masters && stacks) {
                int cell = MIN(bh + 2 * (int)borderpx, (width - split) / 2);
                mw = (m->ww + split) * m->mfact - split;
                mw = MAX(cell, MIN(mw, width - split - cell));
        }
        mh = masters ? (height - inner * (masters - 1)) / masters : 0;
        sh = stacks ? (height - inner * (stacks - 1)) / stacks : 0;

        for (i = 0, my = sy = outer, c = nexttiled(m->clients); c; c = nexttiled(c->next), i++)
                if (i < masters) {
                        resize(c, m->wx + outer, m->wy + my, mw - 2 * c->bw, mh - 2 * c->bw, 0);
                        my += mh + inner;
                } else {
                        resize(c, m->wx + outer + mw + split, m->wy + sy,
                               width - mw - split - 2 * c->bw, sh - 2 * c->bw, 0);
                        sy += sh + inner;
                }
}

void magicgrid(Monitor *m) {
        grid(m, gappo, gappi);
}

/* Render into a window background at the root depth. Mapping the overview only
 * after all captures keeps it out of the source images. */
static int previewwindow(Preview *item, Window parent, XRenderPictFormat *dstformat,
                         int x, int y, int cw, int ch) {
        XWindowAttributes attr;
        XRenderPictFormat *srcformat;
        XRenderPictureAttributes pa = { .subwindow_mode = IncludeInferiors };
        XSetWindowAttributes wa = { .override_redirect = True,
                                    .border_pixel = scheme[SchemeNorm][ColBorder].pixel };
        Picture src = None, dst = None;
        int w, h;

        if (!XGetWindowAttributes(dpy, item->source, &attr) || attr.map_state != IsViewable ||
            attr.width < 1 || attr.height < 1 || attr.width > 32767 || attr.height > 32767 ||
            !(srcformat = XRenderFindVisualFormat(dpy, attr.visual)))
                return 0;

        double scale = MIN(1.0, MIN((double)cw / attr.width, (double)ch / attr.height));
        w = MAX(1, (int)(attr.width * scale));
        h = MAX(1, (int)(attr.height * scale));
        XTransform transform = { .matrix = {
                { XDoubleToFixed((double)attr.width / w), 0, 0 },
                { 0, XDoubleToFixed((double)attr.height / h), 0 },
                { 0, 0, XDoubleToFixed(1) }
        } };
        if (!(wa.background_pixmap = XCreatePixmap(dpy, root, w, h, DefaultDepth(dpy, screen))))
                return 0;
        src = XRenderCreatePicture(dpy, item->source, srcformat, CPSubwindowMode, &pa);
        dst = XRenderCreatePicture(dpy, wa.background_pixmap, dstformat, 0, NULL);
        if (src && dst) {
                XRenderColor black = { 0, 0, 0, 0xffff };
                XRenderFillRectangle(dpy, PictOpSrc, dst, &black, 0, 0, w, h);
                XRenderSetPictureTransform(dpy, src, &transform);
                XRenderComposite(dpy, PictOpSrc, src, None, dst, 0, 0, 0, 0, 0, 0, w, h);
                item->x = x + (cw - w) / 2;
                item->y = y + (ch - h) / 2;
                item->w = w + 2;
                item->h = h + 2;
                item->win = XCreateWindow(dpy, parent, item->x, item->y, w, h, 1, CopyFromParent,
                                          InputOutput, CopyFromParent,
                                          CWOverrideRedirect | CWBorderPixel | CWBackPixmap, &wa);
        }
        if (src)
                XRenderFreePicture(dpy, src);
        if (dst)
                XRenderFreePicture(dpy, dst);
        XFreePixmap(dpy, wa.background_pixmap);
        return item->win != None;
}

static int previewfailed;

static int previewerror(Display *display, XErrorEvent *error) {
        previewfailed = 1;
        return 0;
}

static Window previewselection(Preview *items, int n, int selected) {
        XEvent ev;
        int i, x, y;
        KeySym key;

        XSetWindowBorder(dpy, items[selected].win, scheme[SchemeSel][ColBorder].pixel);
        while (running) {
                /* Leave lifecycle/layout changes queued until the overview and
                 * grabs are gone. Only dispatch handlers that cannot invalidate it. */
                XPeekEvent(dpy, &ev);
                i = selected;
                switch (ev.type) {
                case KeyPress:
                        key = XkbKeycodeToKeysym(dpy, (KeyCode)ev.xkey.keycode, 0, 0);
                        if (key != XK_Tab && key != XK_Return && key != XK_Escape &&
                            !IsModifierKey(key))
                                return None;
                        XNextEvent(dpy, &ev);
                        if (key == XK_Escape)
                                return None;
                        if (key == XK_Return)
                                return items[selected].source;
                        if (key == XK_Tab)
                                i = (selected + ((ev.xkey.state & ShiftMask) ? n - 1 : 1)) % n;
                        break;
                case MotionNotify:
                case ButtonPress:
                        XNextEvent(dpy, &ev);
                        x = ev.type == MotionNotify ? ev.xmotion.x_root : ev.xbutton.x_root;
                        y = ev.type == MotionNotify ? ev.xmotion.y_root : ev.xbutton.y_root;
                        for (i = 0; i < n; i++)
                                if (BETWEEN(x, items[i].x, items[i].x + items[i].w - 1) &&
                                    BETWEEN(y, items[i].y, items[i].y + items[i].h - 1))
                                        break;
                        if (ev.type == ButtonPress)
                                return ev.xbutton.button == Button1 && i < n ? items[i].source : None;
                        break;
                case ConfigureNotify:
                        if (ev.xconfigure.window == root)
                                return None;
                        XNextEvent(dpy, &ev);
                        configurenotify(&ev);
                        break;
                case PropertyNotify:
                        if (ev.xproperty.atom == XA_WM_TRANSIENT_FOR ||
                            ev.xproperty.atom == netatom[NetWMWindowType] ||
                            ev.xproperty.atom == wmatom[WMState])
                                return None;
                        XNextEvent(dpy, &ev);
                        propertynotify(&ev);
                        break;
                case Expose:
                case FocusIn:
                case MappingNotify:
                        XNextEvent(dpy, &ev);
                        handler[ev.type](&ev);
                        break;
                case EnterNotify:
                case LeaveNotify:
                        XNextEvent(dpy, &ev);
                        break;
                default:
                        if (ev.type < LASTEvent && handler[ev.type])
                                return None;
                        XNextEvent(dpy, &ev);
                        break;
                }
                if (i < n && i != selected) {
                        XSetWindowBorder(dpy, items[selected].win, scheme[SchemeNorm][ColBorder].pixel);
                        XSetWindowBorder(dpy, items[i].win, scheme[SchemeSel][ColBorder].pixel);
                        selected = i;
                }
        }
        return None;
}

void previewallwin(const Arg *arg) {
        Monitor *m = selmon;
        Client *c;
        Preview *items;
        Window overlay, chosen = None;
        XWindowAttributes attr;
        XSetWindowAttributes wa = { .override_redirect = True,
                                    .background_pixel = scheme[SchemeNorm][ColBg].pixel };
        XRenderPictFormat *format;
        XErrorHandler previous;
        int i, capacity = 0, n = 0, shown = 0, selected = 0;
        int major, minor;
        int cols, rows, margin, gap, cw, ch, x, y;
        int keyboard = 0, pointer = 0;
        int left = MAX(0, m->wx), top = MAX(0, m->wy);
        int width = MIN(sw, m->wx + m->ww) - left;
        int height = MIN(sh, m->wy + m->wh) - top;

        if (width < 3 || height < 3 || left + width > 32767 || top + height > 32767 ||
            !XRenderQueryVersion(dpy, &major, &minor) || (!major && minor < 6) ||
            !(format = XRenderFindVisualFormat(dpy, DefaultVisual(dpy, screen))))
                return;
        for (c = m->clients; c; c = c->next)
                if (ISVISIBLE(c))
                        capacity++;
        if (!capacity || !(items = calloc(capacity, sizeof *items)))
                return;
        for (c = m->clients; c; c = c->next)
                if (ISVISIBLE(c) && !HIDDEN(c))
                        items[n++].source = c->win;
        if (!n)
                goto done;

        for (cols = 1; cols <= (n - 1) / cols; cols++)
                ;
        rows = 1 + (n - 1) / cols;
        margin = MIN(60, MIN(width, height) / 8);
        gap = MIN(15, MIN(width / cols, height / rows) / 4);
        cw = (width - 2 * margin - (cols - 1) * gap) / cols - 2;
        ch = (height - 2 * margin - (rows - 1) * gap) / rows - 2;
        if (cw < 1 || ch < 1)
                goto done;

        /* X resource creation can fail asynchronously, including when a source
         * disappears mid-capture. Scope the error trap to the setup requests. */
        XSync(dpy, False);
        previewfailed = 0;
        previous = XSetErrorHandler(previewerror);
        overlay = XCreateWindow(dpy, root, left, top, width, height, 0, CopyFromParent,
                                InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &wa);
        for (i = 0; overlay && i < n && !previewfailed; i++) {
                int rowcols = MIN(cols, n - i / cols * cols);
                x = (width - rowcols * (cw + 2 + gap) + gap) / 2 + i % cols * (cw + 2 + gap);
                y = margin + i / cols * (ch + 2 + gap);
                if (!previewwindow(&items[i], overlay, format, x, y, cw, ch))
                        continue;
                items[i].x += left;
                items[i].y += top;
                if (m->sel && m->sel->win == items[i].source)
                        selected = shown;
                items[shown++] = items[i];
        }
        XSync(dpy, False);
        if (!overlay || previewfailed || !shown)
                goto endsetup;
        keyboard = XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
                                 CurrentTime) == GrabSuccess;
        if (!keyboard)
                goto endsetup;
        /* Keep the pointer grabbed across overlay destruction so its removal
         * cannot change focus through a normal EnterNotify on the client below. */
        pointer = XGrabPointer(dpy, root, False, ButtonPressMask | PointerMotionMask,
                               GrabModeAsync, GrabModeAsync, None, None, CurrentTime) == GrabSuccess;
        if (!pointer)
                goto endsetup;
        XMapSubwindows(dpy, overlay);
        XMapRaised(dpy, overlay);
        XSync(dpy, False);
endsetup:
        XSetErrorHandler(previous);
        if (pointer && !previewfailed)
                chosen = previewselection(items, shown, selected);
        if (overlay)
                XDestroyWindow(dpy, overlay); /* also destroys all preview children */
        if (pointer)
                XUngrabPointer(dpy, CurrentTime);
        if (keyboard)
                XUngrabKeyboard(dpy, CurrentTime);
        if (chosen && (c = wintoclient(chosen)) && c->mon == selmon && ISVISIBLE(c) &&
            !HIDDEN(c) && XGetWindowAttributes(dpy, chosen, &attr) && attr.map_state == IsViewable) {
                pointerclient(c);
                restack(c->mon);
        }
done:
        free(items);
}

void grid(Monitor *m, int gappo, int gappi) {
        int i, n, cx, cy, cw, ch, cols, rows, overcols;
        Client *c;

        for (n = 0, c = nexttiled(m->clients); c; c = nexttiled(c->next), n++)
                ;
        if (n == 0)
                return;
        for (cols = 1; (long long)cols * cols < n; cols++)
                ;
        rows = 1 + (n - 1) / cols;
        fitgaps(m, cols, rows, &gappo, &gappi);
        cw = (m->ww - 2 * gappo - (cols - 1) * gappi) / cols;
        ch = MAX(1, m->wh - 2 * gappo - (rows - 1) * gappi) / rows;
        if (n == 1)
                cw *= 0.7;
        if (n <= 2)
                ch *= 0.65;

        overcols = n % cols;
        for (i = 0, c = nexttiled(m->clients); c; c = nexttiled(c->next), i++) {
                cx = m->wx + gappo + (i % cols) * (cw + gappi);
                cy = m->wy + gappo + (i / cols) * (ch + gappi);
                if (n == 1)
                        cx = m->wx + (m->ww - cw) / 2;
                else if (overcols && i >= n - overcols)
                        cx += (m->ww - overcols * cw - (overcols - 1) * gappi) / 2 - gappo;
                if (n <= 2)
                        cy = m->wy + (m->wh - ch) / 2;
                resize(c, cx, cy, cw - 2 * c->bw, ch - 2 * c->bw, 0);
        }
}

Client *wintoclient(Window w) {
        Client *c;
        Monitor *m;

        for (m = mons; m; m = m->next)
                for (c = m->clients; c; c = c->next)
                        if (c->win == w)
                                return c;
        return NULL;
}

Client *wintosystrayicon(Window w) {
        Client *i = NULL;

        if (!systray || !w)
                return NULL;
        for (i = systray->icons; i && i->win != w; i = i->next)
                ;
        return i;
}

Monitor *wintomon(Window w) {
        int x, y;
        Client *c;
        Monitor *m;

        if (w == root && getrootptr(&x, &y))
                return recttomon(x, y, 1, 1);
        for (m = mons; m; m = m->next)
                if (w == m->barwin)
                        return m;
        if ((c = wintoclient(w)))
                return c->mon;
        return selmon;
}

/* There's no way to check accesses to destroyed windows, thus those cases are
 * ignored (especially on UnmapNotify's). Other types of errors call Xlibs
 * default error handler, which may call exit. */
int xerror(Display *dpy, XErrorEvent *ee) {
        if (ee->error_code == BadWindow ||
            (ee->request_code == X_SetInputFocus && ee->error_code == BadMatch) ||
            (ee->request_code == X_PolyText8 && ee->error_code == BadDrawable) ||
            (ee->request_code == X_PolyFillRectangle && ee->error_code == BadDrawable) ||
            (ee->request_code == X_PolySegment && ee->error_code == BadDrawable) ||
            (ee->request_code == X_ConfigureWindow && ee->error_code == BadMatch) ||
            (ee->request_code == X_GrabButton && ee->error_code == BadAccess) ||
            (ee->request_code == X_GrabKey && ee->error_code == BadAccess) ||
            (ee->request_code == X_CopyArea &&
             (ee->error_code == BadDrawable || ee->error_code == BadMatch)))
                return 0;
        fprintf(stderr, "dwm: fatal error: request code=%d, error code=%d\n", ee->request_code,
                ee->error_code);
        return xerrorxlib(dpy, ee); /* may call exit */
}

int xerrordummy(Display *dpy, XErrorEvent *ee) {
        return 0;
}

/* Startup Error handler to check if another window manager
 * is already running. */
int xerrorstart(Display *dpy, XErrorEvent *ee) {
        fputs("dwm: another window manager is already running\n", stderr);
        exit(EXIT_FAILURE);
}

Monitor *systraytomon(void) {
        Monitor *m = mons;

        if (!systraypinning)
                return selmon;
        for (unsigned int i = 1; m && i < systraypinning; i++)
                m = m->next;
        return m ? m : mons;
}

void zoom(const Arg *arg) {
        Client *c = selmon->sel;

        if (c && (c->isfloating || c->isfullscreen))
                return;
        if (c == nexttiled(selmon->clients))
                if (!c || !(c = nexttiled(c->next)))
                        return;
        pop(c);
}

void movecenter(const Arg *Arg) {
        if (!selmon->sel)
                return;
        selmon->sel->x = selmon->sel->mon->mx + (selmon->sel->mon->mw - WIDTH(selmon->sel)) / 2;
        selmon->sel->y = selmon->sel->mon->my + (selmon->sel->mon->mh - HEIGHT(selmon->sel)) / 2;
        arrange(selmon);
}

Client *direction_select(const Arg *arg) {
        Client *c, *best = NULL, *tc = selmon->sel ? selmon->sel : selmon->clients;
        int issingle = issinglewin(NULL), bestaligned = 0;
        double bestdistance = 0;

        if (!tc || (selmon->sel && tc->isfullscreen))
                return NULL;
        for (c = selmon->clients; c; c = c->next) {
                if (!ISVISIBLE(c) || (!issingle && HIDDEN(c)))
                        continue;
                double dx = (double)c->x - tc->x, dy = (double)c->y - tc->y;
                if (!((arg->i == UP && dy < 0) || (arg->i == DOWN && dy > 0) ||
                      (arg->i == LEFT && dx < 0) || (arg->i == RIGHT && dx > 0)))
                        continue;
                /* Prefer the same row/column, then the nearest window. */
                int aligned = dx == 0 || dy == 0;
                double distance = dx * dx + dy * dy;
                if (!best || aligned > bestaligned ||
                    (aligned == bestaligned && distance < bestdistance)) {
                        best = c;
                        bestaligned = aligned;
                        bestdistance = distance;
                }
        }
        return best && best->x <= 16384 && best->y <= 16384 ? best : NULL;
}

void focusdir(const Arg *arg) {
        Client *c = NULL;
        int issingle = issinglewin(NULL);

        c = direction_select(arg);

        if (issingle) {
                if (c)
                        hideotherwins(&(Arg){ .v = c });
        } else {
                if (c) {
                        pointerfocuswin(c);
                        restack(selmon);
                }
        }
}

void exchange_two_client(Client *c1, Client *c2) {
        if (c1 == NULL || c2 == NULL || c1->mon != c2->mon) {
                return;
        }

        // 先找c1的上一个节点
        Client head1;
        Client *headp1 = &head1;
        headp1->next = selmon->clients;
        Client *tmp1 = headp1;
        for (; tmp1 != NULL; tmp1 = tmp1->next) {
                if (tmp1->next != NULL) {
                        if (tmp1->next == c1)
                                break;
                } else {
                        break;
                }
        }

        // 再找c2的上一个节点
        Client head2;
        Client *headp2 = &head2;
        headp2->next = selmon->clients;
        Client *tmp2 = headp2;
        for (; tmp2 != NULL; tmp2 = tmp2->next) {
                if (tmp2->next != NULL) {
                        if (tmp2->next == c2)
                                break;
                } else {
                        break;
                }
        }

        if (tmp1 == NULL) { /* gDebug("tmp1==null"); */
                return;
        }
        if (tmp2 == NULL) { /*  gDebug("tmp2==null"); */
                return;
        }
        if (tmp1->next == NULL) { /*  gDebug("tmp1->next==null"); */
                return;
        }
        if (tmp2->next == NULL) { /* gDebug("tmp2->next==null");  */
                return;
        }

        // 当c1和c2为相邻节点时
        if (c1->next == c2) {
                c1->next = c2->next;
                c2->next = c1;
                tmp1->next = c2;
        } else if (c2->next == c1) {
                c2->next = c1->next;
                c1->next = c2;
                tmp2->next = c1;
        } else { // 不为相邻节点
                tmp1->next = c2;
                tmp2->next = c1;
                Client *tmp = c1->next;
                c1->next = c2->next;
                c2->next = tmp;
        }

        // 当更换节点为头节点时，重置头节点
        if (c1 == selmon->clients) {
                selmon->clients = c2;
        } else if (c2 == selmon->clients) {
                selmon->clients = c1;
        }

        focus(c1);
        arrange(c1->mon);
        pointerfocuswin(c1);
}

void exchange_client(const Arg *arg) {
        Client *c = selmon->sel;
        if (!c || c->isfloating || c->isfullscreen)
                return;
        exchange_two_client(c, direction_select(arg));
}

int main(int argc, char *argv[]) {
        if (argc == 2 && !strcmp("-v", argv[1]))
                die("dwm-6.3");
        else if (argc != 1)
                die("usage: dwm [-v]");
        if (!setlocale(LC_CTYPE, "") || !XSupportsLocale())
                fputs("warning: no locale support\n", stderr);
        if (!(dpy = XOpenDisplay(NULL)))
                die("dwm: cannot open display");
        checkotherwm();
        setup();
#ifdef __OpenBSD__
        if (pledge("stdio rpath proc exec", NULL) == -1)
                die("pledge");
#endif /* __OpenBSD__ */
        scan();
        runAutostart();
        run();
        cleanup();
        XCloseDisplay(dpy);
        FcFini();
        return EXIT_SUCCESS;
}
