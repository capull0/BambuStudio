# BambuStudio Copilot Instructions

BambuStudio is a C++ 3D printing slicer based on PrusaSlicer/Slic3r, with significant additions by Bambu Lab (multi-plate management, AMS filament system, cloud printing, calibration wizards).

## Build System

The build is two-phase: **deps first, then slicer**. Dependencies are large and pre-built into `deps/build/{arch}/BambuStudio_deps/`.

### macOS
```bash
# Build deps (once, or after deps change)
./BuildMac.sh -d -x -a arm64

# Build slicer (iterative development)
./BuildMac.sh -s -x -a arm64 -b   # -b = skip CMake reconfigure

# Combined full build
./BuildMac.sh -x -a arm64
```
Flags: `-x` uses Ninja (faster than default Xcode), `-a arm64|x86_64|universal`, `-c Debug|Release`.  
Output lands in `build/{arch}/BambuStudio/BambuStudio.app`.

### Linux
```bash
sudo ./BuildLinux.sh -ur    # install system deps
./BuildLinux.sh -isfr       # build deps + slicer + AppImage
```

### Windows
```bat
build_win.bat -s all -d "deps\build\out_deps"
```
Or manual CMake (Visual Studio 2022, x64):
```bat
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A X64 ^
  -DBBL_RELEASE_TO_PUBLIC=1 -DBBL_INTERNAL_TESTING=0 ^
  -DCMAKE_PREFIX_PATH="<deps>\usr\local"
cmake --build . --target install --config Release -- -m
```
**CMake must be 3.13–3.x on Windows; 4.0+ is explicitly rejected.**

## Tests

Tests use Catch2 and are built alongside the slicer. After a build:
```bash
cd build/{arch}
ctest --output-on-failure

# Run a single test suite
./tests/libslic3r/libslic3r_tests "[geometry]"

# List all test cases in a suite
./tests/libslic3r/libslic3r_tests --list-test-names-only
```
Test suites: `libslic3r`, `libnest2d`, `slic3rutils`, `fff_print`, `sla_print`. Source lives under `tests/`.

## Architecture

```
src/
  libslic3r/          Core slicing engine (no GUI dependency)
    GCode/            G-code generation (GCodeProcessor, WipeTower, ToolOrdering…)
    Fill/             Infill pattern implementations
    Support/          Support material algorithms (tree, normal)
    SLA/              SLA/resin print logic
    Format/           File format parsers (3MF, AMF, STL, OBJ, STEP…)
  slic3r/
    GUI/              wxWidgets UI layer
      Widgets/        Custom reusable UI controls (Button, ComboBox, CheckBox…)
      Gizmos/         3D viewport gizmos (scale, cut, paint…)
      Jobs/           Background job infrastructure (SlicingJob, SendJob…)
      DeviceTab/      Printer device management panels
    Config/           UI config helpers
    Utils/            UI-side utilities
deps/                 Third-party deps (Boost, wxWidgets, OpenVDB, TBB, OCCT, OpenCV…)
tests/                Catch2 test suites
```

**Key classes:**
- `GUI_App` — application singleton (access via `wxGetApp()`)
- `MainFrame` — top-level window; hosts the tab notebook
- `Plater` — central workbench panel; owns `PartPlateList`, `Model`, `BackgroundSlicingProcess`
- `PartPlate` / `PartPlateList` — BBL multi-plate system (each plate slices independently)
- `Model` / `ModelObject` / `ModelInstance` — scene object hierarchy
- `Print` / `PrintObject` / `Layer` / `LayerRegion` — slicing data hierarchy
- `BackgroundSlicingProcess` — runs slicing on a worker thread; posts events to GUI
- `PrintConfig` / `DynamicPrintConfig` / `Preset` / `PresetBundle` — layered config system

## Coordinate System

All polygon/path geometry uses **fixed-point integer** `coord_t` (`int32_t`). Physical millimeters are stored as `coordf_t` (`double`).

Conversion: `SCALING_FACTOR = 1e-5`, so **1 coord unit = 0.00001 mm** (10 nm).

```cpp
coord_t   scaled_val = scale_(mm_val);      // mm → coord_t
coordf_t  mm_val     = unscale_(coord_val); // coord_t → mm

// Template versions (preferred for new code):
coord_t   v = scaled<coord_t>(3.0);   // 3mm → 300000
double    d = unscaled<double>(v);     // → 3.0
```

Never mix `coord_t` and `coordf_t` arithmetic without explicit conversion.

## Key Conventions

### BBS/BBL Change Markers
Bambu Lab modifications to upstream PrusaSlicer code are tagged with inline comments:
```cpp
// BBS: explanation of why this differs from upstream
//BBS
// BBL: ...
```
When modifying code that has these markers, preserve them. When adding new BBL-specific logic, add a `// BBS:` comment.

### Build-Time Feature Flags
`BBL_RELEASE_TO_PUBLIC` and `BBL_INTERNAL_TESTING` are compile-time integers injected via CMake into `libslic3r_version.h`:
- Local dev default: `BBL_RELEASE_TO_PUBLIC=0`, `BBL_INTERNAL_TESTING=1`
- Public CI builds: `-DBBL_RELEASE_TO_PUBLIC=1 -DBBL_INTERNAL_TESTING=0`

Gate public-only or dev-only behaviour with `#if BBL_RELEASE_TO_PUBLIC` / `#if !BBL_RELEASE_TO_PUBLIC`.

### Namespace
All core library code lives in `namespace Slic3r`. GUI code also uses `namespace Slic3r::GUI`.

### Precompiled Headers
Both `libslic3r` and `slic3r` use precompiled headers (`pchheader.hpp`). Heavy common includes go there; don't add new broad `#include` blocks to headers unnecessarily.

### Tab Navigation (GUI)
`MainFrame` hosts a `wxNotebook`. Tab indices are managed via the `TabPosition` enum in `MainFrame.hpp`. **Do not use hardcoded integer indices** to select tabs — use the panel pointer overload `select_tab(wxPanel*)` or the named `TabPosition` enum value, since optional tabs (e.g., Multi-device) shift indices at runtime.

### Background Jobs
Long operations (slicing, sending to printer, file loading) use the `Job` / `Worker` infrastructure in `src/slic3r/GUI/Jobs/`. A job runs on a thread pool and posts `wxCommandEvent`s back to the main thread on completion. Never update UI directly from a worker thread.

### Config System
- `PrintConfig`, `PrintObjectConfig`, `PrintRegionConfig` — static (compile-time-known fields), used during actual slicing
- `DynamicPrintConfig` — runtime key-value map, used in the UI and preset loading
- Preset files: JSON/INI under the user data directory, managed by `PresetBundle`

### Code Style
A `.clang-format` is provided: 4-space indent, 178-column limit, C++11, `PointerAlignment: Right`. Run `clang-format` before committing changed C++ files.

## openspec

`openspec/changes/` contains structured change proposals. Each change lives in a dated directory with `proposal.md`, `design.md`, and `tasks.md`. When implementing a tracked change, read the corresponding spec files first.

---

## Bambu Lab Cloud API

BambuStudio communicates with Bambu Lab's cloud backend (see `DeviceManager.cpp`, `SelectMachine.cpp`, `SendToPrinter.cpp`, `PrintJob.*`). The protocol is also documented and implemented as a Python reference library at [coelacant1/Bambu-Lab-Cloud-API](https://github.com/coelacant1/Bambu-Lab-Cloud-API).

### Base URLs

| Region  | REST API                      | MQTT Broker                       |
|---------|-------------------------------|-----------------------------------|
| Global  | `https://api.bambulab.com`    | `us.mqtt.bambulab.com:8883` (TLS) |
| China   | `https://api.bambulab.cn`     | `cn.mqtt.bambulab.com:8883` (TLS) |

### Authentication

All API calls require a **JWT Bearer token** (`Authorization: Bearer <token>`). Tokens are obtained via a two-step login that always includes email 2FA:

1. `POST /v1/user-service/user/login` with `{account, password}` → either returns `accessToken` directly, or returns `{loginType: "verifyCode"}` to trigger email code flow.
2. `POST /v1/user-service/user/sendemail/code` with `{email, type: "codeLogin"}` → sends 6-digit code.
3. `POST /v1/user-service/user/login` with `{account, code}` → returns `accessToken`.

Token format is **RS256 JWT**, valid approximately 3 months (not 24h). Store in `~/.bambu_token` (mode 0600); never embed in source.

Optional security headers for enhanced requests:
```
x-bbl-app-certification-id: <cert_id>
x-bbl-device-security-sign: <RSA-SHA256 signature of current timestamp>
```

### Key REST Endpoints

```
GET  /v1/iot-service/api/user/bind                  # list bound devices
POST /v1/iot-service/api/user/bind                  # bind a device
DELETE /v1/iot-service/api/user/bind?dev_id=<id>    # unbind

GET  /v1/iot-service/api/user/device/info?device_id=<id>
GET  /v1/iot-service/api/user/device/version?device_id=<id>

GET  /v1/user-service/my/tasks?deviceId=<id>&after=<task_id>&limit=20
POST /v1/user-service/my/task                       # create print task
GET  /v1/iot-service/api/user/task/{task_id}

GET  /v1/iot-service/api/user/upload?filename=<f>&size=<n>  # get S3 upload URLs
GET  /v1/user-service/my/profile                    # verify token / get user info
```

Device object shape:
```json
{
  "dev_id": "01234567890ABCD",
  "name": "P1S 1",
  "online": true,
  "print_status": "ACTIVE",
  "dev_model_name": "C11",
  "dev_product_name": "P1P",
  "dev_access_code": "01234567"
}
```

### File Upload (Two-Step S3)

Cloud file upload always requires **two** `PUT` requests to pre-signed S3 URLs returned by `/v1/iot-service/api/user/upload`:

```
PUT <filename_url>   Content-Type: application/octet-stream   ← file bytes
PUT <size_url>       Content-Type: text/plain                  ← file size as ASCII
```

**Do not add extra headers** — S3 signed URLs embed a signature over the exact request, and any unexpected header causes `SignatureDoesNotMatch` (403).

### MQTT — Real-Time Printer Control

MQTT over TLS (port 8883). Auth: username = `u_<user_id>`, password = access token.

```
Subscribe:  device/<device_id>/report    ← printer status pushes (~0.5–2 s)
Publish:    device/<device_id>/request   ← send commands
```

**Request full status dump:**
```json
{ "pushing": { "command": "pushall" } }
```

**Print control commands** (published to `request` topic):
```json
{ "print": { "command": "pause" } }
{ "print": { "command": "resume" } }
{ "print": { "command": "stop" } }
{ "print": { "command": "set_nozzle_temp", "param": "220" } }
{ "print": { "command": "set_bed_temp",    "param": "60" } }
{ "print": { "command": "set_fan_speed",   "param": "80" } }
```

**Status message shape** (received on `report` topic, `print` key):
```json
{
  "gcode_state":       "IDLE|RUNNING|PAUSE|FAILED|FINISH",
  "mc_percent":        45,
  "mc_remaining_time": 3600,
  "layer_num":         125,
  "total_layer_num":   250,
  "nozzle_temper":     220.0,
  "bed_temper":        60.0,
  "chamber_temper":    35.0,
  "nozzle_diameter":   "0.4",
  "spd_mag":           100,
  "print_error":       0,
  "hms":               [{ "attr": 123, "code": 65543 }],
  "ams":               { "ams": [ ... ], "tray_now": "255" },
  "vt_tray":           { "id": "254", "tray_type": "PLA" },
  "ipcam":             { "ipcam_record": "enable", "timelapse": "disable" },
  "lights_report":     [{ "node": "chamber_light", "mode": "on" }]
}
```

### AMS Data Structure

AMS data arrives embedded in device bind responses and in live MQTT `report` messages. Up to 4 AMS units × 4 trays each (IDs 0–3), plus external spool at `tray_id = 254`.

Key tray fields:
- `state`: 0 = empty, 3 = ready
- `filament_type`: `"PLA"`, `"PETG-CF"`, `"ABS"`, `"TPU"`, `"PA-CF"`, `"PC"`, etc.
- `filament_color`: 8-char RGBA hex (e.g. `"FF0000FF"` = red, opaque)
- `remain`: remaining length in mm (-1 = unknown)
- `k`, `n`: pressure advance / flow calibration values
- `tray_info_idx`: Bambu Lab filament profile ID (e.g. `"GFG50"`)
- `humidity`: 0–5 index (lower = drier); `humidity_raw` = actual %

### Local Network Access (No Cloud)

Without cloud connectivity, printers expose:
- **P1/A1 series**: TLS/TCP port 6000 — JPEG frame stream
- **X1 series**: RTSP on port 322
- **FTP**: for direct file upload — credentials are `bblp` / `<access_code>` from device info

The `dev_access_code` from the device bind response is the local auth credential for both MQTT (local broker) and FTP.

### ⚠️ API Restrictions as of 2025/2026 (P1S firmware 01.10.00.00)

Bambu Lab introduced mandatory authentication for **write commands** starting January 2025 (X1 first, P1S from firmware ~01.09.00.00 / late 2025). Status as of May 2026:

| Feature | Standard Mode (default) | Developer Mode (user opt-in) |
|---------|------------------------|------------------------------|
| Cloud REST login / device list | ✅ | ✅ |
| MQTT status monitoring (read) | ✅ | ✅ |
| MQTT write commands (print, temp, AMS…) | ❌ "MQTT Command Verification Failed" | ✅ |
| Local MQTT (`bblp` / access_code) | ❌ writes blocked | ✅ full access |
| FTP upload | ❌ | ✅ |
| Local camera stream | Bambu Connect only | ✅ |

**Developer Mode** must be enabled manually on the printer touchscreen. Bambu Lab provides no support for it. Once enabled: local MQTT on port 8883 with `bblp` / `dev_access_code` gives full unrestricted control.

**Broken endpoint:** `POST /v1/user-service/user/refreshtoken` always returns **401** — treat the access token itself as long-lived (expires ~3 months). Re-login is required after expiry.

**MQTT username format:** The numeric user ID is no longer embedded in the JWT. Fetch it from:
```
GET /v1/design-user-service/my/preference  →  .uid (integer)
```
MQTT username must be `u_<uid>` (e.g. `u_1234567`).

Sources: Bambu Lab blog (Jan 2025, May 2026), BambuStudio GitHub issues #9254, #9344, greghesp/ha-bambulab #1968, [OpenBambuAPI](https://github.com/Doridian/OpenBambuAPI).

---

## OrcaSlicer-bambulab Fork — Architecture Insights

The [FULU-Foundation/OrcaSlicer-bambulab](https://github.com/FULU-Foundation/OrcaSlicer-bambulab) fork (the one Bambu Lab called out in May 2026 for identity spoofing) introduced a clean abstraction layer that is highly relevant for proxy/middleware development. Cloned to `/Users/thn/GIT/private/OrcaSlicer-bambulab`.

### Agent Abstraction Architecture

The fork decouples the proprietary `bambu_networking.so` behind two interfaces:

```
ICloudServiceAgent   ←→   BBLCloudServiceAgent   (wraps .so via BBLNetworkPlugin)
                     ←→   OrcaCloudServiceAgent   (native OAuth 2.0 PKCE, no .so)

IPrinterAgent        ←→   BBLPrinterAgent         (wraps .so via BBLNetworkPlugin)
                     ←→   OrcaPrinterAgent         (stub; Orca printer ops)
```

`NetworkAgentFactory` creates agents based on `AppConfig.use_orca_cloud`:
- `true` → `OrcaCloudServiceAgent` (no BBL plugin required)
- `false` → `BBLCloudServiceAgent` (requires `bambu_networking.so`)

Multiple printer agents can be registered and selected at runtime via
`NetworkAgentFactory::create_printer_agent_by_id("bbl" | "orca", ...)`.

### BBLNetworkPlugin Singleton

`BBLNetworkPlugin` is the `dlopen` manager for `bambu_networking.so`:
- Singleton: `BBLNetworkPlugin::instance()`
- `is_loaded()` / `has_agent()` / `create_agent(log_dir)`
- All function pointers from the .so are accessed through this singleton
- Both `BBLCloudServiceAgent` and `BBLPrinterAgent` delegate every call through it

### OrcaCloudServiceAgent — Native OAuth PKCE Flow

`OrcaCloudServiceAgent` implements full **OAuth 2.0 PKCE** without the .so:

```
Loopback port: 41172   (override via ORCA_LOOPBACK_PORT env var)
Redirect path: /callback
Token endpoint: <auth_base_url>/auth/v1/token
Logout endpoint: <auth_base_url>/auth/v1/logout
Refresh: GET <auth_base_url>/auth/v1/token?grant_type=refresh_token
```

Session state:
```cpp
struct SessionInfo {
    std::string access_token, refresh_token;
    std::string user_id, user_name, user_nickname, user_avatar;
    std::chrono::system_clock::time_point expires_at;
    bool logged_in;
};
```

Token persistence: `wxSecretStore` (OS keychain) with AES-256-GCM encrypted file fallback.  
Token refresh: `ensure_token_fresh(reason)` + `refresh_if_expiring(skew, reason)`.  
JWT expiry is decoded from the token payload (no trusted clock needed).

### Preset Sync Protocol

Cloud preset sync uses cursor-based pagination:

```
GET  /sync/v1/pull?cursor=<token>
  → { next_cursor, upserts: [{id, name, content, updated_at}], deletes: [id] }

PUT  /sync/v1/push
  body: { id, name, content, original_updated_at }
  → { success, new_updated_at, server_version, server_deleted, error_message }
```

HTTP 410 from `sync_pull` means cursor is stale → trigger full re-sync.

### Full `PrintParams` Struct (current)

```cpp
struct PrintParams {
    std::string dev_id, task_name, project_name, preset_name;
    std::string filename, config_filename;
    int plate_index;
    std::string ftp_folder, ftp_file, ftp_file_md5;
    std::string nozzle_mapping;       // NEW vs PrintParams_Legacy
    std::string ams_mapping, ams_mapping2, ams_mapping_info;
    std::string nozzles_info;         // NEW
    std::string connection_type, comments;
    int origin_profile_id, stl_design_id;
    std::string origin_model_id, print_type, dst_file;
    std::string dev_name, dev_ip;
    bool use_ssl_for_ftp, use_ssl_for_mqtt;
    std::string username, password;
    bool task_bed_leveling, task_flow_cali, task_vibration_cali;
    bool task_layer_inspect, task_record_timelapse, task_use_ams;
    std::string task_bed_type, extra_options;
    int auto_bed_leveling{0};         // NEW (0=default, 1=force, -1=skip)
    int auto_flow_cali{0};            // NEW
    int auto_offset_cali{0};          // NEW
    int extruder_cali_manual_mode{-1}; // NEW (-1=auto)
    bool task_ext_change_assist;      // NEW
    bool try_emmc_print;              // NEW
};
```

`PrintParams_Legacy` is the older version without the `nozzle_mapping`, `ams_mapping2`,
`nozzles_info`, and the `auto_*` calibration fields.

### FilamentSyncMode

```cpp
enum class FilamentSyncMode {
    none         = 0,  // not supported
    subscription = 1,  // real-time MQTT push (BBL mode)
    pull         = 2   // on-demand REST API (future Orca mode)
};
```

`IPrinterAgent::get_filament_sync_mode()` returns which mode the agent uses.  
`IPrinterAgent::fetch_filament_info(dev_id)` is only called when mode is `pull`.

### Token Sharing Pattern

`IPrinterAgent::set_cloud_agent(shared_ptr<ICloudServiceAgent>)` injects the cloud
agent into the printer agent for token access. BBLPrinterAgent ignores this (the .so
manages tokens internally). `OrcaPrinterAgent` uses it to get `get_access_token()` for
cloud-relay MQTT operations.

### Key New Files in This Fork (not in BambuStudio)

| File | Purpose |
|------|---------|
| `src/slic3r/Utils/ICloudServiceAgent.hpp` | Cloud/auth interface |
| `src/slic3r/Utils/IPrinterAgent.hpp` | Printer ops interface |
| `src/slic3r/Utils/BBLNetworkPlugin.hpp/.cpp` | dlopen singleton for .so |
| `src/slic3r/Utils/BBLCloudServiceAgent.hpp/.cpp` | .so-backed cloud impl |
| `src/slic3r/Utils/BBLPrinterAgent.hpp/.cpp` | .so-backed printer impl |
| `src/slic3r/Utils/OrcaCloudServiceAgent.hpp/.cpp` | Native OAuth2 PKCE impl |
| `src/slic3r/Utils/OrcaPrinterAgent.hpp/.cpp` | Stub Orca printer impl |
| `src/slic3r/Utils/NetworkAgentFactory.hpp/.cpp` | Factory + agent registry |

### Relevance to BambuStudio Proxy Implementation

When implementing the local REST/MQTT proxy in BambuStudio (see plan.md):
1. **Adopt the `ICloudServiceAgent` / `IPrinterAgent` split** — cleaner than patching `NetworkAgent` directly
2. **`OrcaCloudServiceAgent` is a reference** for doing OAuth without the .so (useful if .so is not available)
3. **`BBLNetworkPlugin` singleton pattern** — the correct way to gate all .so calls
4. **`NetworkAgentFactory` registry** — lets the proxy register a `ProxyPrinterAgent` alongside `BBLPrinterAgent`
5. **`FilamentSyncMode::pull`** — the pull mode already has a hook for non-MQTT filament fetching
