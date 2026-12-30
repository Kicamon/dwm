#!/bin/bash
DWM=${DWM:-${XDG_CONFIG_HOME:-$HOME/.config}/dwm}
case "$1" in
up) button=U ;;
down) button=D ;;
*) exit 2 ;;
esac
exec "$DWM/statusbar/packages/vol.sh" click "$button"
