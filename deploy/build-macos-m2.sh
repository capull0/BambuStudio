#!/bin/bash
# build-macos-m2.sh — Build BambuStudio on Apple Silicon (M1/M2/M3)
#
# Does NOT require Xcode.app — Command Line Tools are sufficient.
# Uses Ninja generator (faster than Xcode, no .app needed).
#
# Usage:
#   ./deploy/build-macos-m2.sh          # full build (deps + slicer)
#   ./deploy/build-macos-m2.sh -d       # deps only (first run, takes ~30-45 min)
#   ./deploy/build-macos-m2.sh -s       # slicer only (after deps are built)
#   ./deploy/build-macos-m2.sh -s -b    # slicer rebuild without CMake reconfigure
#   ./deploy/build-macos-m2.sh -j4      # limit parallel jobs

set -e
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

# ── Defaults ──────────────────────────────────────────────────────────────────
ARCH="arm64"
BUILD_TARGET="all"
BUILD_ONLY=""
JOBS=""

# ── Argument parsing ──────────────────────────────────────────────────────────
while getopts "dsbj:h" opt; do
    case "$opt" in
        d) BUILD_TARGET="deps" ;;
        s) BUILD_TARGET="slicer" ;;
        b) BUILD_ONLY="-b" ;;
        j) JOBS="$OPTARG" ;;
        h)
            echo "Usage: $0 [-d|-s] [-b] [-jN]"
            echo "  -d    Build dependencies only (first time, ~30-45 min)"
            echo "  -s    Build slicer only (requires deps to be built first)"
            echo "  -b    Skip CMake reconfigure (incremental build)"
            echo "  -jN   Limit to N parallel jobs (default: all cores)"
            exit 0
            ;;
        *) ;;
    esac
done

# ── Colours ───────────────────────────────────────────────────────────────────
RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; NC='\033[0m'
info()    { echo -e "${GREEN}[INFO]${NC} $*"; }
warn()    { echo -e "${YELLOW}[WARN]${NC} $*"; }
error()   { echo -e "${RED}[ERROR]${NC} $*"; exit 1; }

# ── Preflight checks ──────────────────────────────────────────────────────────
info "Checking prerequisites..."

# clang
if ! clang --version &>/dev/null; then
    error "clang not found. Install Xcode Command Line Tools:\n  xcode-select --install"
fi

# cmake
if ! cmake --version &>/dev/null; then
    error "cmake not found. Install via Homebrew:\n  brew install cmake"
fi

# ninja
if ! command -v ninja &>/dev/null; then
    warn "ninja not found in PATH. Installing via Homebrew..."
    brew install ninja
fi

# gettext (msgfmt needed for translations)
if ! command -v msgfmt &>/dev/null; then
    warn "gettext not found. Installing via Homebrew..."
    brew install gettext
    # Homebrew gettext is keg-only, add to PATH
    export PATH="$(brew --prefix gettext)/bin:$PATH"
fi

# git
if ! git --version &>/dev/null; then
    error "git not found. Install via:\n  xcode-select --install"
fi

# Check macOS SDK
SDK_VER=$(xcrun --sdk macosx --show-sdk-version 2>/dev/null || echo "unknown")
MACOS_VER=$(sw_vers -productVersion 2>/dev/null || echo "unknown")
info "macOS: $MACOS_VER  |  SDK: $SDK_VER  |  Arch: $ARCH"

# Check Xcode.app vs CLT-only
if ! xcodebuild -version &>/dev/null 2>&1; then
    info "No Xcode.app found — using Ninja generator (CLT-only mode)"
fi

# ── Parallel jobs ─────────────────────────────────────────────────────────────
if [ -z "$JOBS" ]; then
    JOBS=$(sysctl -n hw.logicalcpu 2>/dev/null || echo 4)
fi
info "Parallel jobs: $JOBS"

# ── Paths ─────────────────────────────────────────────────────────────────────
DEPS_BUILD_DIR="$ROOT_DIR/deps/build/$ARCH"
DEPS_INSTALL_DIR="$DEPS_BUILD_DIR/BambuStudio_deps"
BUILD_DIR="$ROOT_DIR/build/$ARCH"

# ── Ensure gettext is on PATH (Homebrew keg-only) ────────────────────────────
GETTEXT_PREFIX="$(brew --prefix gettext 2>/dev/null)"
if [ -n "$GETTEXT_PREFIX" ] && [ -d "$GETTEXT_PREFIX/bin" ]; then
    export PATH="$GETTEXT_PREFIX/bin:$PATH"
fi

# ── Run BuildMac.sh ───────────────────────────────────────────────────────────
BUILD_FLAGS="-a $ARCH -x"   # -x = Ninja generator (no Xcode.app required)

if [ -n "$BUILD_ONLY" ]; then
    BUILD_FLAGS="$BUILD_FLAGS -b"
fi

if [ -n "$JOBS" ]; then
    export CMAKE_BUILD_PARALLEL_LEVEL="$JOBS"
fi

cd "$ROOT_DIR"

case "$BUILD_TARGET" in
    deps)
        info "Building dependencies (arm64, Ninja) ..."
        info "This takes 30-45 minutes on first run."
        info "Output: $DEPS_INSTALL_DIR"
        ./BuildMac.sh -d $BUILD_FLAGS
        info "✅ Dependencies built successfully"
        ;;
    slicer)
        # Verify deps exist
        if [ ! -d "$DEPS_INSTALL_DIR/usr/local" ]; then
            error "Dependencies not found at $DEPS_INSTALL_DIR\nRun: $0 -d  first"
        fi
        info "Building BambuStudio slicer (arm64, Ninja, Release) ..."
        ./BuildMac.sh -s $BUILD_FLAGS
        APP="$BUILD_DIR/BambuStudio/BambuStudio.app"
        if [ -d "$APP" ]; then
            info "✅ Build successful!"
            info "App: $APP"
            echo ""
            echo "  Run:  open \"$APP\""
            echo "  or:   \"$APP/Contents/MacOS/BambuStudio\""
        else
            warn "Build finished but .app not found at expected path: $APP"
        fi
        ;;
    all)
        if [ -d "$DEPS_INSTALL_DIR/usr/local" ]; then
            info "Dependencies already built, skipping deps step."
            info "To rebuild deps: $0 -d"
            ./BuildMac.sh -s $BUILD_FLAGS
        else
            info "=== Step 1/2: Building dependencies (arm64, Ninja) ==="
            info "This takes 30-45 minutes on first run."
            ./BuildMac.sh -d $BUILD_FLAGS
            info "=== Step 2/2: Building slicer ==="
            ./BuildMac.sh -s $BUILD_FLAGS
        fi
        APP="$BUILD_DIR/BambuStudio/BambuStudio.app"
        if [ -d "$APP" ]; then
            info "✅ Full build successful!"
            info "App: $APP"
            echo ""
            echo "  Run:  open \"$APP\""
        fi
        ;;
esac
