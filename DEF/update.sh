#!/usr/bin/env bash
# Explicitly publish local overrides; setup.sh links already point to the defaults.
set -eu
cd -- "$(dirname -- "$0")/.."
for src in scripts/autostart.sh statusbar/statusbar.h statusbar/packages/*.sh; do
	dst=DEF/${src#*/}
	[[ -f $src && ! $src -ef $dst ]] || continue
	cp -L -- "$src" "$dst"
done
