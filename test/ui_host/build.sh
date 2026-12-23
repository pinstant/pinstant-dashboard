#!/bin/bash
# build.sh - host (WSL x86-64, glibc) build of the dashboard UI preview:
# src/ui (UI_STUB_DATA mock shell) + pgl front-end + pgl soft rasteriser.
#   bash test/ui_host/build.sh && /tmp/uih/ui_host /tmp/uih/out
# (copy the tree to a local disk first if the share is slow)
set -e
cd "$(dirname "$0")"
R=../..
SDK=${PINSTANT_SDK:-../../../sdk}
O=${OUT:-/tmp/uih}; mkdir -p "$O/obj" "$O/out"; rm -f "$O/ui_host"
CC=${CC:-cc}
LIBS=-lm
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) LIBS="" ;; esac
CF="-O2 -g -Wall -Wno-unused-function -D_USE_MATH_DEFINES -D_CRT_SECURE_NO_WARNINGS -I$R/test/support/pgl -I$R/test/support/pgl/include -I$SDK/include -DUI_STUB_DATA=1 -DUGFX_STATS=1 -DUI_BG_PATH=\"$(cd $R/src/ui && (pwd -W 2>/dev/null || pwd))/bg-night-city.jpg\""
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) CF="$CF -Dstrcasecmp=_stricmp -Dstrncasecmp=_strnicmp" ;; esac
# system icons: the design system's flat masters, when the tree has them
[ -d $R/design/pinstant-ds/system-icons ] && CF="$CF -DUI_MOCK_ICON_DIR=\"$(cd $R/design/pinstant-ds/system-icons && pwd)\""
OBJS=""
if [ "${MINIMAL_DASH:-0}" = 1 ]; then
  CF="$CF -DTEST_MINIMAL_DASH=1 -I$R/src/ui"
  "$CC" $CF -c "$R/minimal/main.c" -o "$O/obj/minimal.o"
  OBJS="$O/obj/minimal.o"
fi
for f in $R/test/support/pgl/pgl.c $R/test/support/pgl/pgl_fx.c $R/test/support/pgl/pgl_soft.c $R/test/support/pgl/pgl_host_stubs.c $R/src/ui/ui.c $R/src/ui/ui_gfx.c $R/src/ui/ui_logos.c $R/src/ui/ui_qr.c $R/src/ui/pin_hints.c $R/src/ui/ui_mock_shell.c $R/src/ui/ui_bg_builtin.c ui_host.c; do
  o=$O/obj/$(basename $f .c).o; "$CC" $CF -c $f -o $o; OBJS="$OBJS $o"; done
o=$O/obj/ui_atlas.o
[ $o -nt $R/src/ui/ui_atlas.c ] || "$CC" -O1 -c $R/src/ui/ui_atlas.c -o $o
"$CC" $OBJS $o -o $O/ui_host $LIBS
echo "built $O/ui_host"
