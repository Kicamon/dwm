# dwm
基于 [yaocccc/dwm](https://github.com/yaocccc/dwm) 的 dwm 配置。

```bash
cmake -S . -B build && cmake --build build
bash DEF/setup.sh
```

构建优先使用本地 `statusbar/statusbar.h`，缺失时直接使用 `DEF/statusbar.h`。
`DEF/setup.sh` 为缺失的配置头和点击脚本创建相对链接，并在缺失时复制 `scripts/autostart.sh`，不会执行自启或覆盖本地文件。要单独定制某个链接，请先换成普通文件。旧版已有的本地脚本不会自动更新，请对照 `DEF/packages/` 合并或移走旧文件后重新运行 setup。

将编译出的 `dwm_statusbar` 加入 PATH。dwm、状态栏及脚本优先使用环境变量 `DWM`，否则使用 `${XDG_CONFIG_HOME:-$HOME/.config}/dwm`。若仓库不在默认目录，请在启动前 `export DWM="配置仓库绝对路径"`。输出音量使用 `pactl` 的默认 sink（含 PipeWire-Pulse），麦克风使用 ALSA Capture。

`Super+Tab` 只预览当前显示器、当前视图中未隐藏的窗口。用 Tab / Shift+Tab 选择，回车或左键确认，Esc 取消。预览时窗口增删会自动关闭预览。

## 回归测试

使用仓库默认按键配置，需要 Python 3、C 编译器、Xvfb 和 X11/XTest 开发库。每个窗口用例启动独立的虚拟显示并替换自启、状态点击脚本。脚本测试用桩代替音量、显示、锁屏和网络命令。

```bash
python3 tests/regression.py ./build/dwm
bash tests/scripts.sh ./build/dwm_statusbar
```

若要检查内存和未定义行为，配置独立构建目录，再将上述测试路径中的 `build` 换成 `build-check`：

```bash
cmake -S . -B build-check -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build-check
```
