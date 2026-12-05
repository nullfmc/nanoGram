#!/bin/sh
# Adds nanoGram to the application menu (no root needed).
# Run it again after moving the folder; run with --remove to undo.
set -e
dir=$(cd "$(dirname "$0")" && pwd)
data=${XDG_DATA_HOME:-$HOME/.local/share}
desktop="$data/applications/nanogram.desktop"
icon="$data/icons/hicolor/256x256/apps/nanogram.png"

if [ "$1" = "--remove" ]; then
	rm -f "$desktop" "$icon" "$data"/icons/hicolor/256x256/apps/nanogram-*.png
	echo "nanoGram removed from the menu. Your data stays in $dir/nanoGramData"
	exit 0
fi

mkdir -p "$data/applications" "$data/icons/hicolor/256x256/apps"
cp "$dir/nanogram.png" "$icon"
cat > "$desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=nanoGram
Comment=Unofficial Telegram client
Icon=nanogram
Exec="$dir/nanoGram" -- %u
TryExec=$dir/nanoGram
Categories=Network;InstantMessaging;Chat;
MimeType=x-scheme-handler/tg;
StartupWMClass=nanogram
SingleMainWindow=true
Terminal=false
DESKTOP
command -v update-desktop-database >/dev/null && update-desktop-database "$data/applications" || true
echo "nanoGram added to the menu."
