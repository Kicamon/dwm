#!/bin/bash

default_screen="DP-4"
output_screen="HDMI-0"

auto() {
	have_output=$(xrandr | grep ${output_screen} | awk -F ' ' '{print $2}')
	if [[ $have_output == 'connected' ]]; then
		xrandr --output ${default_screen} --off --output ${output_screen} --auto
	fi
}

case "$1" in
same) xrandr --output "$default_screen" --auto --same-as "$output_screen" --output "$output_screen" --auto ;;
up) xrandr --output ${default_screen} --primary --auto --rotate right --above ${output_screen} ;;
left) xrandr --output ${default_screen} --auto --rotate right --left-of ${output_screen} ;;
*) auto ;;
esac
