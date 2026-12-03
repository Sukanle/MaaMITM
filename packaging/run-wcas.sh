#!/bin/sh
# Launch WCAS runtime from the packaged directory.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

export WCAS_TEST_BINARY="$HERE/bin/wcasrun"
if [ -f "$HERE/share/wcas-launch-helper.exe" ]; then
    export WCAS_LAUNCH_HELPER="$HERE/share/wcas-launch-helper.exe"
fi

cd "$HERE"
exec "$HERE/scripts/wcas/wcasrun.sh" "$@"
