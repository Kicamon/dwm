#!/usr/bin/env bash

notify() {
	read -r bat_text < /sys/class/power_supply/BAT0/capacity || return 1
	notify-send "󰁹 Battery" "\n剩余: $bat_text%" -r 9527
}

click() {
	case "$1" in
	L) notify ;;
	R) killall xfce4-power-manager-settings || setsid xfce4-power-manager-settings ;;
	esac
}

case "$1" in
click) click "$2" ;;
notify) notify ;;
esac
