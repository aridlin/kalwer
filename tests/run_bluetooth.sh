#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
g++ -std=c++20 -Wall -Wextra -Wpedantic tests/bluetooth_gtk_test.cpp $(pkg-config --cflags --libs gtk+-3.0) -o "$root/test"
GIO_USE_VFS=local GTK_USE_PORTAL=0 GSETTINGS_BACKEND=memory G_DEBUG=fatal-criticals GDK_BACKEND=x11 NO_AT_BRIDGE=1 xvfb-run -a dbus-run-session -- "$root/test"
