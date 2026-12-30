#!/usr/bin/env bash
# Toggle the requested st popup; switching tools replaces the previous one.
set -eu
case ${1:-} in
cpu)  geometry=82x25; offset=0;   cmd=(btop) ;;
mem)  geometry=82x25; offset=328; cmd=(btop) ;;
todo) geometry=50x15; offset=200; cmd=(nvim "$HOME/.todo.md") ;;
nm)   geometry=60x25; offset=240; cmd=(nmtui-connect) ;;
*) exit 2 ;;
esac

prefix='^([^[:space:]]*/)?st -t statusutil_'
if pkill -u "$UID" -f "${prefix}$1( |$)"; then
	exit 0
else
	[[ $? == 1 ]] || exit 1
fi
pkill -u "$UID" -f "${prefix}(cpu|mem|todo|nm)( |$)" || [[ $? == 1 ]]

location=$(xdotool getmouselocation --shell)
while IFS='=' read -r key value; do
	case $key in
	X) mx=$value ;;
	Y) my=$value ;;
	esac
done <<< "$location"
[[ ${mx:-} =~ ^-?[0-9]+$ && ${my:-} =~ ^-?[0-9]+$ ]] || exit 1
exec st -t "statusutil_$1" -g "$geometry+$((mx - offset))+$((my + 20))" -c FGN -e "${cmd[@]}"
