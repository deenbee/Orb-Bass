#!/bin/sh
# Runs the plugin's make with MSYS2's tools from any shell (Git Bash included):
#   sh build.sh            plugin.dll
#   sh build.sh install    the .vcvplugin into Rack's user plugin folder
#   sh build.sh clean
# MSYS2's runtime does not pass TMP/TEMP on, and without them g++ tries to write its
# temporary files into C:\WINDOWS and fails ("Error 3", or silently); LOCALAPPDATA is set for
# the same reason (plugin.mk's install folder).
set -e
cd "$(dirname "$0")"
MSYS=${MSYS_ROOT:-/c/msys64}
PATH="$MSYS/mingw64/bin:$MSYS/usr/bin:$PATH"
export PATH
win_tmp=$(cygpath -w "${TMP:-$HOME/AppData/Local/Temp}" 2>/dev/null || echo "C:\\Windows\\Temp")
exec "$MSYS/usr/bin/env" TMP="$win_tmp" TEMP="$win_tmp" \
    RACK_USER_DIR="$(cygpath -u "${LOCALAPPDATA:-$HOME/AppData/Local}")/Rack2" \
    make -j8 "$@"
