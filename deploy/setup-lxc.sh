#!/usr/bin/env bash
# BambuStudio Proxy — Proxmox LXC setup script
# -----------------------------------------------
# Run this INSIDE a fresh Ubuntu 22.04 LXC container (privileged=0, nesting=1).
#
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/.../deploy/setup-lxc.sh | bash
#   # or locally:
#   bash /opt/bambu-proxy/deploy/setup-lxc.sh

set -euo pipefail

INSTALL_DIR="/opt/bambu-proxy"
SERVICE_USER="bambu"
SO_PATH="${INSTALL_DIR}/bin/bambu_networking.so"

echo "╔══════════════════════════════════════════════════╗"
echo "║  BambuStudio Local API Proxy — LXC Setup         ║"
echo "╚══════════════════════════════════════════════════╝"

# ── 1. System packages ────────────────────────────────────────────────────────
echo "[1/6] Installing system packages..."
apt-get update -qq
apt-get install -y --no-install-recommends \
    xvfb x11-utils \
    libgtk-3-0 libgdk-pixbuf2.0-0 libglib2.0-0 \
    libx11-6 libxext6 libxrender1 libxfixes3 libxi6 \
    libxrandr2 libxcursor1 libxdamage1 libxcomposite1 libxtst6 \
    libgl1-mesa-dri libgl1-mesa-glx libgles2-mesa \
    libssl3 ca-certificates curl libfontconfig1 libfreetype6 fonts-dejavu-core

# ── 2. Create service user ────────────────────────────────────────────────────
echo "[2/6] Creating service user '${SERVICE_USER}'..."
if ! id "$SERVICE_USER" &>/dev/null; then
    useradd -m -s /bin/bash "$SERVICE_USER"
fi

# ── 3. Verify bambu_networking.so ─────────────────────────────────────────────
echo "[3/6] Checking bambu_networking.so..."
if [ ! -f "$SO_PATH" ]; then
    echo ""
    echo "  ⚠  bambu_networking.so not found at: $SO_PATH"
    echo ""
    echo "  Copy it from your BambuStudio installation:"
    echo "    scp user@desktop:~/.config/BambuStudio/plugins/bambu_networking.so \\"
    echo "        ${SO_PATH}"
    echo ""
    echo "  This file is PROPRIETARY and must be provided by you."
    echo "  Setup will continue — you must copy it before starting the service."
else
    echo "  ✓ Found: $SO_PATH"
fi

# ── 4. Install systemd service ────────────────────────────────────────────────
echo "[4/6] Installing systemd service..."
cp "${INSTALL_DIR}/deploy/bambu-proxy.service" /etc/systemd/system/
# Update paths in service file
sed -i "s|/opt/bambu-proxy|${INSTALL_DIR}|g" /etc/systemd/system/bambu-proxy.service
sed -i "s|User=bambu|User=${SERVICE_USER}|g"  /etc/systemd/system/bambu-proxy.service
sed -i "s|Group=bambu|Group=${SERVICE_USER}|g" /etc/systemd/system/bambu-proxy.service

systemctl daemon-reload
systemctl enable bambu-proxy.service

# ── 5. Set permissions ────────────────────────────────────────────────────────
echo "[5/6] Setting permissions..."
chown -R "$SERVICE_USER:$SERVICE_USER" "$INSTALL_DIR"
chmod +x "${INSTALL_DIR}/deploy/start-proxy.sh"

# ── 6. Summary ────────────────────────────────────────────────────────────────
echo ""
echo "[6/6] Setup complete!"
echo ""
echo "  Next steps:"
echo "  1. Copy bambu_networking.so to: ${SO_PATH}"
echo "  2. Start the service:  systemctl start bambu-proxy"
echo "  3. Check status:       systemctl status bambu-proxy"
echo "  4. View logs:          journalctl -u bambu-proxy -f"
echo ""
echo "  Endpoints (replace HOST with your LXC IP):"
echo "  REST API:   http://HOST:13618/api/devices"
echo "  MQTT:       mqtt://HOST:8884"
echo ""
echo "  First login: open http://HOST:13618 in BambuStudio's web login flow,"
echo "  or use the /login endpoint with your Bambu Lab credentials."
echo ""
