# dwm 代码质量 / 稳定性 / 防御性安全审查报告

| 项目     | 内容                                                                                                                                                                                                 |
|----------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| 审查日期 | 2026-12-28                                                                                                                                                                                           |
| 审查对象 | `/home/KicamonIce/.config/dwm`（dwm 6.3 + 自定义补丁）                                                                                                                                               |
| 代码规模 | `dwm.c` 3972 行、`drw.c` 392 行、`util.c` 42 行、`statusbar/statusbar.c` 582 行、`config.h` 220 行、`scripts/*.sh`                                                                                   |
| 审查方式 | 5 个只读 subagent 分区并行审查（core-lifecycle / systray-statusbar / preview-tiling / events-logic / aux-components，均未再派发子代理，未修改源文件） + 主 agent 逐行通读 + 交叉验证 + ASan 实测复现 |
| 审查结论 | **不建议当前状态长期运行**：6 项严重（5 项已实测复现）、7 项高、12 项中、15 项低/信息                                                                                                                |
| 说明     | 本阶段未修改任何源代码。审查期间的 ASan 调试构建与复现日志位于 `build-asan/`（工作区内），可删除                                                                                                     |

**已实测复现的证据**（Xvfb + ASan，全部在 `:89`–`:97` 隔离虚拟显示中进行，未触碰真实 dwm 会话）：

| 现象                      | 复现要点                                    | 结果                                                              |
|---------------------------|---------------------------------------------|-------------------------------------------------------------------|
| 退出 dwm 崩溃             | 有客户端时 `super+shift+e`                  | `段错误 (核心已转储)`，退出码 139                                 |
| 状态栏畸形颜色码          | `xsetroot -name '^c#zzzzzz^hello'`          | dwm 退出码 1（`die()`）                                           |
| drawstatusbar 堆越界读    | `xsetroot -name '^c#ff0000'`                | ASan: `heap-buffer-overflow` @ `dwm.c:1179`                       |
| clickstatusbar 栈溢出     | `^s` + 40 字符 + `^` 后点击状态栏           | ASan: `stack-buffer-overflow WRITE` @ `dwm.c:1291`                |
| clickstatusbar 全局越界读 | 任意末尾无 `^` 的状态文本点击               | ASan: `global-buffer-overflow` @ `dwm.c:1298`（读 `stext[1024]`） |
| hiddenWinStack UAF        | `super+i` 隐藏 → 杀掉窗口 → `super+shift+i` | ASan: `heap-use-after-free` @ `dwm.c:2728`                        |

---

## 一、严重（确定存在 · 已实测或代码路径逐行确认）

---

### 【严重-1】`cleanup()` 导致空函数指针调用，带客户端退出 dwm 必崩

- **严重程度**：严重（SIGSEGV，正常退出路径 100% 触发）
- **文件/行号**：`dwm.c:604-607`（`arrangemon`）、`dwm.c:711-738`（`cleanup`，关键 718）、`dwm.c:2805-2826`（`unmanage`，关键 2825）
- **相关函数**：`cleanup()` → `unmanage()` → `arrange()` → `arrangemon()`
- **问题描述**：`cleanup()` 先把当前布局替换为 `Layout foo = { "", NULL }`（arrange 为空指针），紧接着的循环对每个 monitor 的 stack 调用 `unmanage()`，而 `unmanage()` 结尾会调 `arrange(m)` → `arrangemon(m)`，后者**没有 NULL 检查**，直接 `m->lt[m->sellt]->arrange(m)`。
- **触发条件**：`selmon` 上存在任意一个受管客户端时退出 dwm（`super+shift+e` / `quit`）。无客户端时不触发（`unmanage` 循环不执行）。
- **代码依据**：
```c
718:         selmon->lt[selmon->sellt] = &foo;          /* Layout foo = { "", NULL }; */
719:         for (m = mons; m; m = m->next)
720:                 while (m->stack)
721:                         unmanage(m->stack, 0);
...
604: void arrangemon(Monitor *m) {
605:         strncpy(m->ltsymbol, m->lt[m->sellt]->symbol, sizeof(m->ltsymbol) - 1);
606:         m->lt[m->sellt]->arrange(m);               /* 无 NULL 检查 */
607: }
...
2825:         arrange(m);      /* unmanage 尾部，m == selmon 时 lt[sellt] == &foo */
```
- **可能造成的影响**：退出必崩；`cleanup()` 后半段 `XSetInputFocus(PointerRoot)`、`XDeleteProperty(root, _NET_ACTIVE_WINDOW)`、`drw_free()` 全部不执行，root 上残留 `_NET_ACTIVE_WINDOW`，下个 WM 需自行清理。
- **修复建议**（最小改动，与上游对齐）：
```c
void arrangemon(Monitor *m) {
        strncpy(m->ltsymbol, m->lt[m->sellt]->symbol, sizeof m->ltsymbol);
        if (m->lt[m->sellt]->arrange)
                m->lt[m->sellt]->arrange(m);
}
```
- **结论可信度**：**高（已实测：退出码 139）**

---

### 【严重-2】`drawstatusbar()` 解析 `^c/^b/^s` 控制码时无长度上界 → 堆越界读

- **严重程度**：严重（外部可触发的内存越界读，可导致 WM 崩溃）
- **文件/行号**：`dwm.c:1107-1246`（`malloc` 1120；无界循环 1172、1205；固定长 `memcpy` 1174/1179/1190/1195；`drw_clr_create` 1187/1202）
- **相关函数**：`drawstatusbar()`（由 `drawbar()` 1028、`buttonpress()` 634 调用，即每次重绘 bar / 每次鼠标按下都会跑）
- **问题描述**：`text = malloc(strlen(stext)+1)` 长度严格等于原串，但解析循环以 `!= '^'` 作为唯一终止条件，不检查 `'\0'` 与剩余长度；颜色码的 `memcpy(buf8, text+i+1, 7)`、`memcpy(buf5, text+i+1, 4)` 也假定后续至少有 7/4 字节。状态文本被截断（`gettextprop` 只取 1023 字节，`stext[1024]`）或客户端写入畸形内容时，就会越界读。
- **触发条件**：root 窗口 `WM_NAME` 中出现未闭合的 `^c` / `^b` / `^s`，例如 `xsetroot -name '^c#ff0000'`。**任何本地 X 客户端都能设置该属性**。
- **代码依据**：
```c
1120:         if (!(text = (char *)malloc(sizeof(char) * len))) die("malloc");
...
1172:                         while (text[++i] != '^') {          /* '\0' != '^' → 继续越界 */
1173:                                 if (text[i] == 'c') {
1174:                                         memcpy(buf8, (char *)text + i + 1, 7);   /* 未校验剩余长度 */
1179:                                                 memcpy(buf5, (char *)text + i + 1, 4);
...
1205:                                         while (text[i + 1] != '^') i++;
```
- **可能造成的影响**：堆越界读（UB / 段错误，dwm 死亡 = 整会话失去窗口管理）；越界内容还会被 `sscanf` / `XftColorAllocName` 当成颜色解析，产生不可预测的配色乃至触发 `die()`（见严重-5）。
- **修复建议**：所有内层循环加 `i < len - 1`（先判界再读）；`memcpy` 前 `size_t avail = len - (i + 1); if (avail < 7) break;`；解析失败时把剩余部分当纯文本绘制并跳出。
- **结论可信度**：**高（已实测：ASan `heap-buffer-overflow READ of size 4` @ dwm.c:1179）**

---

### 【严重-3】`clickstatusbar()` 中 `signal[20]` 无边界写入 → 栈缓冲区溢出

- **严重程度**：严重（栈越界写，可破坏栈帧）
- **文件/行号**：`dwm.c:1248-1333`（声明 1263、写入 1291）
- **相关函数**：`clickstatusbar()`（经 `buttonpress()` 的 `ClkStatusText` 分支到达，695）
- **问题描述**：从 `^s` 到下一个 `^` 之间的每个字符都执行 `signal[signalindex++] = stext[offset];`，以 20 字节栈数组接收任意长度的信号名。
- **触发条件**：状态文本含 `^s` + ≥20 个字符 + `^`，然后用户点击状态栏文本区（`config.h:212-216` 绑定了 5 个鼠标键）。文本同样由任意本地 X 客户端写入 root `WM_NAME`。
- **代码依据**：
```c
1263:         char signal[20];
1264:         char text[100];
...
1276:                                 memset(signal, '\0', sizeof(signal));
...
1290:                 if (issignal) { // 逐位读取signal
1291:                         signal[signalindex++] = stext[offset];   /* 无边界检查 */
1292:                 }
```
- **可能造成的影响**：覆盖相邻局部 `text[100]` 与保存的返回地址，可导致崩溃，最坏是可控的栈破坏（状态文本外部可控）。
- **修复建议**：`if (issignal && signalindex < (int)sizeof(signal) - 1) signal[signalindex++] = stext[offset];`，并对字符做白名单 `[A-Za-z0-9_-]` 过滤（同步解决严重-4）。
- **结论可信度**：**高（已实测：ASan `stack-buffer-overflow WRITE of size 1` @ dwm.c:1291）**

---

### 【严重-4】状态文本进入 `system()`：命令注入 + 未初始化栈读取

- **严重程度**：严重（本地任意命令执行面 + UB）
- **文件/行号**：`dwm.c:1263`（未初始化 `signal`）、`dwm.c:1331-1332`（`sprintf` + `system`）；下游 `statusbar/statusbar.c:566-570`
- **相关函数**：`clickstatusbar()` / `statusbar.c: click()`
- **问题描述**：
  1. `signal` 只在命中 `^s` 时才 `memset`；状态文本不含 `^s` 时它是**未初始化的栈内容**，却直接以 `%s` 拼进 shell 命令。`updatestatus()` 的默认文本 `"^c#2D1B46^^b#335566^:) ^d^"`（3028）本身就没有 `^s`，启动后到状态栏首次 `xsetroot` 之间点击必然命中。
  2. `signal` 无引号、无校验直接拼进 `system()`，而它来自 root `WM_NAME` → **任何本地 X 客户端都可注入**，用户点击状态栏即以 dwm 用户身份执行任意命令（经 `statusbar.c:click()` 二次拼接，`signal` 也是 `argv[1]` 原样进 `bash ... %s.sh click %s`）。
- **触发条件**：`xsetroot -name '^s;命令;^'` 后点击；或默认状态下点击状态栏任意信号区。
- **代码依据**：
```c
1263:         char signal[20];                                     /* 未初始化 */
...
1331:         sprintf(text, "dwm_statusbar %s %s &", signal, button);
1332:         system(text);
```
```c
// statusbar/statusbar.c:566-570
void click(char *signal, char *button) {
        char script[256] = "";
        snprintf(script, sizeof(script), "bash %s/%s.sh click %s", packages, signal, button);
        system(script);
}
```
- **可能造成的影响**：命令注入（CWE-78）；未初始化读（CWE-908）导致 `%s` 可能越过 20 字节继续读栈并写爆 `text[100]`；`system()` 阻塞事件循环且返回值未检查。
- **修复建议**：`char signal[20] = {0};`；写入前做白名单；改用 `snprintf(text, sizeof text, "%s %s %s", "dwm_statusbar", signal, button)`；长参数不经过 shell（`fork()+execvp()`，与 `spawn()` 一致）。
- **结论可信度**：**高（代码路径直接可读，无任何校验）**

---

### 【严重-5】状态栏颜色码可触发 `die()` → 窗口管理器整体退出

- **严重程度**：严重（外部输入引发的确定性 DoS）
- **文件/行号**：`dwm.c:1187`、`dwm.c:1202` → `drw.c:163-171`（`drw_clr_create`）
- **相关函数**：`drawstatusbar()` / `drw_clr_create()`
- **问题描述**：状态文本 `^cXXXXXXXX` 后 7 字节被直接当作颜色名传入 `drw_clr_create()`，而它在 `XftColorAllocName()` 失败时调用 `die()`，`die()` 直接 `exit(1)`（`util.c:17-29`）。
- **触发条件**：`xsetroot -name '^c#zzzzzz^...'`（任意非法颜色名），下一次 `drawbar`/`updatestatus` 立即终止 dwm。
- **代码依据**：
```c
// dwm.c:1187
drw_clr_create(drw, &drw->scheme[ColFg], buf8);
// drw.c:163-171
void drw_clr_create(Drw *drw, Clr *dest, const char *clrname) {
        if (!drw || !dest || !clrname) return;
        if (!XftColorAllocName(drw->dpy, DefaultVisual(drw->dpy, drw->screen),
                               DefaultColormap(drw->dpy, drw->screen), clrname, dest))
                die("error, cannot allocate color '%s'", clrname);
}
```
- **可能造成的影响**：任何本地 X 客户端一行命令即可杀掉用户的窗口管理器（DoS）；`die()` 不清理，root 上残留属性。
- **修复建议**：`drawstatusbar` 中先校验 `buf8` 形如 `#RRGGBB`；或让 `drw_clr_create` 返回 `int` 而不 `die()`，失败时保留上一个颜色。
- **结论可信度**：**高（已实测：dwm 退出码 1）**

---

### 【严重-6】隐藏窗口栈未与 `Client` 生命周期联动 → 释放后使用（UAF）

- **严重程度**：严重（heap-use-after-free）
- **文件/行号**：`dwm.c:419`（`hiddenWinStack[100]`）、`dwm.c:1605`（入栈）、`dwm.c:2550-2558`（出栈）、`dwm.c:2725-2740`（`restorewin` 关键 2728）、`dwm.c:2805-2826`（`unmanage`，全函数无栈清理）
- **相关函数**：`hide()` / `show()` / `restorewin()` / `unmanage()` / `destroynotify()`
- **问题描述**：`hide()` 把 `Client *` 压入全局数组，但 `unmanage()` 只 `free(c)`，从不摘除栈中条目；`restorewin()` 会遍历该数组并对元素调用 `HIDDEN()`（内部 `getstate(c->win)`，读已释放内存）与 `ISVISIBLE()`（读 `c->mon`）。
- **触发条件**：`super+i`（`hidewin`）隐藏窗口 → 该应用退出/崩溃/被杀 → `DestroyNotify` → `unmanage(c, 1)` → `free(c)`；随后 `super+shift+i`（`restorewin`）。
- **代码依据**：
```c
1605:         hiddenWinStack[++hiddenWinStackTop] = c;      /* 压栈 */
2822:         free(c);                                      /* unmanage 直接 free，无栈清理 */
...
2728:                 if (HIDDEN(hiddenWinStack[i]) && ISVISIBLE(hiddenWinStack[i])) {  /* UAF 读 */
```
- **可能造成的影响**：读取已释放堆内存；如果该地址被新的 `manage()`（`ecalloc(1, sizeof(Client))`）复用，`show()/focus()` 会操作用户的**另一个**窗口；最坏崩溃或 `selmon->sel` 被置成错误对象。
- **修复建议**：抽出 `hiddenstack_remove(Client *c)`（按指针查找→移位→`top--`），在 `unmanage()` 的 `free(c)` 之前调用，并让 `show()` 复用它（同时删掉 `restorewin()` 里的手工移位 2732-2735）。
- **结论可信度**：**高（已实测：ASan `heap-use-after-free` @ dwm.c:2728）**

---

## 二、高（确定存在 / 强触发条件）

---

### 【高-1】`show()` 无条件 `hiddenWinStackTop--` → 越界写 `hiddenWinStack[-1]` + 隐藏窗口永久丢失

- **严重程度**：高（写越界到 `.bss`，会破坏相邻全局量）
- **文件/行号**：`dwm.c:2550-2558`（关键 2556）、`dwm.c:1605`
- **相关函数**：`show()` / `hide()` / `hideotherwins()` / `togglemonocle()` / `togglewin()` / `togglescratch()` / `focuspreviewwin()`
- **问题描述**：入栈由 `!HIDDEN(c)` 守护、出栈仅由 `HIDDEN(c)` 守护，两者不对偶；`show()` 既不校验 `c` 是否在栈中、也不校验 `top` 下界，且不摘除数组条目。
- **触发条件**：
  - 启动时已存在 `WM_STATE == IconicState` 的窗口：`scan()`（2297/2307）会管理它，`manage()` 只在 `!HIDDEN(c)` 时 `XMapWindow`（1789-1790）→ 该窗口 HIDDEN 但**不在栈中**；随后 `togglemonocle`(Mod+o) / 点标题栏 `togglewin`(Button3) / `togglescratch`(Mod+s) 对其它窗口做 `show()` → `top` 变负 → 下一次 `hide()` 写 `hiddenWinStack[-1]`。
  - 常见场景：隐藏若干窗口后重启 dwm（隐藏窗口在 X 侧就是 Iconic+unmapped）。
  - 另有“非栈顶 show”：隐藏 A、B 后 `show(A)` → `top` 减到 0，数组仍是 `[A,B]`，B 从此无法被 `restorewin()` 找到（永久丢失）。
- **代码依据**：
```c
2550: void show(Client *c) {
2551:         if (!c || !HIDDEN(c)) return;
2554:         XMapWindow(dpy, c->win);
2555:         setclientstate(c, NormalState);
2556:         hiddenWinStackTop--;        /* 无条件，无下界、无条目摘除 */
2557:         arrange(c->mon);
```
- **可能造成的影响**：`hiddenWinStack[-1]` 写越界（`.bss` 相邻为 `dpy/selmon/mons/drw` 等关键全局，崩溃难以定位）；隐藏窗口状态机永久错乱（`restorewin` 失效）。
- **修复建议**：见【严重-6】：`show()` 改为“查找到即删除并 `top--`，找不到不动 `top`”；`hide()` 增加 `if (hiddenWinStackTop + 1 >= (int)LENGTH(hiddenWinStack))` 保护。
- **结论可信度**：高

---

### 【高-2】`hide()` 压栈无上界检查 → 第 101 个隐藏窗口越界写

- **严重程度**：高
- **文件/行号**：`dwm.c:419`、`dwm.c:1605`（调用点 `hide()` 1585-1607）
- **相关函数**：`hide()` / `hideotherwins()`（`config.h:206` 绑定到左键点击窗口标题）
- **问题描述**：`static Client *hiddenWinStack[100]`，`hiddenWinStack[++hiddenWinStackTop]` 无容量判断。
- **触发条件**：同一 monitor 可见客户端 ≥101（最快路径是一次 `hideotherwins` 把该 tag 的其余窗口全部 hide）；叠加【严重-6】（销毁不摘条目）后更易达到。
- **代码依据**：
```c
419:  static Client *hiddenWinStack[100];
1605:         hiddenWinStack[++hiddenWinStackTop] = c;
```
- **可能造成的影响**：越界写静态区，破坏相邻全局（`dpy`/`selmon`/`mons`/`drw`）→ 必崩或随机行为。
- **修复建议**：加容量检查（满则忽略并记录，或改动态数组 `realloc`）。
- **结论可信度**：高

---

### 【高-3】`tempClients[100]` 无边界检查（两处）→ 栈缓冲区溢出

- **严重程度**：高
- **文件/行号**：`dwm.c:1411`/`1423`（`focusstack`）、`dwm.c:3688`/`3702`（`direction_select`）
- **相关函数**：`focusstack()`、`direction_select()`（经 `focusdir` 3852、`exchange_client` 3944，`config.h:162-170`）
- **问题描述**：两函数用固定 100 元素栈数组收集可见客户端，`last++` / `tempClients[last] = c` 无上界判断。
- **触发条件**：`selmon` 可见客户端 ≥101（`issingle` 为真时连隐藏客户端一起计入），然后按 `super+h/j/k/l` 或 `super+shift+h/j/k/l`。
- **代码依据**：
```c
1411:         Client *tempClients[100];
1417:         for (c = selmon->clients; c; c = c->next) {
1418:                 if (ISVISIBLE(c) && (issingle || !HIDDEN(c))) {
1419:                         last++;
1420:                         tempClients[last] = c;      /* 越界写栈 */
```
- **可能造成的影响**：栈缓冲区溢出（写入指针值），破坏返回地址/邻近局部变量。
- **修复建议**：`if (last + 1 >= (int)LENGTH(tempClients)) break;`，或按客户端数量 `ecalloc` 并在返回前 `free`。
- **结论可信度**：高

---

### 【高-4】systray 初始化失败后 `systray == NULL` 但 `showsystray == 1` → 多处空指针解引用

- **严重程度**：高（启动即崩）
- **文件/行号**：`dwm.c:3106-3115`（置 NULL）、`dwm.c:1518-1525`（`getsystraywidth`）、`dwm.c:3596-3603`（`wintosystrayicon`）、`dwm.c:725-729`（`cleanup`）、`dwm.c:2846-2868`（`updatebars`）、`dwm.c:2629-2646`（`togglebar`）
- **相关函数**：`updatesystray()` / `getsystraywidth()` / `wintosystrayicon()` / `cleanup()` / `updatebars()`
- **问题描述**：拿不到 `_NET_SYSTEM_TRAY_S0` selection 时 `free(systray); systray = NULL;`，但全局 `showsystray`（`config.h:3`，默认 1）不变；其余所有使用点只判断 `showsystray` 就解引用 `systray->`。
- **触发条件**：启动 dwm 时已有别的进程（另一 dwm、stalonetray、残留选择所有者）持有该 selection。`setup()` 里 `updatesystray()`(2512) → `updatebars()`(2514) → `getsystraywidth()` 立刻解引用。
- **代码依据**：
```c
3111:                         fprintf(stderr, "dwm: unable to obtain system tray.\n");
3112:                         free(systray);
3113:                         systray = NULL;
3114:                         return;
...
1521:         if (showsystray)
1522:                 for (i = systray->icons; i; ... )      /* systray == NULL */
...
3600:         if (!showsystray || !w) return i;
3601:         for (i = systray->icons; i && i->win != w; i = i->next)
```
- **可能造成的影响**：启动段错误；此外失败分支只 `free(systray)` 不 `XDestroyWindow(systray->win)`，已创建的托盘窗口泄漏，且每次 `updatesystray()` 都会再建一个新窗口。
- **修复建议**：失败分支置 `showsystray = 0;` 并 `XDestroyWindow(dpy, systray->win);`；同时所有使用点改为 `if (showsystray && systray)`。
- **结论可信度**：高（代码路径明确，触发概率低但后果是启动崩溃）

---

### 【高-5】预览模块：`getwindowximage()` 未判空 + `scaledownimage()` 除零 → 崩溃

- **严重程度**：高
- **文件/行号**：`dwm.c:3316-3345`（`getwindowximage`：3318 未检查 `XGetWindowAttributes`、3319-3320 `format` 未判空、3324 `XCreatePixmap` 未判空、3336 `XGetImage` 未判空、3340-3343 直接写 `img->*`）、`dwm.c:3347-3369`（`scaledownimage`：3349-3350 除零、3354 `XCreateImage` 未判空、3357 `malloc` 未判空）、`dwm.c:3380-3381`（`cw/ch` 计算）、`dwm.c:3419-3439`（对 `scaled_image` 无判空直接解引用）
- **相关函数**：`getwindowximage()` / `scaledownimage()` / `setpreviewwins()` / `previewallwin()`
- **问题描述**：
  1. `attr` 未初始化即使用；`XRenderFindVisualFormat()` 可返回 NULL（visual 无 PictFormat / RENDER 不可用）→ `format->type` 空指针解引用；`XGetImage()` 失败返回 NULL → `img->red_mask` 空指针解引用；`scaledownimage()` 不检查上游返回值。
  2. `factor_w = orig_image->width / cw` 中 `cw = (m->ww - 2*gappo)/cols`，`gappo` 在预览里硬编码 60 → `m->ww` 落在 `[120, 120+cols)` 时 `cw == 0` → **SIGFPE**（`ch` 同理）。
  3. `XCreateImage`/`malloc` 失败时返回 NULL 后立即解引用。
- **触发条件**：`super+Tab`（`previewallwin`，`config.h:120`）；窄工作区（Xinerama 分区、竖屏、`sidepad` 影响）配合 `cw==0`；无 RENDER 扩展的环境。
- **代码依据**：
```c
3318:         XGetWindowAttributes(dpy, c->win, &attr);
3319:         XRenderPictFormat *format = XRenderFindVisualFormat(dpy, attr.visual);
3320:         int hasAlpha = (format->type == PictTypeDirect && format->direct.alphaMask);
...
3336:         XImage *img = XGetImage(dpy, pixmap, 0, 0, c->w, c->h, AllPlanes, ZPixmap);
3340:         img->red_mask = format2->direct.redMask << format2->direct.red;
...
3349:         int factor_w = orig_image->width / cw + 1;
3350:         int factor_h = orig_image->height / ch + 1;
```
- **可能造成的影响**：SIGSEGV / SIGFPE，dwm 直接死亡。
- **修复建议**：`if (!XGetWindowAttributes(...)) return NULL; if (!format) return NULL; if (!img) return NULL;`；`cw/ch` 用 `MAX(1, ...)` 且入口 `if (!cw || !ch) return NULL;`；`XCreateImage`/`malloc` 判空后 `XDestroyImage(orig_image)` 再返回；`setpreviewwins` 对 NULL 跳过。
- **结论可信度**：高（缺少判空与除零为代码事实；具体触发依赖屏幕尺寸）

---

### 【高-6】`previewallwin()` 的嵌套事件循环吞掉所有非预览事件，并依赖“吞掉自己产生的 UnmapNotify”

- **严重程度**：高（状态一致性风险，属“需要进一步验证”的一类）
- **文件/行号**：`dwm.c:3474-3530`（`while (1) { XNextEvent(...) }`）、`dwm.c:3431`（`setpreviewwins` 里对所有客户端 `XUnmapWindow`）
- **相关函数**：`previewallwin()` / `setpreviewwins()` / `focuspreviewwin()`
- **问题描述**：
  1. 模态循环只处理 `KeyPress`/`ButtonPress`/`EnterNotify`/`LeaveNotify`，其它事件（`MapRequest`、`DestroyNotify`、`UnmapNotify`、`ConfigureRequest`、`PropertyNotify`、`ClientMessage`）读完即丢；不检查 `running`，无 `Escape` 取消路径。
  2. `setpreviewwins()` 对**所有**受管客户端 `XUnmapWindow`，这些 `UnmapNotify` 会命中 `unmapnotify()` → `unmanage(c, 0)`。当前“能用”完全依赖嵌套循环把它们读掉丢弃（`hide()` 需要临时摘 `SubstructureNotifyMask` 才敢 unmap，见 1596-1601，正说明这一点）。
- **触发条件**：预览期间有新窗口映射（`MapRequest` 被吞 → “程序没启动”）；有窗口被销毁（`DestroyNotify` 被吞 → 幽灵 Client）；收到 `SIGTERM` 无法退出；**若预置的 `UnmapNotify` 在用户 Enter/点击之后仍有未读完的队列项，循环结束后 `run()` 会处理它们 → 所有客户端被 unmanage**（事件顺序依赖，需要进一步验证）。
- **代码依据**：
```c
3475:         while (1) {
3476:                 XNextEvent(dpy, &event);
3477:                 if (event.type == KeyPress) { ...
```
- **可能造成的影响**：WM 状态永久失步（需重启 dwm）；潜在“预览后全部窗口被 unmanage”的灾难性路径。
- **修复建议**：未识别事件转交 `handler[event.type](&event)`（或缓存后重放）；循环条件改 `while (running)` 并加 `Escape` 取消；更彻底的做法是把预览做成 `run()` 内的状态机，而不是嵌套 `XNextEvent`。
- **结论可信度**：确定（事件丢弃）/ 中（未读完 UnmapNotify 的具体后果需实测）

---

### 【高-7】X 资源泄漏：预览窗口永不销毁（每个客户端泄漏一个 X 窗口）

- **严重程度**：高（X11 资源泄漏，长期运行累积）
- **文件/行号**：`dwm.c:3420-3421`（`XCreateSimpleWindow`）、`dwm.c:3447-3448`（只 `XUnmapWindow`）、`dwm.c:2805-2826`（`unmanage` 不清理）；全文件无 `XDestroyWindow(dpy, c->preview.win)`
- **相关函数**：`setpreviewwins()` / `focuspreviewwin()` / `unmanage()`
- **问题描述**：`c->preview.win` 创建后从不销毁；`unmanage()` 只 `free(c)` 丢弃该字段。窗口已 `XSelectInput(ButtonPress|Enter|Leave)`，仍挂在 root 上，服务端资源永久占用；`cleanup()` 也不回收。
- **触发条件**：任意一次 `super+Tab` 预览后被预览的客户端关闭/退出。
- **代码依据**：
```c
3420:                 if (!c->preview.win)
3421:                         c->preview.win = XCreateSimpleWindow(dpy, root, ...);
...
3447:                 if (c->preview.win) {
3448:                         XUnmapWindow(dpy, c->preview.win);      /* 只有 unmap */
```
- **可能造成的影响**：每次预览为每个客户端泄漏一个 X 窗口（含 backing store）；长时间使用后 X 服务端对象数持续增长。
- **修复建议**：`unmanage()` 中 `if (c->preview.win) { XDestroyWindow(dpy, c->preview.win); c->preview.win = 0; }`；或在 `focuspreviewwin()` 结束时统一销毁并置 0。
- **结论可信度**：高（grep 全文确认无销毁调用）

---

## 三、中（确定存在的泄漏/逻辑/鲁棒性问题）

---

### 【中-1】`Monitor->pertag` 泄漏（显示器热插拔时按次累积）

- **严重程度**：中（运行期累积泄漏）
- **文件/行号**：`dwm.c:944`（`createmon` 分配）vs `dwm.c:741-753`（`cleanupmon` 只 `free(mon)`）；触发点 `dwm.c:2944-2948`（`updategeom` 显示器减少分支）
- **相关函数**：`createmon()` / `cleanupmon()` / `updategeom()`
- **问题描述**：`m->pertag = ecalloc(1, sizeof(Pertag))`，但 `cleanupmon()` 不释放它。
- **触发条件**：Xinerama 显示器减少/`configurenotify` 触发 `updategeom()` 删除 monitor。
- **代码依据**：
```c
944:         m->pertag = ecalloc(1, sizeof(Pertag));
...
749:         XUnmapWindow(dpy, mon->barwin);
750:         XDestroyWindow(dpy, mon->barwin);
753:         free(mon);                 /* 缺 free(mon->pertag); */
```
- **可能造成的影响**：每次 monitor 减少泄漏约 `sizeof(Pertag)`（含 10 组数组，数百字节），长期插拔累积。
- **修复建议**：`cleanupmon()` 加 `free(mon->pertag);`。
- **结论可信度**：高

---

### 【中-2】`cleanup()` 的三处释放不完整

- **严重程度**：中（退出期 + 一次性）
- **文件/行号**：`dwm.c:732-733`（`scheme`）、`dwm.c:725-729`（systray）、`dwm.c:2507-2510`（`setup`）
- **相关函数**：`cleanup()` / `setup()` / `clientmessage()`
- **问题描述**：
  1. `scheme = ecalloc(LENGTH(colors)+1, sizeof(Clr *))` 只释放了元素指向的内存，**指针数组本体从未 `free(scheme)`**；且元素用 `free()` 而非 `drw_clr_free()` → `XftColorAllocName` 的 colormap 单元未 `XftColorFree`。
  2. `cleanup()` 的 systray 分支只 `free(systray)`，`systray->icons` 链表上的每个 `Client`（766 `calloc`）从未 `free`，其 X 窗口也未销毁（`XDestroyWindow(systray->win)` 不销毁已 reparent 的子窗口）。
- **代码依据**：
```c
725:         if (showsystray) {
726:                 XUnmapWindow(dpy, systray->win);
727:                 XDestroyWindow(dpy, systray->win);
728:                 free(systray);                    /* 缺 icons 链表释放/X 窗口销毁 */
729:         }
...
732:         for (i = 0; i < LENGTH(colors) + 1; i++)
733:                 free(scheme[i]);                  /* 缺 drw_clr_free；且缺 free(scheme); */
```
- **可能造成的影响**：退出时内存/colormap/窗口泄漏（进程即将结束，但 `cleanup()` 的设计意图是干净还原 X 状态）。
- **修复建议**：`for (i…) { drw_clr_free(drw, scheme[i]); free(scheme[i]); } free(scheme);`；systray 分支 `while (systray->icons) removesystrayicon(systray->icons);`（并先 `XDestroyWindow` 图标窗口）。
- **结论可信度**：高

---

### 【中-3】`updategeom()` Xinerama 分支：`info` 未判空、`nn==0` 时 `selmon` 悬垂 / `mons` 变 NULL

- **严重程度**：中（触发条件极端，后果是崩溃）
- **文件/行号**：`dwm.c:2900-2910`、`dwm.c:2944-2948`、`dwm.c:2963-2966`
- **相关函数**：`updategeom()`
- **问题描述**：
  1. `info = XineramaQueryScreens(dpy, &nn);` 后直接 `ecalloc(nn, ...)` 与 `info[i]`，未判 `info == NULL`（失败时 `nn` 甚至可能未定义）；`nn == 0` 时 `ecalloc(0, …)` 可能返回 NULL → `die()`。
  2. 显示器减少分支：`if (m == selmon) selmon = mons; cleanupmon(m);` —— 当 `m == mons`（即 `nn == 0`、`n == 1`）时先把 `selmon` 指向 `mons` 再 `free` 它，`selmon` 悬垂；随后 `selmon = wintomon(root)`（2965）在 `mons == NULL` 下返回 NULL → 后续 `selmon->` 解引用崩溃。
- **代码依据**：
```c
2900:                 XineramaScreenInfo *info = XineramaQueryScreens(dpy, &nn);
2906:                 unique = ecalloc(nn, sizeof(XineramaScreenInfo));
2909:                         if (isuniquegeom(unique, j, &info[i]))    /* info 未判空 */
...
2946:                                 if (m == selmon)
2947:                                         selmon = mons;
2948:                                 cleanupmon(m);                    /* m 可能就是 mons */
```
- **可能造成的影响**：空指针解引用 / 释放后使用 → dwm 崩溃（热插拔场景下可能持续复现）。
- **修复建议**：`if (!info) { nn = 0; }`；`nn == 0` 时退化为默认单屏分支并保证 `mons` 至少 1 个；`if (m == selmon) selmon = (m == mons) ? mons->next : mons;`（并在 `mons == NULL` 时重建）。
- **结论可信度**：中（代码缺陷确定，触发需 Xinerama 返回 0/失败）

---

### 【中-4】`gettextprop()`：`nitems == 0` 早返回泄漏 `name.value`，`strncpy` 用目标长度而非源长度

- **严重程度**：中
- **文件/行号**：`dwm.c:1527-1548`（关键 1535、1538、1542）
- **相关函数**：`gettextprop()`（`updatetitle` 3146、`updatestatus` 3025 调用，事件驱动高频路径）
- **问题描述**：
  1. `if (!XGetTextProperty(dpy, w, &name, atom) || !name.nitems) return 0;` —— `XGetTextProperty` 成功但 `nitems==0` 时 `name.value` 已分配，直接 return 造成 **Xlib 内存泄漏**（每次属性变更一次）。
  2. `strncpy(text, (char *)name.value, size - 1)` 以目标长度拷贝：`name.value` 长度恰为 `nitems`，不保证 NUL 结尾；当 `nitems < size-1` 且值内无 NUL 时 `strncpy` 会读过 `value` 的边界。
- **触发条件**：客户端写入空的 `_NET_WM_NAME`/`WM_NAME`（泄漏）；或写入无 NUL 结尾的属性（越界读）。
- **代码依据**：
```c
1535:         if (!XGetTextProperty(dpy, w, &name, atom) || !name.nitems)
1536:                 return 0;                       /* name.value 泄漏 */
1538:         if (name.encoding == XA_STRING)
1539:                 strncpy(text, (char *)name.value, size - 1);
```
- **可能造成的影响**：随属性刷新累积的 Xlib 堆泄漏；恶意客户端的越界读。
- **修复建议**：`if (XGetTextProperty(...)) { if (name.nitems && name.value) { …拷贝 MIN(name.nitems, size-1)… } if (name.value) XFree(name.value); }`。
- **结论可信度**：高

---

### 【中-5】`movemouse()` 在 `getrootptr()` 失败时泄漏指针 grab

- **严重程度**：中
- **文件/行号**：`dwm.c:1843-1848`（`XGrabPointer` 成功、`getrootptr` 失败直接 `return`；`XUngrabPointer` 只在 1895）
- **相关函数**：`movemouse()`
- **问题描述**：`XGrabPointer` 成功后若 `getrootptr(&x,&y)` 返回 0 直接 `return`，未 `XUngrabPointer`。整个 X 输入被 dwm 独占。
- **触发条件**：`XQueryPointer` 在 grab 后瞬间失败（root 异常/显示器热插拔竞态）。
- **代码依据**：
```c
1844:         if (XGrabPointer(dpy, root, False, MOUSEMASK, ...) != GrabSuccess)
1845:                 return;
1847:         if (!getrootptr(&x, &y))
1848:                 return;                    /* 未 XUngrabPointer */
```
- **可能造成的影响**：鼠标/键盘被 WM 独占，会话表现为“卡死”（需重启 dwm）。
- **修复建议**：`if (!getrootptr(&x, &y)) { XUngrabPointer(dpy, CurrentTime); return; }`。
- **结论可信度**：高（与上游同源，触发概率低）

---

### 【中-6】`updatesystrayicongeom()` 除零 + `MAX` 与注释意图相反（托盘超宽 → `drw_map` 宽度下溢 → X 错误致退出）

- **严重程度**：中
- **文件/行号**：`dwm.c:3034-3052`（3042、3049 除零；3040 无上限）、`dwm.c:3124-3125`（`MAX(i->w - 6, bh - 6)`）、`dwm.c:1095`（`drw_map(..., m->ww - system_w, bh)`）、`dwm.c:3624-3638`（`xerror` 白名单）
- **相关函数**：`updatesystrayicongeom()` / `updatesystray()` / `drawbar()` / `resizebarwin()`
- **问题描述**：
  1. `i->w = (int)((float)bh * ((float)w / (float)h));` —— `h == 0` 时浮点除零 → `inf/NaN` → 转 `int` 是 UB。
  2. 注释写“限制过大的图标”，代码却用 `MAX(i->w - 6, bh - 6)`（只限下界）。上报超大宽度的图标使 `getsystraywidth()` 返回巨大值 → `m->ww - system_w` 无符号下溢 → `XCopyArea` 触发 `BadMatch/BadValue`，而 `xerror()` 白名单只含 `X_CopyArea + BadDrawable` → 落到 `xerrorxlib` 默认处理器 → **dwm 退出**。
- **触发条件**：tray 客户端（可被任意程序 dock）上报 `height == bh` 且 width 极大；或 0 高度。
- **代码依据**：
```c
3040:                 else if (h == bh) i->w = w;              /* 无上限 */
3042:                         i->w = (int)((float)bh * ((float)w / (float)h));   /* h==0 除零 */
...
3124:                 XMoveResizeWindow(dpy, i->win, i->x + 3, 0 + 3, MAX(i->w - 6, bh - 6),
...
1095:         drw_map(drw, m->barwin, 0, 0, m->ww - system_w, bh);   /* 可下溢 */
```
- **可能造成的影响**：UB（除零）/ dwm 崩溃；状态栏布局错乱。
- **修复建议**：`h = MAX(h, 1);` 并把 `i->w` 夹到 `bh`（`MIN`）；`resizebarwin`/`drawbar` 对 `m->ww - system_w` 用 `MAX(0, …)`；`xerror` 白名单补 `X_CopyArea + BadMatch`。
- **结论可信度**：高

---

### 【中-7】`updatesizehints()` 对客户端可控的 aspect 值做除法（可为 0）

- **严重程度**：中
- **文件/行号**：`dwm.c:3016-3021`
- **相关函数**：`updatesizehints()` → `applysizehints()`（`dwm.c:549-560`）
- **问题描述**：`c->mina = (float)size.min_aspect.y / size.min_aspect.x;`，`min_aspect.x == 0`（客户端 `XSetWMNormalHints` 可设）→ 除零得 `inf`；随后 `applysizehints` 中 `*w = *h * c->maxa + 0.5` / `*h = *w * c->mina + 0.5` 会得到 `inf/NaN` → 转 `int` 为 UB。
- **触发条件**：任意客户端设置 `PAspect` 且 `min_aspect.x = 0` 或 `max_aspect.y = 0`。
- **代码依据**：
```c
3018:                 c->mina = (float)size.min_aspect.y / size.min_aspect.x;
3019:                 c->maxa = (float)size.max_aspect.x / size.max_aspect.y;
```
- **可能造成的影响**：UB/布局异常（不上报为崩溃但属未定义行为）。
- **修复建议**：`if (size.min_aspect.x > 0 && size.max_aspect.y > 0 && size.min_aspect.y >= 0 && size.max_aspect.x > 0) { … } else c->maxa = c->mina = 0.0;`；并在 `applysizehints` 里夹取 `*w/*h` 的上界。
- **结论可信度**：高

---

### 【中-8】`drawbar()`/`drw_text()` 的 `int → unsigned` 下溢（任务栏宽度为负）

- **严重程度**：中
- **文件/行号**：`dwm.c:1059-1078`（`empty_w`/`w` 计算）、`dwm.c:1067`、`dwm.c:1074`（`drw_text(..., w, ...)`）、`drw.c:255-257`（`w -= lpad` 无符号）
- **相关函数**：`drawbar()` / `drw_text()`
- **问题描述**：`empty_w = m->ww - x - status_w - system_w - 2*sp - (...)` 在窗口多/状态文本长时为负；`w = tasks_num ? empty_w / tasks_num : 0` 可能为负，作为 `unsigned int` 传给 `drw_text` 后 `w -= lpad` 再次下溢成巨大值 → `ew > w` 永不成立 → 文本不被截断，绘制越界（被 drawable 裁剪但会与相邻 task 重叠）。
- **触发条件**：同一 tag 可见窗口很多或状态文本很长（状态文本可由任意 X 客户端塞长）。
- **代码依据**：
```c
1067:         w = tasks_num ? empty_w / tasks_num : 0;      /* 可为负 */
1074:         x = drw_text(drw, x, 0, w, bh, lrpad / 2, c->name, 0);
// drw.c
255:         x += lpad;
256:         w -= lpad;                                    /* unsigned 下溢 */
```
- **可能造成的影响**：任务栏绘制错乱/重叠（无崩溃）。
- **修复建议**：`w = tasks_num ? MAX(0, empty_w / tasks_num) : 0;` 并在 `drw_text` 入口 `if ((int)w < 0) w = 0;`。
- **结论可信度**：高

---

### 【中-9】`clickstatusbar()`：边界判断取反条件失效 + 循环条件先读后判导致 `stext[1024]` 越界读

- **严重程度**：中
- **文件/行号**：`dwm.c:1249`（恒假条件）、`dwm.c:1298-1306`（无界循环）
- **相关函数**：`clickstatusbar()`
- **问题描述**：
  1. `if (!arg->i && arg->i < 0) return;` 逻辑上恒假（原意应为 `||`）→ `arg->i <= 0` 的误判不被拦截。
  2. `while (stext[offset + ++limit] != '^' && offset + limit < max)` 先读 `stext[offset+limit]` 再判界；且以 `'\0'` 为界不起作用（`'\0' != '^'`）→ 任何末尾不带 `^` 的文本段都会一路读到 `stext[1024]` 才退出。**正常状态栏输出（最后一段不带 `^`）每次点击都会命中**。
- **触发条件**：点击状态栏文本区（常态化）。
- **代码依据**：
```c
1249:         if (!arg->i && arg->i < 0) return;
...
1298:                         while (stext[offset + ++limit] != '^' && offset + limit < max)
1299:                                 ;
1300:                         if (offset + limit == max)
1301:                                 break;
1304:                         strncpy(text, stext + offset, limit);   /* limit 可达 1023，text 仅 100 */
```
- **可能造成的影响**：全局变量越界读（UB）；`strncpy` 在有长纯文本段时理论上可写超 `text[100]`（当前受限：只有 `stext` 中距下一个 `^` 超过 99 字符时才发生）。
- **修复建议**：`if (arg->i <= 0) return;`；循环改 `while (offset + limit < max && stext[offset + limit] != '^') limit++;`；`strncpy(text, stext+offset, MIN(limit, sizeof(text)-1)); text[sizeof(text)-1] = '\0';`。
- **结论可信度**：**高（已实测：ASan `global-buffer-overflow` @ dwm.c:1298，读 `stext[1024]`）**

> 交叉验证注记：某 subagent 曾判断此处 `max = sizeof(stext)` 是指针大小（8），该结论**不成立**——`stext` 是文件作用域数组（`dwm.c:385`），`sizeof(stext) == 1024`，ASan 报告也证实读到 `stext+1024`。该条已剔除，只保留上述真实缺陷。

---

### 【中-10】`getatomprop()` 把同一 `&dl` 同时传给 `nitems` 与 `bytes_after`

- **严重程度**：中（systray XEmbed 语义失效）
- **文件/行号**：`dwm.c:1472-1491`（关键 1483、1487）
- **相关函数**：`getatomprop()` / `updatesystrayiconstate()`
- **问题描述**：`XGetWindowProperty(..., &da, &di, &dl, &dl, &p)`：两个出参指向同一变量，后写的 `bytes_after` 覆盖 `nitems`；`if (da == xatom[XembedInfo] && dl == 2)` 实际比较的是 `bytes_after`，而正常情况 `bytes_after == 0` → `_XEMBED_INFO` 的两元素取值逻辑永远不会走，`flags` 读错，`updatesystrayiconstate()` 的 XEMBED_MAPPED 状态判定失效。
- **触发条件**：托盘图标设置 `_XEMBED_INFO` 属性（常态）。
- **代码依据**：
```c
1483:         if (XGetWindowProperty(dpy, c->win, prop, 0L, sizeof atom, False, req, &da, &di, &dl, &dl,
1484:                                &p) == Success && p) {
1485:                 atom = *(Atom *)p;
1486:                 if (da == xatom[XembedInfo] && dl == 2)
1487:                         atom = ((Atom *)p)[1];
```
- **可能造成的影响**：托盘图标显隐状态不同步，非崩溃。
- **修复建议**：增加独立变量 `unsigned long n;` 并把 `n` 传给 `nitems` 出参。
- **结论可信度**：高

---

### 【中-11】补丁之间的状态一致性冲突（`pertag` 与 `tagset` 不同步；`focuspreviewwin` 强制 map 隐藏窗口；`toggleglobal` 缺 `arrange`）

- **严重程度**：中（行为错乱，长期运行易误判为“WM 抽风”）
- **文件/行号**：
  - `dwm.c:2774-2782`（`toggleview` 改 `tagset` 不更新 `pertag->curtag`）
  - `dwm.c:3456-3459`（`focuspreviewwin` 直接 `seltags ^= 1; tagset[...] = focus_c->tags;`，不同步 `pertag`）
  - `dwm.c:2579`（`showtag` 用 `pertag->curtag` 决定隐藏方向）
  - `dwm.c:3447-3450`（`focuspreviewwin` 无条件 `XMapWindow(dpy, c->win)`，未判 `HIDDEN/ISVISIBLE`）
  - `dwm.c:2784-2792`（`toggleglobal` 只 `focus(NULL)`，缺 `arrange(selmon)`）
  - `dwm.c:462-510`（`applyrules` 的 `floatposition` 用 `selmon` 而非已赋值的 `c->mon`）
  - `dwm.c:3421`（`preview.win` 未设 `override_redirect`，与 `barwin`/`systray->win` 约定不一致）
  - `dwm.c:2304-2307`（`scan()` 第二遍未过滤 `wa.override_redirect`）
  - `dwm.c:657/662`（把 `systraypinning` 当像素用）与 `dwm.c:1150/2155`（真正绘制用 `systrayspadding`）
- **相关函数**：`toggleview()` / `focuspreviewwin()` / `showtag()` / `toggleglobal()` / `applyrules()` / `scan()` / `buttonpress()`
- **问题描述**：
  1. `pertag` 的 `curtag` 只在 `view()` 更新；`toggleview()`（可产生多位 tagset）与 `focuspreviewwin()` 直接改 `tagset/seltags` 却不更新 `pertag`，后续 `incnmaster/setmfact/setlayout/togglebar` 会把状态写进错误槽，`showtag` 用旧 `curtag` 决定窗口滑出方向。
  2. `focuspreviewwin()` 无条件 `XMapWindow`：被 `hide()` 过的窗口（`WM_STATE=IconicState`、已 unmap）会被强制显示，而 dwm 侧仍认为它 `HIDDEN`（`hide()`/`restorewin()` 会提前返回，`hiddenWinStackTop` 与栈不一致，`nexttiled/focus` 跳过它）。
  3. `toggleglobal()` 后不 `arrange`，`showtag` 不运行 → 其它 tag 的窗口位置/隐藏方向未重算。
  4. `applyrules()` 中 `monitor` 与 `floatposition` 同时配置时坐标按 `selmon` 计算（当前 `config.h` 全是 `-1`，属潜在）。
  5. 预览窗口未 `override_redirect`：dwm 自己 `XMapWindow` 的 root 子窗口在部分服务端实现下会变成 `MapRequest`，`maprequest()` 会把预览窗口当客户端 `manage()`（当前靠【高-6】的“吞事件”侥幸规避）。
  6. `scan()` 第二遍（transient）未过滤 `override_redirect`，override-redirect 的 transient 菜单可能被 manage。
  7. 点击命中计算中 `systraypinning`（显示器序号）被当像素用；真实绘制用 `systrayspadding`。
- **可能造成的影响**：布局/隐藏方向/mfact/布局槽位漂移、隐藏窗口被强行显示后状态永久错位、点击命中偏移；均非内存安全，但会导致“WM 行为异常”且难以复现。
- **修复建议**：抽统一 helper 同步 `tagset` 与 `pertag`；`focuspreviewwin` 改 `if (!HIDDEN(c)) XMapWindow(...)`；`toggleglobal` 补 `arrange(selmon)`；`applyrules` 用 `c->mon`；预览窗口加 `override_redirect`；`scan()` 第二遍补 `wa.override_redirect` 过滤；命中计算改用 `systrayspadding`。
- **结论可信度**：高（均为确定的代码事实）

---

### 【中-12】`statusbar/statusbar.c` 与 `scripts/` 的确定缺陷（辅助组件）

| 位置                                                    | 问题                                                                                                                                                            | 影响                                                          | 修复建议                                                                 | 可信度           |
|---------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------|--------------------------------------------------------------------------|------------------|
| `statusbar/statusbar.c:566-570`                         | `click()` 把 `argv[1]`（= dwm 传来的 signal）无引号拼进 `system()`                                                                                              | 与【严重-4】联动构成命令注入                                  | 改用 `fork()+execv()`；或白名单校验                                      | 高               |
| `statusbar/statusbar.c:530`                             | `bat_icons[charging][(capacity+5)/10]` 无上界钳位（第二维 11）                                                                                                  | `capacity ≥ 110` 时越界读 `const char*` → 野指针 `strncpy`    | 读取后 `capacity = MIN(MAX(capacity,0),100)`                             | 高               |
| `statusbar/statusbar.c:350`、`382`                      | `cpu()` 的 `sum` 可为 0、`mem()` 的 `mem_total` 可为 0 → 除零/NaN 转 `int` UB                                                                                   | 显示异常/UB                                                   | 加 `if (!sum) return;` `if (!mem_total) return;`                         | 高               |
| `statusbar/statusbar.c:167`、`236`                      | `sscanf("%19[^:]…")` 不跳过 `/proc/net/dev` 的前导空格，只裁尾部空格                                                                                            | 接口名 ≤5 字符（`eth0`/`wlan0`）永不匹配，wifi 段静默失效     | 格式串前加空格，或同时裁前导空白                                         | 高               |
| `statusbar/statusbar.c:304-305`                         | `rx_bytes - prev_rx_bytes` 无符号回绕                                                                                                                           | 网卡 reset 后显示天文数字                                     | 仅当 `>=` 时计算，否则清零并刷新 `prev_*`                                | 高               |
| `statusbar/statusbar.c:164`、`234`                      | `tbytes` 未初始化，判断条件 `sscanf(...) >= 2` 不保证解析到第 3 项                                                                                              | 未初始化读（触发概率极低）                                    | 初始化为 0，条件改 `>= 3`                                                | 中               |
| `statusbar/statusbar.c:409` vs `scripts/set_vol.sh:5-7` | 读数走 `amixer get Master`，控制走 `pactl`                                                                                                                      | 纯 PipeWire 环境音量恒 0%                                     | 统一后端                                                                 | 中（需环境验证） |
| `statusbar/statusbar.c:449`                             | `grep -E '活动端口.*headphones'` 依赖中文 locale                                                                                                                | 非 zh_CN 下耳机图标失效                                       | 按 `$LANG` 分支或双匹配                                                  | 高               |
| `scripts/lock.sh:45`                                    | 目录不存在时用**顶层 `return`**（不终止脚本）+ 全程无 `set -e`/退出码检查                                                                                       | `i3lock -i "$final_bg"` 用不存在的路径启动 → **锁屏静默失败** | `exit 1` + `set -euo pipefail` + 启动前 `[[ -f $final_bg ]] \|\| exit 1` | 高               |
| `scripts/screen.sh:14`                                  | `xrandr --output DP-4 --same-as --output HDMI-0 --auto` 缺 `--same-as` 的输出名参数                                                                             | `same` 模式完全不可用                                         | `--same-as ${output_screen}`                                             | 中高             |
| `statusbar/packages/cpu.sh`（mem/date/wifi 同构）       | `grep 'st -t statusutil'` 与 `grep 'st -t statusutil_cpu'` 是子串关系，同一 PID 命中两次；`kill $pid1 && kill $pid2 \|\| st …` 第二个 `kill` 必失败             | toggle 语义失效（每次点击都“关掉又重开”）                     | 先判非空再 `kill`，`grep` 模式互斥                                       | 高               |
| `statusbar/packages/bat.sh:5`                           | `$charging`、`$_time` 从未赋值                                                                                                                                  | 通知多一空行、充电逻辑死代码                                  | 补实现或删行                                                             | 高               |
| `scripts/backlight.sh:14-17`                            | `awk` 浮点结果进 `[ -gt ]` 整数比较 → 钳位被跳过；`awk "…$backlight…"` 字符串拼进程序体                                                                         | 亮度不受限、脚本报错                                          | 用 `-v` 传参 + `printf '%.0f'`                                           | 高               |
| `scripts/net.sh:2`                                      | `iptables -A` 无幂等保护、无错误检查                                                                                                                            | OUTPUT 链规则堆积                                             | `-C \|\| -A`                                                             | 高               |
| `.gitignore:2-4,7` + `CMakeLists.txt`                   | `statusbar/statusbar.h`、`statusbar/packages/*`、`scripts/autostart.sh` 被忽略但为编译/运行必需；`DEF/statusbar.h` 的 `devs[]` 已与现役版本漂移（多了前导冒号） | 新 clone 无法构建；从 DEF 恢复会 wifi 全失效                  | 纳入版本控制或显式生成步骤                                               | 高               |
| `util.c:33-37`                                          | `if (tags & 1 << i)` 中 `1 << 31` 有符号移位 UB（`get_tag_bit_position`，唯一调用点 `dwm.c:2579`）                                                              | 潜在 UB，当前 `TAGMASK=0x1FF` 下不可达                        | `1u << i`                                                                | 高               |
| `util.c:17-29`                                          | `die()` 先 `vfprintf` 再 `perror`，`errno` 可能被污染                                                                                                           | 诊断信息误导（如 `calloc: Success`）                          | 进入即 `int e = errno;` 后用 `strerror(e)`                               | 中               |
| `transient.c:17-45`                                     | `while(1)` 使 `XCloseDisplay` 不可达；`XSizeHints h` 部分未初始化                                                                                               | 示例代码质量（不在构建目标内）                                | `memset` + 退出路径                                                      | 高               |

---

## 四、低 / 信息级

| #     | 严重程度 | 位置                                                                   | 问题                                                                                                                                          | 修复建议                              | 可信度 |
|-------|----------|------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------|--------|
| 低-1  | 低       | `dwm.c:2284-2288`                                                      | `runAutostart()` 的 `char cmd[100]; sprintf(cmd, "%s &", autostartscript);` 无长度约束（当前 26 字节安全）                                    | `snprintf`                            | 高     |
| 低-2  | 低       | `dwm.c:1137`、`1218`                                                   | `drawstatusbar` 中 `text = text + i + 1` 推进后又 `text = p` 复位，逻辑依赖 `p` 保存基址（当前正确但脆弱）                                    | 引入显式 `idx` 变量代替指针推进       | 中     |
| 低-3  | 低       | `dwm.c:1113`、`1182`、`1198`                                           | `textsalpha` 被 `sscanf` 解析后从未使用（`^c#rrggbbaa` 的 alpha 被静默丢弃），且未初始化                                                      | 实现 alpha 或删除代码                 | 高     |
| 低-4  | 低       | `dwm.c:1313-1330`                                                      | `switch (arg->ui)` 无 `default`，未知按钮仍以 `"L"` 执行脚本                                                                                  | 加 `default: return;`                 | 高     |
| 低-5  | 低       | `dwm.c:3451-3452`                                                      | `XDestroyImage(c->preview.scaled_image)` 后未置 NULL（当前无重复释放路径）                                                                    | 置 NULL                               | 高     |
| 低-6  | 低       | `dwm.c:2128-2141`                                                      | `removesystrayicon()` 的 `if (ii)` 恒真；若 `i` 不在链表会把 `i->next` 写进尾节点                                                             | 改用“找到才删”的写法                  | 高     |
| 低-7  | 低       | `dwm.c:775`、`1594-1595`、`2975`、`3324`                               | 多处 `XGetWindowAttributes` / `XGetModifierMapping` / `XCreatePixmap` 返回值未检查，失败时使用未初始化结构                                    | 逐一判空                              | 高     |
| 低-8  | 低       | `dwm.c:3646-3649`                                                      | `xerrorstart()` 的 `return -1` 不可达（`die()` 已 `exit`）                                                                                    | 删或改                                | 高     |
| 低-9  | 低       | `dwm.c:3352-3366`、`3040`                                              | `getwindowximage()` 篡改 `img->depth = DefaultDepth` 但 masks/data 来自 ARGB32，alpha 被丢弃；16bpp 显示器下 `XPutPixel` 语义不匹配（需实测） | 保持 depth 32 或用 ARGB visual        | 中     |
| 低-10 | 低       | `dwm.c:3474-3530`                                                      | 预览循环无取消键（只能 Return/左键退出）、`XMapWindow` 前未 clamp 坐标                                                                        | 加 Escape + clamp                     | 高     |
| 低-11 | 低       | `dwm.c:3470-3472`                                                      | 预览对未映射（隐藏/其它 tag）窗口取图，内容未定义（黑块）                                                                                     | 只预览 `ISVISIBLE && !HIDDEN`         | 高     |
| 低-12 | 低       | `dwm.c:3180-3183`                                                      | `setgap()` 无上界（连按可致 `2*gappo` 有符号溢出 UB）；`gappi/gappo` 在 `tile` 为 `int`、在 `grid/setpreviewwins` 为 `uint`                   | 统一类型 + `MIN` 夹取                 | 高     |
| 低-13 | 低       | `dwm.c:3481`                                                           | `XKeycodeToKeysym` 已弃用且只看 level 0（dwm 其余路径用 XKB）                                                                                 | `XkbKeycodeToKeysym`                  | 高     |
| 低-14 | 低       | `statusbar.h:1` vs `scripts/set_vol.sh:3` vs `statusbar/packages/*.sh` | `tempfile` 路径三种拼法（硬编码绝对路径 / `$DWM/…` / `~/.config/dwm/…`），仓库内无 `DWM=` 定义                                                | 统一从环境变量派生                    | 高     |
| 低-15 | 低       | `statusbar/statusbar.c:545-560`                                        | `cron()` 每 100ms 循环，至少每秒 fork 2~5 个进程（`amixer`/`pactl`/`xsetroot`），资源开销偏高                                                 | 加大间隔或改用 ALSA/PipeWire 原生 API | 高     |

---

## 五、内存与 X11 资源泄漏专项汇总（优先级最高类）

| 资源类型                                                               | 位置                                                                                                                      | 是否配对                                                        | 触发频率                      | 严重度     |
|------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------|-------------------------------|------------|
| **X 窗口** `c->preview.win`                                            | 创建 3420-3421，无销毁                                                                                                    | 否                                                              | 每次预览 × 每客户端           | 高（高-7） |
| **X 窗口** `systray->win`（失败分支）                                  | 3096 创建，3112 只 `free(systray)`                                                                                        | 否                                                              | 托盘 selection 被占时每次重试 | 高（高-4） |
| **X 窗口** systray 图标（reparent 后）                                 | `clientmessage` 790 reparent                                                                                              | `cleanup()` 未销毁                                              | 退出时                        | 中（中-2） |
| **堆内存** `Monitor->pertag`                                           | 944 ↔ 753                                                                                                                 | 否                                                              | 每次 monitor 减少             | 中（中-1） |
| **堆内存** `scheme` 指针数组本体                                       | 2507 ↔ 733                                                                                                                | 否                                                              | 退出时                        | 中（中-2） |
| **XftColor**（`scheme` 元素）                                          | 2508-2510 ↔ 733（用 `free` 而非 `drw_clr_free`）                                                                          | 部分                                                            | 退出时                        | 中（中-2） |
| **Xlib 内存** `name.value`（`nitems==0`）                              | 1535 早返回                                                                                                               | 否                                                              | 每次空属性刷新                | 中（中-4） |
| **堆 Client** systray icons                                            | 766 ↔ 仅 `removesystrayicon`                                                                                              | 退出时未遍历                                                    | 退出时                        | 中（中-2） |
| **XImage** `c->preview.scaled_image`                                   | 3396 创建，3452 销毁                                                                                                      | 是（置 NULL 缺失）                                              | —                             | 低（低-5） |
| **XRender Picture / Pixmap**                                           | 3323-3339                                                                                                                 | 是                                                              | —                             | 无问题     |
| **GC**                                                                 | 3436/3439                                                                                                                 | 是                                                              | —                             | 无问题     |
| **Cursor**                                                             | 2502-2504 ↔ 730-731                                                                                                       | 是                                                              | —                             | 无问题     |
| **Font / FcPattern**                                                   | `xfont_create` 107-118                                                                                                    | `XftFontOpenPattern` 失败分支不 `FcPatternDestroy(fontpattern)` | 字体匹配失败时                | 低         |
| **XQueryProperty / QueryTree / ClassHint / WMHints / ModifierMapping** | 1483/1509/2295/446/2543/2975                                                                                              | 是                                                              | —                             | 无问题     |
| **fd / 子进程**                                                        | `spawn()` 2264-2275（子进程 `close(ConnectionNumber(dpy))` + `setsid`）、`sigchld()` 2587-2591（`waitpid(WNOHANG)` 循环） | 是                                                              | —                             | 无问题     |
| **指针 grab**                                                          | `movemouse` 1844/1847                                                                                                     | 否（`getrootptr` 失败路径）                                     | 罕见                          | 中（中-5） |

---

## 六、交叉验证与已排除的疑点（避免误导）

1. **“`max = sizeof(stext)` 是 8”（某 subagent 结论）→ 不成立**。`stext` 是文件作用域 `static char stext[1024]`（`dwm.c:385`），`sizeof == 1024`；ASan 实测报的是 `stext+1024` 越界读，不是早退逻辑。已按真实缺陷记为【中-9】。
2. **“`togglescratch()` 里 `selmon->sel->w` 可能为 NULL” → 不成立**。`sendmon(c, selmon)` → `show(c)`（写回 `NormalState`）→ `focus(c)`；`focus()` 因 `isglobal/isvisible/!HIDDEN` 成立会把 `selmon->sel` 置为 `c`。仅“用了 `selmon->sel` 而非 `c`”属健壮性/风格问题，已并入【中-11】备注。
3. **“`restorewin()` 移位会越界读 `hiddenWinStack[100]`” → 不成立**。`show()` 已把 `top` 减 1，`for (j = i; j < top + 1; ++j) stack[j] = stack[j + 1]` 最大访问 `stack[oldTop]`，仍在 `[0,99]` 内。真正的越界来自 `hide()` 的**入栈**（【高-2】）与 `show()` 把 `top` 减成负数后的入栈（【高-1】）。
4. **“`unmapnotify` / `destroynotify` 重复 `unmanage`” → 不成立**。`unmanage()` 先 `detach(c)`，之后 `wintoclient()` 返回 NULL；`forcekillclient` 后到达的 DestroyNotify 同样走 NULL 分支。
5. **“`cleanup()` 的 `Arg a = { .ui = ~0 }` 会误触发 `view()` 里的 `spawn`” → 不成立**。指定初始化会把 `.v` 零初始化。
6. **`drawbar` 的 `drw_map(..., m->ww - system_w, bh)` 下溢链路**（中-6）：需要托盘总宽超过屏幕宽才会成立，属条件较苛刻的真实缺陷，已并入中-6。

---

## 七、建议修复顺序

1. **先修“一行改动即可止血”的 5 项**：`arrangemon` 判空（严重-1）、`show/hide/unmanage` 的隐藏栈统一语义（严重-6 + 高-1 + 高-2）、`tempClients[100]` 边界（高-3）、`clickstatusbar` 的 `signal` 边界与初始化（严重-3/4）、`drawstatusbar` 的 `i < len` 边界（严重-2）。
2. **安全面**：状态文本相关的 `die()`（严重-5）、`system()` 去 shell 化（严重-4）、`drw_clr_create` 失败返回而非退出。
3. **资源面**：`preview.win` 销毁 + `preview.scaled_image` 置 NULL、`pertag`/`scheme` 释放补齐、`gettextprop` 泄漏。
4. **健壮性**：`updategeom` Xinerama 判空与 `nn==0` 退化、`systray` 判空、`scaledownimage`/`getwindowximage` 判空与除零、`updatesystrayicongeom` 夹取、`movemouse` 解 grab。
5. **逻辑一致性**：`pertag` 与 `tagset` 同步、`focuspreviewwin` 不强行 map、`toggleglobal` 补 `arrange`。
6. **辅助组件**：`statusbar.c` 的 `click()` 注入、`bat_icons` 钳位、`lock.sh` 顶层 `return`、`cpu.sh` 的 `kill` 逻辑。

**回归验证建议**：把 ASan 构建留作 CI 步骤

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build-asan
```

配合 Xvfb（`Xvfb :99 -screen 0 1280x800x24`）下的脚本化场景：退出 dwm、`xsetroot` 畸形状态文本、点击状态栏、隐藏→销毁→恢复、≥101 个窗口，即可覆盖本报告中的严重/高项。

---

## 八、结论

- **总体判断**：存在 6 项“严重”（其中 5 项已用 ASan/退出码实测复现）、7 项“高”、12 项“中”，核心集中在**自定义补丁引入的定长数组边界**（`tempClients[100]`、`hiddenWinStack[100]`、`signal[20]`、`text[100]`）、**状态文本被当作可信输入**（颜色 `die()`、`system()` 注入、解析越界）、**对象生命周期脱节**（隐藏栈/`unmanage`、`preview.win`/`pertag`/`scheme`）与**补丁间状态未同步**（`pertag`/`tagset`）。
- **确认无问题的部分**：`XQueryTree`/`XGetTextProperty`/`XGetWMProtocols`/`XGetWMHints`/`XGetClassHint`/`XGetModifierMapping` 的常规释放配对、`XRenderFreePicture`/`XFreePixmap`/`XCreateGC↔XFreeGC`、`orig_image` 的 `XDestroyImage`、`drw_text` 的 `XftDraw` 生命周期与 `buf[1024]` 写入、`spawn()` 的 fd 处理与 `sigchld()` 的 `waitpid(WNOHANG)` 回收、`statusbar.c` 的 `fopen/fclose`、`popen/pclose`、`snd_mixer_open/close` 配对。
