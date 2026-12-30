#!/usr/bin/env bash
# Exercise the command interfaces without touching the desktop, devices or firewall.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
statusbar=${1:-./build/dwm_statusbar}
[[ -x $statusbar ]] || { echo "Not executable: $statusbar" >&2; exit 1; }
work=$(mktemp -d "$PWD/.script-test.XXXXXXXX")
trap '/bin/rm -rf -- "$work"' EXIT
export HOME="$work/home" XDG_CONFIG_HOME="$work/config with spaces" LOG="$work/calls"
unset DWM DISPLAY
root=$XDG_CONFIG_HOME/dwm
mkdir -p "$HOME" "$work/bin" "$root/statusbar/packages"
cp DEF/packages/vol.sh "$root/statusbar/packages/"
for tool in bash awk mkdir touch; do ln -s "$(command -v "$tool")" "$work/bin/$tool"; done
printf '%s\n' '#!/bin/bash' 'printf "%s %s\n" "${0##*/}" "$*" >> "$LOG"' '
case "${0##*/}:$1" in
xrandr:--verbose) echo "Brightness: 0.956" ;;
xrandr:--listmonitors) printf "Monitors: 1\n 0: +DP-4 1280/1x800/1+0+0 DP-4\n" ;;
pactl:get-sink-mute) echo "Mute: no" ;;
pactl:get-sink-volume) echo "Volume: mono: 39322 / 60% / -13 dB" ;;
sudo:iptables) [[ $4 != -C ]] || exit "$RULE_RESULT" ;;
esac' > "$work/bin/stub"
chmod +x "$work/bin/stub"
for tool in xrandr pactl notify-send pkill st sudo i3lock; do ln -s stub "$work/bin/$tool"; done
# Never fall through to a real command if a stub is missing.
export PATH="$work/bin"

"$statusbar" vol U
[[ -e $root/statusbar/temp && $(<"$LOG") == *'set-sink-volume @DEFAULT_SINK@ +5%'* ]]
[[ $(<"$LOG") == *'int:value:60'* ]]
: > "$LOG"
for args in 'unknown L' 'vol XX'; do
	read -r name button <<< "$args"
	if "$statusbar" "$name" "$button"; then exit 1; else [[ $? == 2 ]]; fi
done
if scripts/lock.sh 2>"$work/lock.log"; then exit 1; fi
[[ ! -s $LOG && -d $HOME/.local/share/lock ]]
scripts/backlight.sh up
[[ $(<"$LOG") == *'--output DP-4 --brightness 1.00'* ]]
scripts/screen.sh same
[[ $(<"$LOG") == *'--same-as HDMI-0'* ]]
: > "$LOG"
scripts/statusutil.sh cpu
[[ $(<"$LOG") == pkill* && $(<"$LOG") != *$'\n'* ]]
: > "$LOG"
RULE_RESULT=0 scripts/net.sh
[[ $(<"$LOG") == *' -C OUTPUT '* && $(<"$LOG") != *' -A OUTPUT '* ]]
RULE_RESULT=1 scripts/net.sh
[[ $(<"$LOG") == *' -A OUTPUT '* ]]
echo 'PASS scripts'
