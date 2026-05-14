#!/usr/bin/env bash
# BambuStudio Proxy — headless startup wrapper
# ------------------------------------------------
# Starts Xvfb (virtual framebuffer) and then BambuStudio as an
# authenticated printer proxy exposing:
#   REST API  →  http://localhost:13618/api/...
#   MQTT      →  mqtt://0.0.0.0:8884   (Bambu-native protocol)
#
# Usage:
#   ./start-proxy.sh              # foreground (for systemd ExecStart)
#   ./start-proxy.sh --daemon     # background (for manual use)
#
# Environment variables:
#   DISPLAY_NUM   Xvfb display number    (default: 99)
#   MQTT_PORT     MQTT broker port        (default: 8884)
#   BAMBU_DIR     BambuStudio data dir    (default: ~/.config/BambuStudio)
#   BAMBU_BIN     Path to BambuStudio     (default: auto-detect)

set -euo pipefail

DISPLAY_NUM="${DISPLAY_NUM:-99}"
EXPORT_DISPLAY=":${DISPLAY_NUM}"
BAMBU_DIR="${BAMBU_DIR:-${HOME}/.config/BambuStudio}"
BAMBU_BIN="${BAMBU_BIN:-}"
DAEMON="${1:-}"

# ── Locate BambuStudio binary ────────────────────────────────────────────────
if [ -z "$BAMBU_BIN" ]; then
    for candidate in \
        "/usr/local/bin/bambu-studio" \
        "/opt/bambu-studio/bambu-studio" \
        "/usr/bin/bambu-studio" \
        "${HOME}/AppImages/BambuStudio.AppImage" \
        "$(dirname "$0")/../build/linux/BambuStudio/BambuStudio"
    do
        if [ -x "$candidate" ]; then
            BAMBU_BIN="$candidate"
            break
        fi
    done
fi

if [ -z "$BAMBU_BIN" ]; then
    echo "ERROR: BambuStudio binary not found. Set BAMBU_BIN env var."
    exit 1
fi

echo "Using BambuStudio: $BAMBU_BIN"
echo "Data dir:          $BAMBU_DIR"
echo "Display:           $EXPORT_DISPLAY"

# ── Ensure Xvfb is running ───────────────────────────────────────────────────
if ! pgrep -f "Xvfb ${EXPORT_DISPLAY}" >/dev/null 2>&1; then
    echo "Starting Xvfb on display ${EXPORT_DISPLAY}..."
    Xvfb "${EXPORT_DISPLAY}" -screen 0 1024x768x24 -nolisten tcp &
    XVFB_PID=$!
    sleep 1
    if ! kill -0 "$XVFB_PID" 2>/dev/null; then
        echo "ERROR: Xvfb failed to start"
        exit 1
    fi
    echo "Xvfb PID: $XVFB_PID"
else
    echo "Xvfb already running on ${EXPORT_DISPLAY}"
fi

export DISPLAY="$EXPORT_DISPLAY"

# ── Write PID file ───────────────────────────────────────────────────────────
PID_FILE="${BAMBU_DIR}/proxy.pid"
mkdir -p "$BAMBU_DIR"

cleanup() {
    echo "Shutting down..."
    [ -f "$PID_FILE" ] && rm -f "$PID_FILE"
}
trap cleanup EXIT INT TERM

# ── Launch BambuStudio ───────────────────────────────────────────────────────
echo "Launching BambuStudio proxy..."
echo "  REST API:  http://0.0.0.0:13618/api"
echo "  MQTT:      mqtt://0.0.0.0:8884"
echo ""

if [ "$DAEMON" = "--daemon" ]; then
    "$BAMBU_BIN" &
    echo $! > "$PID_FILE"
    echo "BambuStudio proxy started (PID $(cat "$PID_FILE"))"
else
    # Foreground — used by systemd
    exec "$BAMBU_BIN"
fi
