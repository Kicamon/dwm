#!/usr/bin/env bash

notify() {
	local wifi_text
	wifi_text=$(LC_ALL=C nmcli -t -e no -f STATE,CONNECTION device status | sed -n 's/^connected://p')
	if [[ -z $wifi_text ]]; then
		if [[ $LANG == zh_CN* ]]; then wifi_text="未连接"; else wifi_text="disconnected"; fi
	fi
	notify-send -r 9527 "󰕡 Wifi" "\n$wifi_text"
}

DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}
case "$1:${2:-}" in
click:L|notify:) notify ;;
click:R) exec "$DWM/scripts/statusutil.sh" nm ;;
esac
