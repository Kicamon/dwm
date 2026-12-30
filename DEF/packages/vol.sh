#!/usr/bin/env bash
set -eo pipefail
DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}

notify() {
	local mute volume icon
	mute=$(LC_ALL=C pactl get-sink-mute @DEFAULT_SINK@)
	if [[ $mute == 'Mute: yes' ]]; then
		volume=0
		icon=""
	else
		volume=$(LC_ALL=C pactl get-sink-volume @DEFAULT_SINK@ | awk '
			!found && match($0, /[0-9]+%/) { print substr($0, RSTART, RLENGTH - 1); found = 1 }
			END { if (!found) exit 1 }')
		if (( volume == 0 )); then icon=""
		elif (( volume <= 50 )); then icon=""
		else icon=""; fi
	fi
	notify-send -r 9527 -h "int:value:$volume" -h string:hlcolor:#dddddd "$icon  Volume"
}

case "$1:${2:-}" in
notify:|click:L) notify; exit ;;
click:R) pactl set-sink-mute @DEFAULT_SINK@ toggle ;;
click:U) pactl set-sink-volume @DEFAULT_SINK@ +5% ;;
click:D) pactl set-sink-volume @DEFAULT_SINK@ -5% ;;
*) exit 0 ;;
esac
touch -- "$DWM/statusbar/temp"
if [[ $2 != R ]]; then notify; fi
