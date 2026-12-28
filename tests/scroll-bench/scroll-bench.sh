#!/bin/sh
# SPDX-FileCopyrightText: 2026 The Atoll authors
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Measures how smoothly the history scrolls, with 500 invented calls and contacts.
#
#   scroll-bench.sh [PROGRAM [ARGUMENTS...]]     default: gnome-calls
#
# Run it in the session of the phone, with the screen on. The app opens, scrolls
# by itself and closes again. It is stopped after 55 s (SCROLL_BENCH_SECONDS),
# and what was measured until then is printed. An app with a list of its own, as
# the Priel demo, needs neither:
#
#   SCROLL_BENCH_NO_SEED=1 scroll-bench.sh priel-demo --app contacts
#
# The probe beside this script is loaded into the app as it is installed:
#
#   gcc -O2 -shared -fPIC -Wl,-z,lazy $(pkg-config --cflags gtk4) scroll-probe.c \
#     -o scroll-probe-$(uname -m).so -ldl -lm
#
# It has a D-Bus, an address book, a history and settings of its own in a
# throw-away folder that is deleted at the end. The calls and contacts of the
# person are neither read nor changed, and only numbers are printed.
#
# It cannot call or ring, and does not touch the Calls that runs already:
#  - Calls loads no module for a modem or for VoIP (autoload-plugins is empty),
#  - the address of the system bus leads nowhere, so there is no ModemManager,
#  - the session bus is a new one, so it is not the Calls of the session, and it
#    can start nothing but the address book: no feedbackd that rings or vibrates,
#  - the runtime folder is a new one, so there is no sound server,
#  - the probe looks at all of that before the app starts, and stops if anything
#    is missing. It also refuses every connection but the ones to the screen and
#    to this bus.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
probe=${SCROLL_PROBE_LIB:-$here/scroll-probe-$(uname -m).so}
[ -r "$probe" ] || { echo "Missing: $probe" >&2; exit 1; }
[ $# -gt 0 ] || set -- gnome-calls
command -v "$1" > /dev/null || { echo "Not found: $1" >&2; exit 1; }
command -v dbus-run-session > /dev/null || { echo "Needs dbus-run-session (dbus-daemon)" >&2; exit 1; }

# The socket of the compositor, before the runtime folder changes
if [ -n "${WAYLAND_DISPLAY:-}" ]; then
  case $WAYLAND_DISPLAY in
    /*) ;;
    *) WAYLAND_DISPLAY=$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY; export WAYLAND_DISPLAY ;;
  esac
fi

dir=$(mktemp -d "${TMPDIR:-/tmp}/scroll-bench.XXXXXX")
# The app and what the bus has started. Only processes with this folder in their environment
stop_all () {
  for p in /proc/[0-9]*; do
    [ "$p" != "/proc/$$" ] && [ -O "$p/environ" ] &&
      { tr '\0' '\n' < "$p/environ"; } 2> /dev/null | grep -qxF "SCROLL_PROBE_DIR=$dir" && kill "$1" "${p#/proc/}" 2> /dev/null
  done
  return 0
}
clean_up () {
  stop_all -TERM
  sleep 0.5
  stop_all -KILL
  rm -rf "$dir"
}
trap clean_up EXIT
trap 'exit 1' INT TERM HUP
mkdir -p "$dir/data" "$dir/config/glib-2.0/settings" "$dir/cache" "$dir/state" "$dir/home"
mkdir -m 700 "$dir/run"
cat > "$dir/config/glib-2.0/settings/keyfile" <<'K'
[org/gnome/Calls]
autoload-plugins=@as []
K
mkdir "$dir/services"
for f in /usr/share/dbus-1/services/org.gnome.evolution.dataserver.Sources*.service \
         /usr/share/dbus-1/services/org.gnome.evolution.dataserver.AddressBook*.service; do
  [ -r "$f" ] && cp "$f" "$dir/services/"
done
cat > "$dir/bus.conf" <<K
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:path=$dir/run/bus</listen>
  <auth>EXTERNAL</auth>
  <servicedir>$dir/services</servicedir>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
K

export SCROLL_PROBE_DIR="$dir" HOME="$dir/home" XDG_DATA_HOME="$dir/data" XDG_CONFIG_HOME="$dir/config" \
  XDG_CACHE_HOME="$dir/cache" XDG_STATE_HOME="$dir/state" XDG_RUNTIME_DIR="$dir/run" \
  GSETTINGS_BACKEND=keyfile GDK_DEBUG=no-portals GTK_USE_PORTAL=0 PROBE="$probe"
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$dir/none"
unset CALLS_RECORD_DIR CALLS_PLUGIN_DIR CALLS_SIP_ACCOUNT_FILE PULSE_SERVER PIPEWIRE_REMOTE PIPEWIRE_RUNTIME_DIR \
  DISPLAY DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE

status=0
timeout -k 3 "${SCROLL_BENCH_SECONDS:-55}" dbus-run-session --config-file="$dir/bus.conf" -- sh -c '
  if [ -z "${SCROLL_BENCH_NO_SEED:-}" ]; then
    SCROLL_PROBE=seed LD_PRELOAD=$PROBE "$1" 2> "$SCROLL_PROBE_DIR/log" || { cat "$SCROLL_PROBE_DIR/log" >&2; exit 1; }
  fi
  SCROLL_PROBE=scroll LD_PRELOAD=$PROBE "$@" 2> "$SCROLL_PROBE_DIR/log" || { tail -5 "$SCROLL_PROBE_DIR/log" >&2; exit 1; }
' sh "$@" || status=$?
[ $status = 0 ] || echo "FAILED ($status)" >&2
exit $status
