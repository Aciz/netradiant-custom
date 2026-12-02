#!/bin/sh

# set -ex

INSTALLDIR=`pwd`/install

case "$MSYSTEM" in
    UCRT64)     MINGWDIR=/ucrt64 ;;
    CLANG64)    MINGWDIR=/clang64 ;;
    MINGW64)    MINGWDIR=/mingw64 ;;
    MINGW32)    MINGWDIR=/mingw32 ;;
    CLANG32)    MINGWDIR=/clang32 ;;
    CLANGARM64) MINGWDIR=/clangarm64 ;;
    *)          MINGWDIR="$MINGW_PREFIX" ;;
esac

if [ -z "$MINGWDIR" ]; then
    if [[ `file $INSTALLDIR/radiant.exe` == *"x86-64"* ]]; then
        MINGWDIR=/mingw64
    else
        MINGWDIR=/mingw32
    fi
fi

function dependencies_single_target_no_depth {
    local TARGET=$1

    local DEPENDENCIESFILTER="| grep -a 'DLL Name' | sed -r 's/\s+DLL\s+Name\:\s+//' | xargs -i{} which {} 2>/dev/null | grep -a $MINGWDIR/bin"
    local COMMAND="objdump -x $TARGET $DEPENDENCIESFILTER | xargs -i{} echo {}"

    local DEPENDENCIES=`eval "$COMMAND"`

    if [ "$DEPENDENCIES" != "" ]; then
        echo "$DEPENDENCIES"
    fi
}

function dependencies {
    local TARGETS=$@

    local TEMPORARYFILEA="install-dlls-msys2-mingw.alldependencies.tmp"
    local TEMPORARYFILEB="install-dlls-msys2-mingw.dependencies.tmp"

    local ALLDEPENDENCIES=""

    for TARGET in $TARGETS; do
        local ALLDEPENDENCIES=`dependencies_single_target_no_depth "$TARGET" && echo "$ALLDEPENDENCIES"`
    done

    local ALLDEPENDENCIES=`echo "$ALLDEPENDENCIES" | sort -u`

    local NEWDEPENDENCIES="$ALLDEPENDENCIES"

    while [ "$NEWDEPENDENCIES" != "" ]; do
        local DEPENDENCIES=""

        for DEPENDENCY in $NEWDEPENDENCIES; do
            DEPENDENCIES=`dependencies_single_target_no_depth "$DEPENDENCY" && echo "$DEPENDENCIES"`
        done

        echo "$ALLDEPENDENCIES" > "$TEMPORARYFILEA"
        echo "$DEPENDENCIES" | sort -u > "$TEMPORARYFILEB"

        local NEWDEPENDENCIES=`comm -13 "$TEMPORARYFILEA" "$TEMPORARYFILEB"`

        if [ "$NEWDEPENDENCIES" != "" ]; then
            local ALLDEPENDENCIES=`printf '%s\n' "$ALLDEPENDENCIES" "$NEWDEPENDENCIES" | sort`
        fi

        rm "$TEMPORARYFILEA" "$TEMPORARYFILEB"
    done

    if [ "$ALLDEPENDENCIES" != "" ]; then
        echo "$ALLDEPENDENCIES"
    fi
}

for DEPENDENCY in `dependencies ./install/*.exe`; do
    cp -v "$DEPENDENCY" "$INSTALLDIR"
done

cd $MINGWDIR

QTPREFIX="./share/qt${QT_MAJOR:-5}/plugins"

for EXTRAPATH in \
    "$QTPREFIX/imageformats/*.dll" \
    "$QTPREFIX/platforms/*.dll" \
    "$QTPREFIX/styles/*.dll" \
    "$QTPREFIX/iconengines/*.dll" \
; do
    FILES=`find $EXTRAPATH -type f 2>/dev/null`
    if [ -n "$FILES" ]; then
        cp --parent -v $FILES "$INSTALLDIR"
    fi
done
