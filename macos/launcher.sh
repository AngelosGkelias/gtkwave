#!/bin/sh

# GTKWave launcher script.
#
# The GUI binary lives in Contents/Resources/bin and its libraries live in
# Contents/Resources/lib.  Runtime data (GLib schemas, Adwaita icons and the
# gdk-pixbuf loader cache) is kept inside the bundle so the application does
# not depend on Homebrew being installed on the user's Mac.

DIR=$(cd "$(dirname "$0")" && pwd)
CONTENTS=$(dirname "$DIR")
RESOURCES="$CONTENTS/Resources"

if [ ! -x "$RESOURCES/bin/gtkwave" ]; then
    echo "error: GTKWave.app is incomplete: $RESOURCES/bin/gtkwave is missing" >&2
    exit 1
fi

# Bundled libraries are referenced through bundle-relative install names; the
# search path is a fallback for loaders and for older bundles.
DYLD_LIBRARY_PATH="$RESOURCES/lib${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}"
export DYLD_LIBRARY_PATH

# Give GTK/GLib the icon themes, MIME data and schemas shipped in the app.
XDG_DATA_DIRS="$RESOURCES/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
export XDG_DATA_DIRS

GSETTINGS_SCHEMA_DIR="$RESOURCES/share/glib-2.0/schemas${GSETTINGS_SCHEMA_DIR:+:$GSETTINGS_SCHEMA_DIR}"
export GSETTINGS_SCHEMA_DIR

# gdk-pixbuf finds image loaders through a cache whose entries are absolute
# paths.  Generate it for the current location of the app (the bundle can be
# moved after installation) and cache it per bundle path.
LOADERS=""
for candidate in "$RESOURCES"/lib/gdk-pixbuf-2.0/*/loaders; do
    if [ -d "$candidate" ]; then
        LOADERS=$candidate
        break
    fi
done

if [ -n "$LOADERS" ] && [ -x "$RESOURCES/bin/gdk-pixbuf-query-loaders" ]; then
    CACHE_DIR="${HOME:-/tmp}/Library/Caches/io.github.gtkwave.GTKWave"
    CACHE_KEY=$(printf '%s' "$RESOURCES" | cksum | awk '{print $1}')
    PIXBUF_CACHE="$CACHE_DIR/gdk-pixbuf-loaders-$CACHE_KEY.cache"

    if [ ! -s "$PIXBUF_CACHE" ]; then
        if mkdir -p "$CACHE_DIR" 2>/dev/null &&
            GDK_PIXBUF_MODULEDIR="$LOADERS" \
                "$RESOURCES/bin/gdk-pixbuf-query-loaders" \
                > "$PIXBUF_CACHE.tmp.$$" 2>/dev/null; then
            mv "$PIXBUF_CACHE.tmp.$$" "$PIXBUF_CACHE"
        else
            rm -f "$PIXBUF_CACHE.tmp.$$"
            echo "warning: could not prepare the gdk-pixbuf loader cache" >&2
        fi
    fi

    if [ -s "$PIXBUF_CACHE" ]; then
        GDK_PIXBUF_MODULE_FILE="$PIXBUF_CACHE"
        GDK_PIXBUF_MODULEDIR="$LOADERS"
        export GDK_PIXBUF_MODULE_FILE GDK_PIXBUF_MODULEDIR
    fi
fi

exec "$RESOURCES/bin/gtkwave" "$@"
