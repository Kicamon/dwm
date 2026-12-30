#!/usr/bin/env bash
# CPU 获取CPU使用率和温度的脚本

notify() {
	notify-send " CPU tops" "\n$(ps axch -o cmd:15,%cpu --sort=-%cpu | head)\\n\\n(100% per core)" -r 9527
}

DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}
case "$1:${2:-}" in
click:L|notify:) notify ;;
click:R) exec "$DWM/scripts/statusutil.sh" cpu ;;
esac
