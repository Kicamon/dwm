#include <X11/Xlib.h>
#include <alsa/asoundlib.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../util.h"
#include "statusbar.h"

static char _icons[256], _wifi[256], _cpu[256], _mem[256], _date[256], _vol[256], _bat[256];

static int pscanf(const char *path, const char *fmt, ...) {
        FILE *fp;
        va_list ap;
        int n;

        if (!path || !(fp = fopen(path, "r")))
                return -1;
        va_start(ap, fmt);
        n = vfscanf(fp, fmt, ap);
        va_end(ap);
        fclose(fp);
        return n;
}

static void icons(void) {
        const char *icon = " 󰊠";
        snd_mixer_t *handle;
        snd_mixer_selem_id_t *sid;
        snd_mixer_elem_t *elem;
        int enabled;

        if (snd_mixer_open(&handle, 0) >= 0) {
                if (snd_mixer_attach(handle, "default") >= 0 &&
                    snd_mixer_selem_register(handle, NULL, NULL) >= 0 && snd_mixer_load(handle) >= 0) {
                        snd_mixer_selem_id_alloca(&sid);
                        snd_mixer_selem_id_set_name(sid, "Capture");
                        elem = snd_mixer_find_selem(handle, sid);
                        if (elem && snd_mixer_selem_get_capture_switch(
                                            elem, SND_MIXER_SCHN_FRONT_LEFT, &enabled) >= 0 && !enabled)
                                icon = " 󰧵";
                }
                snd_mixer_close(handle);
        }
        snprintf(_icons, sizeof(_icons), "^sicons^%s %s ", colors[Icons][0], icon);
}

static void format_speed(char *buffer, size_t size, double speed) {
        if (speed < 1024.0)
                snprintf(buffer, size, "%4.0fB/s", speed);
        else if (speed < 1024.0 * 1024.0)
                snprintf(buffer, size, "%4.0fK/s", speed / 1024.0);
        else
                snprintf(buffer, size, "%4.0fM/s", speed / (1024.0 * 1024.0));
}

/* Read complete unsigned counters only; don't accept a sign or wrap on overflow. */
static int counters(const char *line, unsigned long long *values, size_t count) {
        for (size_t i = 0; i < count; i++) {
                char *end;
                while (isspace((unsigned char)*line))
                        line++;
                if (!isdigit((unsigned char)*line))
                        return 0;
                errno = 0;
                unsigned long long value = strtoull(line, &end, 10);
                if (errno || (*end && !isspace((unsigned char)*end)))
                        return 0;
                values[i] = value;
                line = end;
        }
        return 1;
}

static int read_network(FILE *fp, unsigned long long *rx, unsigned long long *tx) {
        char line[512], iface[20];
        unsigned long long fields[9];
        int found = -1;

        while (fgets(line, sizeof(line), fp)) {
                int offset = 0;
                if (sscanf(line, " %19[^: \t] :%n", iface, &offset) != 1 || !offset)
                        continue;
                int dev = devs[Wired] && !strcmp(iface, devs[Wired]) ? Wired :
                          devs[Wireless] && !strcmp(iface, devs[Wireless]) ? Wireless : -1;
                if (dev < 0 || !counters(line + offset, fields, 9))
                        continue;
                found = dev;
                *rx = fields[0];
                *tx = fields[8];
                if (*rx || *tx)
                        break;
        }
        return found;
}

static void wifi(void) {
        static struct timespec prev;
        static int prev_dev = -1;
        static unsigned long long prev_rx, prev_tx;
        struct timespec now;
        unsigned long long rx = 0, tx = 0;
        double down = 0, up = 0;
        char download[32], upload[32];
        int dev = -1;
        FILE *fp = fopen("/proc/net/dev", "r");
        if (fp) {
                dev = read_network(fp, &rx, &tx);
                fclose(fp);
        }
        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
                return;
        double dt = now.tv_sec - prev.tv_sec + (now.tv_nsec - prev.tv_nsec) / 1e9;
        if (dev >= 0 && dev == prev_dev && dt > 0) {
                if (rx >= prev_rx)
                        down = (rx - prev_rx) / dt;
                if (tx >= prev_tx)
                        up = (tx - prev_tx) / dt;
        }
        prev_dev = dev;
        prev = now;
        prev_rx = rx;
        prev_tx = tx;
        const char *icon = "󱈨";
        if (dev >= 0) {
                const char *name = devs[dev];
                int wireless = !strncmp(name, "wl", 2) || (dev == Wireless &&
                               strncmp(name, "eth", 3) && strncmp(name, "en", 2));
                icon = wireless ? "󰖩" : "󰕡";
        }
        format_speed(download, sizeof(download), down);
        format_speed(upload, sizeof(upload), up);
        snprintf(_wifi, sizeof(_wifi), "^swifi^%s %s%s%s ", colors[Wifi][0], icon, download, upload);
}

static void cpu(void) {
        static unsigned long long prev[7];
        static int sampled;
        unsigned long long current[7];
        char line[512];
        double sum = 0, busy = 0;
        int temperature;

        if (pscanf("/proc/stat", "cpu%*[ \t]%511[^\n]", line) != 1 || !counters(line, current, 7))
                return;
        for (int i = 0; i < 7; i++) {
                if (current[i] < prev[i])
                        sampled = 0;
                else {
                        double delta = current[i] - prev[i];
                        sum += delta;
                        if (i != 3 && i != 4)
                                busy += delta;
                }
        }
        memcpy(prev, current, sizeof(prev));
        if (!sampled || !sum) {
                sampled = 1;
                return;
        }
        int usage = (int)(100 * busy / sum);
        char temp[32] = "";
        if (pscanf(devs[Temperature], "%9d", &temperature) == 1)
                snprintf(temp, sizeof(temp), " %02d°C", temperature / 1000);
        snprintf(_cpu, sizeof(_cpu), "^scpu^%s 󰍛%s %02d%%%s ", colors[Cpu][0], colors[Cpu][1], usage, temp);
}

static void mem(void) {
        char line[256];
        unsigned long long total = 0, available = 0;
        int have_available = 0;
        FILE *fp = fopen("/proc/meminfo", "r");
        if (!fp)
                return;
        while (fgets(line, sizeof(line), fp)) {
                if (!strncmp(line, "MemTotal:", 9) && !counters(line + 9, &total, 1))
                        break;
                if (!strncmp(line, "MemAvailable:", 13))
                        have_available = counters(line + 13, &available, 1);
                if (total && have_available)
                        break;
        }
        fclose(fp);
        if (!total || !have_available || available > total)
                return;
        int percent = (int)(100.0 * (total - available) / total);
        snprintf(_mem, sizeof(_mem), "^smem^%s 󰟖%s %02d%% ", colors[Mem][0], colors[Mem][1], percent);
}

static void date(void) {
        time_t now = time(NULL);
        struct tm *tm = localtime(&now);
        char text[6];
        if (tm && strftime(text, sizeof(text), "%H:%M", tm))
                snprintf(_date, sizeof(_date), "^sdate^%s %s%s %s ", colors[Date][0],
                         time_icons[tm->tm_hour % 12], colors[Date][1], text);
}

/* Only parse fields of the default sink. No device name is used as a command. */
static int read_volume(FILE *fp, const char *sink, int *muted, int *headphones) {
        char line[1024];
        int selected = 0, volume = -1;
        *muted = -1;
        *headphones = 0;
        while (fgets(line, sizeof(line), fp)) {
                char *field = line + strspn(line, " \t");
                field[strcspn(field, "\r\n")] = '\0';
                if (!strncmp(field, "Name: ", 6))
                        selected = !strcmp(field + 6, sink);
                if (!selected)
                        continue;
                if (!strcmp(field, "Mute: yes"))
                        *muted = 1;
                else if (!strcmp(field, "Mute: no"))
                        *muted = 0;
                else if (!strncmp(field, "Active Port:", 12))
                        *headphones = strstr(field, "headphones") != NULL;
                else if (!strncmp(field, "Volume:", 7)) {
                        char *p = strchr(field, '%');
                        if (!p)
                                continue;
                        char *start = p;
                        while (start > field && isdigit((unsigned char)start[-1]))
                                start--;
                        if (p > start && p - start <= 5)
                                volume = atoi(start);
                }
        }
        return volume;
}

static void vol(void) {
        char sink[512];
        int muted, headphones;
        FILE *fp = popen("LC_ALL=C exec pactl get-default-sink", "r");
        if (!fp)
                return;
        int ok = fgets(sink, sizeof(sink), fp) != NULL;
        if (pclose(fp) || !ok)
                return;
        sink[strcspn(sink, "\r\n")] = '\0';
        if (!*sink || !(fp = popen("LC_ALL=C exec pactl list sinks", "r")))
                return;
        int volume = read_volume(fp, sink, &muted, &headphones);
        if (pclose(fp) || muted < 0 || volume < 0)
                return;
        if (volume > 200)
                volume = 200;
        int level = volume == 0 ? 0 : volume <= 50 ? 1 : 2;
        const char *icon = muted ? "󰝟" : headphones ? "󰋋" : vol_icons[level];
        char text[16] = "";
        if (!muted)
                snprintf(text, sizeof(text), " %d%%", volume);
        snprintf(_vol, sizeof(_vol), "^svol^%s %s%s%s ", colors[Vol][0], icon, colors[Vol][1], text);
}

static void bat(void) {
        char status[32], text[32], *end;
        int plugged = 0;
        if (pscanf(devs[Capacity], "%31s", text) != 1 || pscanf(devs[Charging], "%31s", status) != 1)
                return;
        long capacity = strtol(text, &end, 10);
        if (end == text || *end)
                return;
        capacity = capacity < 0 ? 0 : capacity > 100 ? 100 : capacity;
        int charging = !strcmp(status, "Charging");
        pscanf(devs[Plug], "%1d", &plugged);
        const char *icon = plugged && !charging ? "󱘖" : bat_icons[charging][(capacity + 5) / 10];
        snprintf(_bat, sizeof(_bat), "^sbat^%s %s%s %2ld%% ", colors[Bat][0], icon, colors[Bat][1], capacity);
}

static void refresh(Display *dpy) {
        static char previous[2048];
        char status[2048];
        snprintf(status, sizeof(status), "%s%s%s%s%s%s%s", _icons, _wifi, _cpu, _mem, _date, _vol, _bat);
        if (strcmp(previous, status)) {
                XStoreName(dpy, DefaultRootWindow(dpy), status);
                XFlush(dpy);
                strcpy(previous, status);
        }
}

static int cron(const char *root) {
        char marker[PATH_MAX];
        if (snprintf(marker, sizeof(marker), "%s/statusbar/temp", root) >= (int)sizeof(marker))
                return 1;
        Display *dpy = XOpenDisplay(NULL);
        if (!dpy) {
                fputs("dwm_statusbar: cannot open display\n", stderr);
                return 1;
        }
        for (unsigned tick = 0; ; tick = (tick + 1) % 10) {
                /* Half-second network samples, 1s system metrics, 5s audio or on demand. */
                if (unlink(marker) == 0 || !tick) {
                        icons();
                        vol();
                }
                if (!(tick % 2)) {
                        cpu();
                        mem();
                        bat();
                        date();
                }
                wifi();
                refresh(dpy);
                usleep(500000);
        }
}

static int click(const char *root, const char *signal, const char *button) {
        static const char *const names[] = { "icons", "wifi", "cpu", "mem", "date", "light", "vol", "bat" };
        char script[PATH_MAX];
        if (strlen(button) != 1 || !strchr("LMRUD", button[0]))
                return 2;
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
                if (strcmp(signal, names[i]))
                        continue;
                int n = snprintf(script, sizeof(script), "%s/statusbar/packages/%s.sh", root, names[i]);
                if (n < 0 || n >= (int)sizeof(script))
                        return 1;
                execl(script, script, "click", button, (char *)NULL);
                perror(script);
                return 1;
        }
        return 2;
}

int main(int argc, char *argv[]) {
        const char *root = dwmroot();
        if (!root)
                return 1;
        if (argc == 2 && !strcmp(argv[1], "cron"))
                return cron(root);
        if (argc == 3)
                return click(root, argv[1], argv[2]);
        fputs("usage: dwm_statusbar cron | signal button\n", stderr);
        return 2;
}
