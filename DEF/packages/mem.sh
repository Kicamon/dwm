#!/usr/bin/env bash
# MEM

notify() {
	free_result=$(free -h)
	text="
	可用:\t $(echo "$free_result" | sed -n 2p | awk '{print $7}')
	用量:\t $(echo "$free_result" | sed -n 2p | awk '{print $3}')/$(echo "$free_result" | sed -n 2p | awk '{print $2}')
	swap:\t $(echo "$free_result" | sed -n 3p | awk '{print $3}')/$(echo "$free_result" | sed -n 3p | awk '{print $2}')
	"
	notify-send "󰟖 Memory" "$text" -r 9527
}

DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}
case "$1:${2:-}" in
click:L|notify:) notify ;;
click:R) exec "$DWM/scripts/statusutil.sh" mem ;;
esac
