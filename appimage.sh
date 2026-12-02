#!/bin/bash
set -e

APPDIR="NetRadiant-Custom.AppDir"
APPNAME="NetRadiant-Custom"
BINARY="radiant.x86_64"
DESKTOP="netradiantcustom.desktop"
ICON="$BINARY"
ICON_SRC="install/bitmaps/logo.svg"
ICON_DEST="$APPDIR/$ICON.svg"


echo "[1/5] Preparing AppDir structure..."
mkdir -p "$APPDIR/usr/bin"

echo "[2/5] Copying executable and support files..."
cp -r install/. "$APPDIR/usr/bin/"

echo "[3/5] Generating desktop file..."
DESKTOP_FILE="$APPDIR/$DESKTOP"
cat > "$DESKTOP_FILE" <<EOF
[Desktop Entry]
Name=$APPNAME
Exec=$BINARY %F
Icon=$ICON
Type=Application
Categories=Game;Graphics;
StartupWMClass=NetRadiant-Custom
EOF

install "$ICON_SRC"  "$ICON_DEST"

echo "[4/5] Linuxdeploy downloading..."
wget -c -nv "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage"
chmod +x linuxdeploy-x86_64.AppImage
wget -c -nv "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage"
chmod +x linuxdeploy-plugin-qt-x86_64.AppImage

APPIMAGETOOL=./linuxdeploy-x86_64.AppImage

echo "[5/5] Building AppImage..."
if [ "${QT:-6}" = "6" ]; then
    # linuxdeploy-plugin-qt bundles only libqxcb.so by default, so native Wayland would
    # fail with "Could not find the Qt platform plugin 'wayland'". Bundle the Wayland
    # platform plugin(s) available in this Qt version, and use the waylandcompositor hook
    # to also deploy the matching graphics integration, shell and decoration plugins.
    QMAKE_CMD="${QMAKE:-}"
    if [ -z "$QMAKE_CMD" ]; then
        if command -v qmake6 >/dev/null 2>&1; then
            QMAKE_CMD=qmake6
        else
            QMAKE_CMD=qmake
        fi
    fi

    # Make linuxdeploy-plugin-qt use the same Qt installation we are inspecting.
    export QMAKE="$QMAKE_CMD"
    QT_PLUGINS_PATH=$("$QMAKE_CMD" -query QT_INSTALL_PLUGINS 2>/dev/null)
    WAYLAND_PLATFORMS=""
    for plugin in libqwayland.so libqwayland-egl.so libqwayland-generic.so; do
        if [ -f "$QT_PLUGINS_PATH/platforms/$plugin" ]; then
            WAYLAND_PLATFORMS="${WAYLAND_PLATFORMS:+$WAYLAND_PLATFORMS;}$plugin"
        fi
    done
    if [ -n "$WAYLAND_PLATFORMS" ]; then
        export EXTRA_PLATFORM_PLUGINS="$WAYLAND_PLATFORMS"
        export EXTRA_QT_MODULES="waylandcompositor"
    else
        echo "Warning: no Qt Wayland platform plugin found, building an X11-only AppImage." >&2
    fi
fi
"$APPIMAGETOOL" --desktop-file $APPDIR/*.desktop --icon-file=$ICON_DEST --deploy-deps-only $APPDIR/usr/bin/modules --deploy-deps-only $APPDIR/usr/bin/plugins --appdir=$APPDIR --plugin qt --output appimage

echo "Done!"
echo "Built: ${APPNAME}-x86_64.AppImage"
