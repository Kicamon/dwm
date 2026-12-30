#!/usr/bin/env bash
DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}

notify() {
	light_text=$("$DWM/scripts/backlight.sh" get) || return 1
	if (( light_text >= 95 )); then
		light_icon="󰃠"
	elif (( light_text >= 75 )); then
		light_icon="󰃝"
	elif (( light_text >= 50 )); then
		light_icon="󰃟"
	elif (( light_text >= 25 )); then
		light_icon="󰃞"
	else light_icon="󰃜"; fi
	notify-send -r 9527 -h "int:value:$light_text" -h string:hlcolor:#dddddd "$light_icon  Light"
}

case "$1:${2:-}" in
click:L|notify:) notify ;;
click:R) exec "$DWM/scripts/backlight.sh" toggle ;;
esac
