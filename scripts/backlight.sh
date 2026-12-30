#!/bin/bash
set -euo pipefail
export LC_ALL=C
DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}

backlight=$(xrandr --verbose | awk '$1 == "Brightness:" && !found {
	if ($2 !~ /^[0-9]+([.][0-9]+)?$/) exit 1
	printf "%.0f", $2 * 100; found = 1
} END { if (!found) exit 1 }')
case ${1:-} in
up) backlight=$((backlight + 10)) ;;
down) backlight=$((backlight - 10)) ;;
toggle) backlight=$((130 - backlight)) ;;
get) printf '%s\n' "$backlight"; exit 0 ;;
*) exit 2 ;;
esac

if (( backlight > 100 )); then
	backlight=100
elif (( backlight < 10 )); then
	backlight=10
fi
printf -v value '%d.%02d' "$((backlight / 100))" "$((backlight % 100))"
outputs=$(xrandr --listmonitors | awk 'NR > 1 && NF {print $NF}')
[[ -n $outputs ]] || exit 1
args=()
while IFS= read -r output; do
	args+=(--output "$output" --brightness "$value")
done <<< "$outputs"
xrandr "${args[@]}"
touch -- "$DWM/statusbar/temp"
