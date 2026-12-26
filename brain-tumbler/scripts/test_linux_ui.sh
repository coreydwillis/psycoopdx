#!/bin/bash
set -euo pipefail
export GDK_BACKEND=x11 GSK_RENDERER=cairo GTK_A11Y=none
export HOME="$(mktemp -d)"
mkdir -p captures
# The front page's player count comes from a stand-in for the PsyNet server
python3 tests/fake_psynet.py 27790 3 2 &
server=$!
export BRAIN_TUMBLER_DIRECTORY=127.0.0.1:27790
python3 brain-tumbler >captures/application.log 2>&1 &
pid=$!
trap 'kill "$pid" "$server" 2>/dev/null || true' EXIT
for attempt in {1..30}; do
    if ! kill -0 "$pid" 2>/dev/null; then
        cat captures/application.log
        exit 1
    fi
    window=$(xdotool search --onlyvisible --pid "$pid" 2>/dev/null | head -1 || true)
    if [[ -n "$window" ]]; then
        sleep 3
        import -window "$window" captures/linux.png
        read -r width height colors < <(identify -format '%w %h %k\n' captures/linux.png)
        if (( width < 500 || height < 360 || colors < 32 )); then
            echo "Unexpected GTK window: $width x $height, $colors colors"
            exit 1
        fi
        if grep -q 'Traceback (most recent call last)' captures/application.log; then
            cat captures/application.log
            exit 1
        fi
        # Ctrl+2 opens the second tab (Graphics)
        xdotool windowfocus "$window"
        xdotool key ctrl+2
        sleep 2
        import -window "$window" captures/linux-graphics.png
        if cmp -s captures/linux.png captures/linux-graphics.png; then
            echo "Ctrl+2 didn't change the tab"
            exit 1
        fi
        # Ctrl+3..8 open the remaining tabs
        last=captures/linux-graphics.png
        for tab in 3:controls 4:gameplay 5:fixes 6:launch 7:hosting 8:cut-content; do
            xdotool key "ctrl+${tab%%:*}"
            sleep 2
            import -window "$window" "captures/linux-${tab#*:}.png"
            if cmp -s "$last" "captures/linux-${tab#*:}.png"; then
                echo "Ctrl+${tab%%:*} didn't change the tab"
                exit 1
            fi
            last="captures/linux-${tab#*:}.png"
        done
        # A narrow window moves the tabs to the bottom
        xdotool windowsize "$window" 560 760
        sleep 2
        import -window "$window" captures/linux-narrow.png
        if grep -qE 'Traceback \(most recent call last\)|Gtk-CRITICAL|Adwaita-CRITICAL' captures/application.log; then
            cat captures/application.log
            exit 1
        fi
        exit 0
    fi
    sleep 1
done
cat captures/application.log
exit 1
