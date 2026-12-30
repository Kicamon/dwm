#!/usr/bin/env bash
set -eo pipefail
DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}

notify() {
	local mic_text
	mic_text=$(amixer get Capture)
	[[ $mic_text =~ ([0-9]+)% ]] || return 1
	notify-send -r 9527 -h "int:value:${BASH_REMATCH[1]}" -h string:hlcolor:#dddddd " Microphone"
}

case "$1:${2:-}" in
notify:) notify; exit ;;
click:L) amixer set Capture toggle; amixer set Capture 40% ;;
click:M) exec "$DWM/scripts/lock.sh" ;;
click:R) exec "$DWM/scripts/quicklinks.sh" ;;
click:U) amixer set Capture 5%+ ;;
click:D) amixer set Capture 5%- ;;
*) exit 0 ;;
esac
touch -- "$DWM/statusbar/temp"
if [[ $2 != L ]]; then notify; fi
