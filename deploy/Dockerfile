FROM ubuntu:22.04

LABEL maintainer="BambuStudio Local API Proxy"
LABEL description="Headless BambuStudio as authenticated Bambu Lab printer proxy"

# ── System dependencies ──────────────────────────────────────────────────────
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    # Virtual framebuffer
    xvfb \
    x11-utils \
    # GUI libs required by wxWidgets
    libgtk-3-0 \
    libgdk-pixbuf2.0-0 \
    libglib2.0-0 \
    libx11-6 \
    libxext6 \
    libxrender1 \
    libxfixes3 \
    libxi6 \
    libxrandr2 \
    libxcursor1 \
    libxdamage1 \
    libxcomposite1 \
    libxtst6 \
    # OpenGL (mesa software renderer for headless)
    libgl1-mesa-dri \
    libgl1-mesa-glx \
    libgles2-mesa \
    # Network / SSL
    libssl3 \
    ca-certificates \
    curl \
    # Runtime misc
    libfontconfig1 \
    libfreetype6 \
    fonts-dejavu-core \
    && rm -rf /var/lib/apt/lists/*

# ── Create non-root user ─────────────────────────────────────────────────────
RUN useradd -m -s /bin/bash bambu

# ── Application directory ────────────────────────────────────────────────────
WORKDIR /opt/bambu-proxy

# Copy the built BambuStudio binary and resources
# (build it first with: ./BuildLinux.sh -isfr)
COPY --chown=bambu:bambu build/linux/BambuStudio/ ./bin/
COPY --chown=bambu:bambu deploy/ ./deploy/

RUN chmod +x ./deploy/start-proxy.sh

# ── bambu_networking.so must be provided by the user at runtime ──────────────
# Mount it as a volume: -v /path/to/bambu_networking.so:/opt/bambu-proxy/bin/bambu_networking.so
# This .so is proprietary and MUST NOT be included in this image.
RUN mkdir -p ./bin && \
    echo "IMPORTANT: Mount your bambu_networking.so at /opt/bambu-proxy/bin/bambu_networking.so" \
    > ./bin/README_SO.txt

# ── Runtime configuration ────────────────────────────────────────────────────
ENV DISPLAY=:99
ENV DISPLAY_NUM=99
ENV BAMBU_BIN=/opt/bambu-proxy/bin/BambuStudio
ENV BAMBU_DIR=/home/bambu/.config/BambuStudio
ENV HOME=/home/bambu
# Mesa software rendering (no GPU needed)
ENV LIBGL_ALWAYS_SOFTWARE=1
ENV GALLIUM_DRIVER=llvmpipe

# ── Volumes ──────────────────────────────────────────────────────────────────
# /home/bambu/.config/BambuStudio  — persistent config, tokens, presets
# /opt/bambu-proxy/bin/bambu_networking.so  — proprietary .so (user-supplied)
VOLUME ["/home/bambu/.config/BambuStudio"]

# ── Ports ────────────────────────────────────────────────────────────────────
# 13618 — REST API  (GET /api/devices, GET /api/status/*, POST /api/command/*, POST /api/print/start)
# 8884  — MQTT broker (Bambu-native protocol, device/+/report + device/+/request)
EXPOSE 13618 8884

# ── Entrypoint ───────────────────────────────────────────────────────────────
USER bambu
CMD ["/opt/bambu-proxy/deploy/start-proxy.sh"]
