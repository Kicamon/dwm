#!/usr/bin/env bash
# DATE 获取日期和时间的脚本

notify() {
	_cal=$(cal --color=always | sed 1,2d | sed 's/..7m/<b><span color="#ff79c6">/;s/..0m/<\/span><\/b>/')
	_todo=$(cat ~/.todo.md | sed 's/\(- \[x\] \)\(.*\)/<span color="#ff79c6">\1<s>\2<\/s><\/span>/' | sed 's/- \[[ |x]\] //')
	notify-send "󰃵 Calendar" "\n$_cal\n————————————————————\n$_todo" -r 9527
}

DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}
case "$1:${2:-}" in
click:L|notify:) notify ;;
click:R) exec "$DWM/scripts/statusutil.sh" todo ;;
esac
