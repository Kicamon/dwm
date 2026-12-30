#!/bin/bash

export DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}
xset -b

# $DWM/scripts/lock.sh &
"$DWM/scripts/screen.sh"
dwm_statusbar cron &
hsetroot -solid '#282828'

sleep 2
xfce4-power-manager &
dunst &
fcitx5 &
Snipaste &
otd-daemon &
mihomo-party &
picom --experimental-backends
