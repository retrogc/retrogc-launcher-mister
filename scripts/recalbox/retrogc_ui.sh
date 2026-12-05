#!/bin/bash

# RetroGC Launcher UI for Recalbox: replaces EmulationStation with the RetroGC launcher screen.
#
#   retrogc_ui.sh --enable      install the launcher in the share, start it at boot and now
#                               (--install does the same)
#   retrogc_ui.sh --disable     back to EmulationStation, at boot too (or --uninstall)
#   retrogc_ui.sh --start       stop EmulationStation and start the launcher (used at boot)
#   retrogc_ui.sh --stop        stop the launcher (EmulationStation is not started)
#   retrogc_ui.sh --boot on|off start the launcher at boot or not (from the launcher settings)
#
# --install takes the binary for this machine (retrogc-recalbox-<arch>) from the folder of this
# script, e.g. a USB stick or /recalbox/share/system after copying the release zip there.

VERSION="1.0"

DIR="/recalbox/share/system/retrogc"
BINARY="$DIR/retrogc-recalbox"
SCRIPT="$DIR/retrogc_ui.sh"
STARTUP="/recalbox/share/system/custom.sh"
RUNBIN="/tmp/retrogc-recalbox"   # the share may be exFAT, mounted without exec: run a copy
PIDFILE="/tmp/retrogc-recalbox.pid"
LOGFILE="/tmp/retrogc-recalbox.log"
SCRIPT_ONLY_PIDFILE="/tmp/retrogc-launcher.pid"

START_MARK="# >>> RetroGC Launcher UI >>>"
END_MARK="# <<< RetroGC Launcher UI <<<"
SCRIPT_ONLY_MARK="# >>> RetroGC Launcher >>>"

pid_alive() {
    local pidfile="$1" pid
    [[ -f "$pidfile" ]] || return 1
    pid="$(cat "$pidfile" 2>/dev/null)" || return 1
    [[ "$pid" =~ ^[0-9]+$ ]] || return 1
    kill -0 "$pid" 2>/dev/null
}

is_running() { pid_alive "$PIDFILE"; }

# ------------------------------------------------------------ EmulationStation

es_ctl() {
    if command -v es >/dev/null 2>&1; then
        es "$1"
    elif [[ -x /etc/init.d/S31emulationstation ]]; then
        /etc/init.d/S31emulationstation "$1"
    else
        echo "Could not $1 EmulationStation"
        return 1
    fi
}

# ------------------------------------------------------------ boot hook (custom.sh)

# Removes our block and trailing blank lines, so repeated on/off never grows the file.
strip_startup_hook() {
    local content
    sed -i "/$START_MARK/,/$END_MARK/d" "$STARTUP"
    content="$(cat "$STARTUP")"
    if [[ -n "$content" ]]; then
        printf '%s\n' "$content" > "$STARTUP"
    else
        : > "$STARTUP"
    fi
}

install_startup_hook() {
    mkdir -p "$(dirname "$STARTUP")"
    touch "$STARTUP"
    strip_startup_hook
    [[ -s "$STARTUP" ]] && echo >> "$STARTUP"
    # Recalbox runs custom.sh with "start" at boot and "stop" at shutdown
    cat >> "$STARTUP" <<EOF_HOOK
$START_MARK
if [ "\$1" != "stop" ] && [ -f "$SCRIPT" ]; then
    bash "$SCRIPT" --start &
fi
$END_MARK
EOF_HOOK
    sync
}

remove_startup_hook() {
    [[ -f "$STARTUP" ]] && strip_startup_hook
    sync
}

# ------------------------------------------------------------ launcher

start_launcher() {
    if is_running; then
        echo "RetroGC Launcher UI is already running (PID $(cat "$PIDFILE"))."
        return 0
    fi
    if pid_alive "$SCRIPT_ONLY_PIDFILE"; then
        echo "ERROR: the script-only launcher (retrogc.sh) is running: disable it first."
        return 1
    fi
    if [[ ! -f "$BINARY" ]]; then
        echo "ERROR: launcher not found: $BINARY"
        return 1
    fi
    cp "$BINARY" "$RUNBIN" && chmod +x "$RUNBIN" || return 1

    # The launcher draws on the screen EmulationStation uses
    es_ctl stop
    for _ in {1..50}; do
        pgrep -x emulationstation >/dev/null 2>&1 || break
        sleep 0.1
    done

    setsid "$RUNBIN" >"$LOGFILE" 2>&1 </dev/null &
    echo $! > "$PIDFILE"
    for _ in {1..20}; do
        sleep 0.1
        if ! is_running; then
            echo "ERROR: RetroGC Launcher UI exited, see $LOGFILE:"
            tail -n 5 "$LOGFILE"
            rm -f "$PIDFILE"
            es_ctl start
            return 1
        fi
    done
    echo "RetroGC Launcher UI started (PID $(cat "$PIDFILE"))."
}

stop_launcher() {
    if ! is_running; then
        rm -f "$PIDFILE"
        echo "RetroGC Launcher UI is not running."
        return 0
    fi
    local pid
    pid="$(cat "$PIDFILE")"
    kill "$pid"
    for _ in {1..50}; do
        if ! kill -0 "$pid" 2>/dev/null; then
            rm -f "$PIDFILE"
            echo "RetroGC Launcher UI stopped."
            return 0
        fi
        sleep 0.1
    done
    kill -9 "$pid" 2>/dev/null
    rm -f "$PIDFILE"
    echo "RetroGC Launcher UI killed."
}

# ------------------------------------------------------------ install

install() {
    local src arch binary
    src="$(cd "$(dirname "$0")" && pwd)"
    case "$(uname -m)" in
        x86_64)         arch="x86_64" ;;
        aarch64|arm64)  arch="aarch64" ;;
        armv7*|armv8l)  arch="armhf" ;;
        *) echo "ERROR: unsupported machine: $(uname -m)"; return 1 ;;
    esac
    binary="$src/retrogc-recalbox-$arch"
    if [[ ! -f "$binary" ]]; then
        echo "ERROR: $binary not found (copy the whole release zip next to this script)"
        return 1
    fi
    if grep -qF "$SCRIPT_ONLY_MARK" "$STARTUP" 2>/dev/null; then
        echo "ERROR: the script-only launcher (retrogc.sh) starts at boot: disable it first."
        return 1
    fi

    mkdir -p "$DIR"
    stop_launcher >/dev/null
    cp "$binary" "$BINARY" && chmod +x "$BINARY" || return 1
    if [[ "$src/retrogc_ui.sh" != "$SCRIPT" ]]; then
        cp "$src/retrogc_ui.sh" "$SCRIPT" && chmod +x "$SCRIPT" || return 1
    fi
    install_startup_hook
    echo "RetroGC Launcher UI $VERSION installed ($arch): it replaces EmulationStation at boot."
    start_launcher
}

uninstall() {
    remove_startup_hook
    stop_launcher
    es_ctl start
    echo "RetroGC Launcher UI removed from the boot: EmulationStation is back."
    echo "(The files stay in $DIR.)"
}

case "${1:-}" in
    --enable|--install)    install ;;
    --disable|--uninstall) uninstall ;;
    --start)     start_launcher >>"$LOGFILE.boot" 2>&1 ;;  # from custom.sh
    --stop)      stop_launcher ;;
    --boot)      # from the launcher settings
        case "${2:-}" in
            on)  install_startup_hook ;;
            off) remove_startup_hook ;;
            *)   echo "Usage: $0 --boot on|off"; exit 2 ;;
        esac
        ;;
    *)
        echo "RetroGC Launcher UI $VERSION for Recalbox"
        echo "Usage: $0 --enable | --disable | --start | --stop | --boot on|off"
        exit 2
        ;;
esac
