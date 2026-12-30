#!/usr/bin/env bash
# Link missing defaults only. A local file (including an existing link) is an override.
set -eu
cd -- "$(dirname -- "$0")/.."
mkdir -p statusbar/packages
link_default() {
	if [[ ! -e $2 && ! -L $2 ]]; then
		ln -s -- "$1" "$2"
	fi
}
link_default ../DEF/statusbar.h statusbar/statusbar.h
for script in DEF/packages/*.sh; do
	link_default "../../$script" "statusbar/packages/${script##*/}"
done
if [[ ! -e scripts/autostart.sh && ! -L scripts/autostart.sh ]]; then
	cp DEF/autostart.sh scripts/autostart.sh
fi
