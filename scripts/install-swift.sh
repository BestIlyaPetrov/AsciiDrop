#!/bin/sh
set -eu
cd "$(dirname "$0")/.."

if ! xcrun --find swift >/dev/null 2>&1; then
    echo 'Install Apple Command Line Tools with xcode-select --install, then retry.' >&2
    exit 1
fi

sh swift-client/build.sh
app="$HOME/Applications/AsciiDrop.app"
mkdir -p "$HOME/Applications"
ditto swift-client/build/AsciiDrop.app "$app"
codesign --verify "$app"
printf 'Installed %s\n' "$app"
