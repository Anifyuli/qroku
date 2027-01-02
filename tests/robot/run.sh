#!/bin/bash
# The robot: Qroku itself, clicked and typed through from within, in a desktop of its own that nobody sees.
#   tests/robot/run.sh [round…]     all rounds without arguments; pictures and logs in build/robot/<round>
# Needs kwin_wayland, dbus-run-session, rsync, python3-dbus, ninja and Qt's Test module. It never touches
# your own notes: each round has its own folders.
# Round 24 only when asked for: it needs Chrome and node, or Firefox, and EXTENSION=<Joplin's web clipper, unpacked; for Firefox the .xpi> PAGES="<button>|<address> …".
set -u
R=$(cd "$(dirname "$0")" && pwd); P=$(cd "$R/../.." && pwd); B=$P/build/robot; T=$B/tree
rounds=("$@"); [ $# = 0 ] && rounds=(1 6 7 10 11 12 14 15 16 20 21 23 25 26 27 28 29 30 31 32 33 34 35)
mkdir -p "$T"
rsync -a --delete --exclude /build --exclude /out --exclude .git --exclude /src/main.cpp --exclude /CMakeLists.txt "$P/" "$T/"
{ sed 's/REQUIRED COMPONENTS Quick QuickControls2/REQUIRED COMPONENTS Test Quick QuickControls2/; s/target_link_libraries(qroku PRIVATE Qt6::Widgets/target_link_libraries(qroku PRIVATE Qt6::Test Qt6::Widgets/' "$P/CMakeLists.txt"; cat "$R/device.cmake"; } > "$B/new.txt"
cmp -s "$B/new.txt" "$T/CMakeLists.txt" || cp "$B/new.txt" "$T/CMakeLists.txt"
python3 -I "$R/main.py" "$P" "$T" || exit 1
cmake -G Ninja -S "$T" -B "$T/build" -DROBOT="$R" -DCMAKE_BUILD_TYPE=RelWithDebInfo > "$B/build.log" && ninja -C "$T/build" qroku device onedrive_test dropbox_test >> "$B/build.log" || { tail -30 "$B/build.log"; exit 1; }

play() { # play <round>
    local i=$1 D=$B/$1 run exe; run=$(mktemp -d)
    rm -rf "$D"; mkdir -p "$D/data" "$D/shared"; echo "XDG_DOCUMENTS_DIR=\"$D\"" > "$D/data/user-dirs.dirs"
    export PHASE=$i OUT=$D SHARED=$D/shared SRC=$R/in PICS=$R/files MD=$R/rich.md JEX=$P/tests/joplin.jex TOOL=$T/build/device HERE=$R \
        LC_ALL=C.UTF-8 DICPATH="$P/tests/dict" XDG_DATA_HOME=$D/data XDG_CONFIG_HOME=$D/data XDG_RUNTIME_DIR=$run QT_FORCE_STDERR_LOGGING=1
    case $i in
    1) # three days with the same notes
        for PHASE in 1 2 3; do QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software timeout 60 "$T/build/qroku"; done ;;
    *)
        [ "$i" = 11 ] && for n in "Home Water" "Work Minutes" "Plans Trip" "Lists Shopping"; do QT_QPA_PLATFORM=offscreen "$TOOL" "$D/data" new $n x; done
        [ "$i" = 11 ] && rm -rf "$D/seed" && mkdir "$D/seed" && mv "$D"/data/t.sqlite* "$D/seed/" && QT_QPA_PLATFORM=offscreen "$TOOL" "$D/seed" sync "$SHARED"
        if [ "$i" = 14 ] || [ "$i" = 26 ]; then QT_QPA_PLATFORM=offscreen timeout 100 "$T/build/$([ "$i" = 14 ] && echo onedrive || echo dropbox)_test" --serve > "$D/port" & server=$!; sleep 1; export FAKE=http://127.0.0.1:$(cat "$D/port"); fi
        exe=$T/build/qroku; [ "$i" = 35 ] && exe=$D/qroku && cp "$T/build/qroku" "$exe" # this round replaces it
        SLOW=1 QT_QPA_PLATFORM=wayland QT_QPA_PLATFORMTHEME=kde timeout 90 dbus-run-session -- env -u DISPLAY -u WAYLAND_DISPLAY \
            kwin_wayland --virtual --no-lockscreen --width 1500 --height 950 --exit-with-session "$R/session.sh $exe"
        [ "$i" = 14 ] || [ "$i" = 26 ] && kill $server ;;
    esac > "$D/log" 2>&1
    [ -s "$D/app.log" ] || cp "$D/log" "$D/app.log"
    rm -rf "$run"
    grep -hE '^qrc:.*(Error|Binding loop|Cannot|Unable)' "$D/app.log" | sort -u | sed 's/^/FAIL: a warning from QML: /' > "$D/qml.txt"; cat "$D/qml.txt" >> "$D/app.log"
    grep -h 'FAIL\|passed' "$D/app.log" | cut -c1-240
    grep -q passed "$D/app.log" && ! grep -q FAIL "$D/app.log"
}
bad=0
for ((k = 0; k < ${#rounds[@]}; k += 3)); do # three at a time: more would be too slow for the clicks
    jobs=()
    for i in "${rounds[@]:k:3}"; do (play "$i") & jobs+=($!); done
    for j in "${jobs[@]}"; do wait "$j" || bad=1; done
done
exit $bad
