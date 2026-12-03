#!/bin/sh

# Bundle the runtime dependencies of GTKWave.app.
#
# This script runs as a Meson install script.  It copies every non-system
# library that the installed executables need into Contents/Resources/lib,
# rewrites all Mach-O install names to bundle-relative paths, bundles the
# GLib schemas, Adwaita icons and gdk-pixbuf loaders, and finally validates
# that no reference to the build machine (Homebrew or the build prefix)
# survives in the application bundle.
#
# Homebrew is only used as the source of the files here.  The finished
# application must be relocatable and must not consult the runner's Homebrew
# installation at runtime.

set -eu

fail() {
    echo "error: $*" >&2
    exit 1
}

CONTENTS="${MESON_INSTALL_DESTDIR_PREFIX:-$MESON_INSTALL_PREFIX}/Contents"
RESOURCES="$CONTENTS/Resources"
LIBS="$RESOURCES/lib"
BIN="$RESOURCES/bin"

[ -d "$BIN" ] || fail "missing installed binary directory: $BIN"
[ -d "$LIBS" ] || fail "missing installed library directory: $LIBS"

BREW="${HOMEBREW_PREFIX:-}"
if [ -z "$BREW" ]; then
    command -v brew >/dev/null 2>&1 ||
        fail "Homebrew not found; set HOMEBREW_PREFIX"
    BREW=$(brew --prefix)
fi
[ -d "$BREW" ] || fail "invalid Homebrew prefix: $BREW"

WORK=$(mktemp -d "${TMPDIR:-/tmp}/gtkwave-bundle.XXXXXX")
trap 'rm -rf "$WORK"' EXIT HUP INT TERM

is_macho() {
    file -b "$1" 2>/dev/null | grep -q 'Mach-O'
}

is_system_path() {
    case "$1" in
        /usr/lib/* | /System/* | /Library/Apple/* | /usr/libexec/*)
            return 0
            ;;
    esac
    return 1
}

rpaths_of() {
    otool -l "$1" 2>/dev/null | awk '
        /cmd LC_RPATH/ { pending = 1; next }
        pending && /path / { print $2; pending = 0 }
    '
}

# Print the on-disk file a Mach-O dependency refers to.  Absolute paths are
# returned even when they live in the dyld shared cache (they are filtered out
# as system dependencies by the caller).
resolve_dep() {
    _file=$1
    _dep=$2
    _dir=$(dirname "$_file")

    case "$_dep" in
        @rpath/*)
            _rest=${_dep#@rpath/}
            if [ -e "$LIBS/${_rest##*/}" ]; then
                printf '%s\n' "$LIBS/${_rest##*/}"
                return 0
            fi
            for _rp in $(rpaths_of "$_file") "$_dir" "$BIN" "$LIBS" "$BREW/lib"; do
                case "$_rp" in
                    @loader_path) _rp="$_dir" ;;
                    @loader_path/*) _rp="$_dir/${_rp#@loader_path/}" ;;
                    @executable_path) _rp="$BIN" ;;
                    @executable_path/*) _rp="$BIN/${_rp#@executable_path/}" ;;
                esac
                if [ -e "$_rp/$_rest" ]; then
                    printf '%s\n' "$_rp/$_rest"
                    return 0
                fi
            done
            return 1
            ;;
        @loader_path/*)
            _path="$_dir/${_dep#@loader_path/}"
            [ -e "$_path" ] || return 1
            printf '%s\n' "$_path"
            return 0
            ;;
        @executable_path/*)
            _path="$BIN/${_dep#@executable_path/}"
            [ -e "$_path" ] || return 1
            printf '%s\n' "$_path"
            return 0
            ;;
        /*)
            printf '%s\n' "$_dep"
            return 0
            ;;
    esac

    return 1
}

# Mach-O install name for a bundled library, relative to the referring file.
bundle_ref() {
    _file=$1
    _base=$2

    case "$_file" in
        "$BIN"/*)
            printf '@executable_path/../lib/%s\n' "$_base"
            return 0
            ;;
        "$LIBS"/*)
            _dir=$(dirname "$_file")
            _rel=""
            while [ "$_dir" != "$LIBS" ]; do
                _dir=$(dirname "$_dir")
                _rel="$_rel/.."
            done
            printf '@loader_path%s/%s\n' "$_rel" "$_base"
            return 0
            ;;
    esac

    fail "cannot compute a bundle reference from $_file"
}

copy_schemas() {
    _dest="$RESOURCES/share/glib-2.0/schemas"
    rm -rf "$_dest"
    mkdir -p "$_dest"

    _found=0
    for _formula in glib gtk4 libadwaita gtk+3 gsettings-desktop-schemas; do
        _src="$BREW/opt/$_formula/share/glib-2.0/schemas"
        [ -d "$_src" ] || continue
        for _schema in "$_src"/*.gschema.xml; do
            [ -e "$_schema" ] || continue
            cp -f "$_schema" "$_dest/"
            _found=1
        done
    done

    # The linked Homebrew schema directory is the merged set compiled by brew.
    # Include it as well so schemas from transitive GUI dependencies are not
    # missed when a formula keeps its schemas in a versioned keg.
    _src="$BREW/share/glib-2.0/schemas"
    if [ -d "$_src" ]; then
        for _schema in "$_src"/*.gschema.xml; do
            [ -e "$_schema" ] || continue
            cp -f "$_schema" "$_dest/"
            _found=1
        done
    fi
    [ "$_found" -eq 1 ] || fail "no GLib schemas found under $BREW"

    _compiler="$BREW/bin/glib-compile-schemas"
    if [ ! -x "$_compiler" ]; then
        _compiler=$(command -v glib-compile-schemas || true)
    fi
    [ -n "$_compiler" ] || fail "glib-compile-schemas not found"
    "$_compiler" "$_dest"
}

copy_icons() {
    _icon_root="$BREW/opt/adwaita-icon-theme/share/icons"
    if [ ! -d "$_icon_root/Adwaita" ]; then
        _icon_root="$BREW/share/icons"
    fi
    [ -d "$_icon_root/Adwaita" ] || fail "Adwaita icon theme not found"

    mkdir -p "$RESOURCES/share/icons"
    rm -rf "$RESOURCES/share/icons/Adwaita"
    cp -RL "$_icon_root/Adwaita" "$RESOURCES/share/icons/Adwaita"

    # The application's own hicolor icons are installed by Meson; merge the
    # theme's hicolor files instead of replacing that directory.
    if [ -d "$_icon_root/hicolor" ]; then
        mkdir -p "$RESOURCES/share/icons/hicolor"
        cp -RL "$_icon_root/hicolor/." "$RESOURCES/share/icons/hicolor/"
    fi
}

copy_pixbuf_loaders() {
    _loaders=""
    for _dir in \
        "$BREW"/lib/gdk-pixbuf-2.0/*/loaders \
        "$BREW"/opt/gdk-pixbuf/lib/gdk-pixbuf-2.0/*/loaders \
        "$BREW"/opt/librsvg/lib/gdk-pixbuf-2.0/*/loaders; do
        [ -d "$_dir" ] || continue
        if [ -z "$_loaders" ]; then
            _loaders=$_dir
        fi
    done
    [ -n "$_loaders" ] || fail "gdk-pixbuf loader directory not found"

    _version_dir=$(basename "$(dirname "$_loaders")")
    _dest="$RESOURCES/lib/gdk-pixbuf-2.0/$_version_dir/loaders"
    rm -rf "$_dest"
    mkdir -p "$_dest"

    _found=0
    for _dir in \
        "$BREW"/lib/gdk-pixbuf-2.0/*/loaders \
        "$BREW"/opt/gdk-pixbuf/lib/gdk-pixbuf-2.0/*/loaders \
        "$BREW"/opt/librsvg/lib/gdk-pixbuf-2.0/*/loaders; do
        [ -d "$_dir" ] || continue
        for _loader in "$_dir"/*.so; do
            [ -e "$_loader" ] || continue
            cp -fL "$_loader" "$_dest/"
            _found=1
        done
    done
    [ "$_found" -eq 1 ] || fail "no gdk-pixbuf loaders found"
    _svg=0
    for _loader in "$_dest"/*svg*.so; do
        [ -e "$_loader" ] || continue
        _svg=1
    done
    [ "$_svg" -eq 1 ] ||
        fail "the SVG gdk-pixbuf loader (librsvg) is missing"

    _query="$BREW/bin/gdk-pixbuf-query-loaders"
    if [ ! -x "$_query" ]; then
        _query=$(find "$BREW" -name gdk-pixbuf-query-loaders -type f -perm -111 2>/dev/null | sed -n '1p')
    fi
    [ -n "$_query" ] && [ -x "$_query" ] ||
        fail "gdk-pixbuf-query-loaders not found"
    cp -fL "$_query" "$BIN/gdk-pixbuf-query-loaders"
    chmod +x "$BIN/gdk-pixbuf-query-loaders"
    is_macho "$BIN/gdk-pixbuf-query-loaders" ||
        fail "gdk-pixbuf-query-loaders is not a Mach-O executable"
}

copy_schemas
copy_icons
copy_pixbuf_loaders

# Collect the executable and library closure.  All installed programs are
# included: gtkwave, twinwave (when built), the waveform conversion helpers
# and gdk-pixbuf-query-loaders.

QUEUE="$WORK/queue"
PROCESSED="$WORK/processed"
: > "$QUEUE"
: > "$PROCESSED"

find "$BIN" "$LIBS" -type f >> "$QUEUE"
LOADERS=""
for _dir in "$RESOURCES"/lib/gdk-pixbuf-2.0/*/loaders; do
    [ -d "$_dir" ] || continue
    LOADERS=$_dir
    break
done
[ -n "$LOADERS" ] || fail "bundled gdk-pixbuf loader directory not found"
find "$LOADERS" -type f >> "$QUEUE"

while :; do
    _file=$(sed -n '1p' "$QUEUE")
    [ -n "$_file" ] || break
    sed '1d' "$QUEUE" > "$QUEUE.next"
    mv "$QUEUE.next" "$QUEUE"

    if grep -qxF "$_file" "$PROCESSED"; then
        continue
    fi
    printf '%s\n' "$_file" >> "$PROCESSED"

    is_macho "$_file" || continue

    for _dep in $(otool -L "$_file" | sed '1d' | awk '{print $1}'); do
        if is_system_path "$_dep"; then
            continue
        fi

        _resolved=$(resolve_dep "$_file" "$_dep" || true)
        if [ -z "$_resolved" ]; then
            fail "cannot resolve dependency $_dep of $_file"
        fi
        if is_system_path "$_resolved"; then
            continue
        fi

        case "$_resolved" in
            "$RESOURCES"/*)
                # Already part of the application bundle (for example libfst).
                continue
                ;;
        esac

        [ -e "$_resolved" ] ||
            fail "dependency $_dep of $_file does not exist"

        _base=${_resolved##*/}
        if [ -e "$LIBS/$_base" ]; then
            if ! cmp -s "$_resolved" "$LIBS/$_base"; then
                echo "Replacing $LIBS/$_base"
                cp -fL "$_resolved" "$LIBS/$_base"
                printf '%s\n' "$LIBS/$_base" >> "$QUEUE"
            fi
        else
            echo "Bundling $_resolved"
            cp -fL "$_resolved" "$LIBS/$_base"
            printf '%s\n' "$LIBS/$_base" >> "$QUEUE"
        fi
    done
done

# Every installed program must be executable, including the helpers and the
# optional twinwave binary.
find "$BIN" -type f -exec chmod +x {} +

# Rewrite every Mach-O file to use bundle-relative install names.

add_rpath() {
    _file=$1
    _rpath=$2
    if ! rpaths_of "$_file" | grep -qxF "$_rpath"; then
        install_name_tool -add_rpath "$_rpath" "$_file" 2>/dev/null || true
    fi
}

resign() {
    _file=$1
    if command -v codesign >/dev/null 2>&1; then
        codesign --force --sign - "$_file" >/dev/null 2>&1 ||
            fail "failed to ad-hoc sign $_file"
    else
        fail "codesign not available; cannot produce a signed application bundle"
    fi
}

rewrite_macho() {
    _file=$1
    _own=$(otool -D "$_file" 2>/dev/null | sed -n '2p' || true)

    # Drop rpaths that point at Homebrew or at the build/install prefix.  The
    # runtime must only use bundle-relative search paths.
    for _rp in $(rpaths_of "$_file"); do
        case "$_rp" in
            @executable_path/* | @loader_path/* | @rpath | @rpath/*)
                continue
                ;;
            /usr/lib/* | /System/* | /Library/Apple/*)
                continue
                ;;
            *)
                install_name_tool -delete_rpath "$_rp" "$_file" 2>/dev/null || true
                ;;
        esac
    done

    for _dep in $(otool -L "$_file" | sed '1d' | awk '{print $1}'); do
        [ "$_dep" = "$_own" ] && continue

        if is_system_path "$_dep"; then
            continue
        fi

        _base=${_dep##*/}
        if [ ! -e "$LIBS/$_base" ]; then
            _resolved=$(resolve_dep "$_file" "$_dep" || true)
            if [ -z "$_resolved" ]; then
                fail "cannot resolve dependency $_dep of $_file"
            fi
            if is_system_path "$_resolved"; then
                continue
            fi
            _base=${_resolved##*/}
        fi
        [ -e "$LIBS/$_base" ] ||
            fail "dependency $_dep of $_file was not bundled"

        _new=$(bundle_ref "$_file" "$_base")
        if [ "$_dep" != "$_new" ]; then
            install_name_tool -change "$_dep" "$_new" "$_file"
        fi
    done

    if [ -n "$_own" ]; then
        install_name_tool -id "@rpath/${_file##*/}" "$_file"
    fi

    case "$_file" in
        "$BIN"/*)
            add_rpath "$_file" "@executable_path/../lib"
            ;;
        "$LOADERS"/*)
            add_rpath "$_file" "@loader_path/../../../"
            ;;
        "$LIBS"/*)
            add_rpath "$_file" "@loader_path"
            ;;
    esac

    resign "$_file"
}

find "$BIN" "$LIBS" "$LOADERS" -type f > "$WORK/macho-files"
while IFS= read -r _file; do
    is_macho "$_file" || continue
    rewrite_macho "$_file"
done < "$WORK/macho-files"

# Validation: every runtime dependency must be a system library or a file
# inside this bundle.  Referencing the Homebrew prefix or the build prefix is
# a packaging failure, not a warning.

validate_macho() {
    _file=$1
    _own=$(otool -D "$_file" 2>/dev/null | sed -n '2p' || true)

    for _rp in $(rpaths_of "$_file"); do
        case "$_rp" in
            @executable_path/* | @loader_path/* | @rpath | @rpath/*)
                ;;
            /usr/lib/* | /System/* | /Library/Apple/*)
                ;;
            *)
                fail "$_file has non-bundle rpath $_rp"
                ;;
        esac
    done

    for _dep in $(otool -L "$_file" | sed '1d' | awk '{print $1}'); do
        [ "$_dep" = "$_own" ] && continue

        case "$_dep" in
            /usr/lib/* | /System/* | /Library/Apple/* | /usr/libexec/*)
                continue
                ;;
            @executable_path/*)
                _path="$BIN/${_dep#@executable_path/}"
                ;;
            @loader_path/*)
                _path="$(dirname "$_file")/${_dep#@loader_path/}"
                ;;
            *)
                fail "$_file depends on non-bundle path $_dep"
                ;;
        esac
        [ -e "$_path" ] ||
            fail "$_file depends on missing bundle file $_path"
    done
}

while IFS= read -r _file; do
    is_macho "$_file" || continue
    validate_macho "$_file"
done < "$WORK/macho-files"

# Sanity checks for the runtime data the launcher points GTK at.

[ -f "$RESOURCES/share/glib-2.0/schemas/gschemas.compiled" ] ||
    fail "compiled GLib schemas missing"
[ -f "$RESOURCES/share/icons/Adwaita/index.theme" ] ||
    fail "Adwaita icon theme missing"
_svg=0
for _loader in "$LOADERS"/*svg*.so; do
    [ -e "$_loader" ] || continue
    _svg=1
done
[ "$_svg" -eq 1 ] || fail "SVG gdk-pixbuf loader missing"
[ -x "$BIN/gdk-pixbuf-query-loaders" ] ||
    fail "gdk-pixbuf-query-loaders missing from the bundle"
[ -x "$BIN/gtkwave" ] || fail "gtkwave binary missing from the bundle"

for _lib in "$LIBS"/libgtk-4*.dylib; do
    [ -e "$_lib" ] || fail "GTK4 library missing from the bundle"
    break
done
for _lib in "$LIBS"/libadwaita-1*.dylib; do
    [ -e "$_lib" ] || fail "libadwaita library missing from the bundle"
    break
done
for _lib in "$LIBS"/libgdk_pixbuf-2*.dylib; do
    [ -e "$_lib" ] || fail "gdk-pixbuf library missing from the bundle"
    break
done

echo "Bundled $(find "$LIBS" -type f | wc -l | tr -d ' ') libraries and loader modules"
echo "Bundled $(find "$LOADERS" -type f | wc -l | tr -d ' ') gdk-pixbuf loaders"
