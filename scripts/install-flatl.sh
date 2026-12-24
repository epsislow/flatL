#!/data/data/com.termux/files/usr/bin/bash

set -e

DOWNLOADS="$HOME/storage/downloads"
DEST="$HOME/flatL"
TEMP="$HOME/.flatl-install-tmp"

if [ -z "$1" ]; then
    echo "Utilizare: install-flatl.sh <versiune>"
    echo "Exemplu: install-flatl.sh v1.11"
    exit 1
fi

if [ ! -d "$DOWNLOADS" ]; then
    echo "Nu gasesc Downloads: $DOWNLOADS"
    exit 1
fi

# Cautare case-insensitive direct prin wildcard.
shopt -s nullglob nocaseglob
MATCHES=( "$DOWNLOADS"/*"$1"*.zip )

if [ ${#MATCHES[@]} -eq 0 ]; then
    echo "Nu am gasit arhiva pentru: $1"
    echo "Arhive disponibile:"
    ls -1 "$DOWNLOADS"/*.zip 2>/dev/null || true
    exit 1
fi

if [ ${#MATCHES[@]} -gt 1 ]; then
    echo "Am gasit mai multe arhive:"
    printf ' - %s\n' "${MATCHES[@]}"
    echo "Foloseste un parametru mai precis."
    exit 1
fi

ZIP="${MATCHES[0]}"

echo "Arhiva gasita: $(basename "$ZIP")"

command -v unzip >/dev/null || {
    echo "Instaleaza unzip: pkg install unzip"
    exit 1
}

rm -rf "$TEMP"
mkdir -p "$TEMP"

echo "Dezarhivez..."
unzip -q "$ZIP" -d "$TEMP"

SOURCE="$TEMP/flatL-main"

#if [ ! -d "$SOURCE" ]; then
#    SOURCE=$(find "$TEMP" -mindepth 1 -maxdepth 3 \
#        -type f -name Makefile -print -quit | xargs -r dirname)
#fi



MAKEFILE_PATH=$(find "$TEMP" -mindepth 1 -maxdepth 4 -type f -name "Makefile" -print -quit)

if [ -n "$MAKEFILE_PATH" ]; then
    SOURCE=$(dirname "$MAKEFILE_PATH")
else
    SOURCE=""
fi


if [ -z "$SOURCE" ] || [ ! -d "$SOURCE" ]; then
    echo "Nu am identificat proiectul."
    echo "Arhiva extrasa ramane in $TEMP"
    exit 1
fi

mkdir -p "$DEST"

echo "Copiez proiectul in $DEST ..."
#cp -a "$SOURCE"/. "$DEST"/
rsync -av --exclude='.git' "$SOURCE"/. "$DEST"/

rm -rf "$TEMP"

echo
echo "Actualizare terminata!"
cd "$DEST"

find "$DEST/scripts" "$DEST/test" -type f -name '*.sh' -exec chmod +x {} + 2>/dev/null

find "$DEST/examples/remote_tunnel" "$DEST/test/fleditor/remote_tunnel" \
	    -type f \( -name '*.conf' -o -name '*.conf.example' \) \
	        -exec chmod 600 {} + 2>/dev/null
find "$DEST/test/fleditor" "$DEST/test" -type f -name '*.mjs' -exec chmod +x {} + 2>/dev/null

if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    git status
else
    echo "Atentie: nu este repository Git."
fi
