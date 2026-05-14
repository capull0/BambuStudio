# BambuStudio Local API Proxy

Headless BambuStudio as an **authenticated local middleware** for Bambu Lab printers.

## Overview

BambuStudio runs on a server (Proxmox LXC, Docker, any Linux box) and authenticates
with Bambu Lab Cloud using the official `bambu_networking.so` plugin. It exposes:

| Service | Port | Protocol | Description |
|---------|------|----------|-------------|
| REST API | 13618 | HTTP | List printers, status, commands, print start |
| MQTT Broker | 8884 | MQTT 3.1.1 | Native Bambu protocol for full slicer/device compat |

Other slicers (OrcaSlicer, PrusaSlicer), hardware (Panda Touch), and home automation
(Home Assistant) connect to the **local MQTT broker** — not Bambu's cloud.

## Legal

- Runs **actual BambuStudio** with the official `bambu_networking.so` → no impersonation
- `bambu_networking.so` is proprietary and **not included** — users provide their own copy
- Source code published under AGPL-3.0 (all changes documented)
- Protocol emulation is legal (Oracle v. Google precedent)

## Quick Start

### Docker

```bash
# 1. Copy bambu_networking.so from your local BambuStudio installation
cp ~/.config/BambuStudio/plugins/bambu_networking.so deploy/

# 2. Build and start
cd deploy
docker compose up -d

# 3. First-time login (opens BambuStudio login flow)
curl http://localhost:13618/login
```

### Proxmox LXC (Ubuntu 22.04)

```bash
# In the LXC container:
git clone https://github.com/bambulab/BambuStudio /opt/bambu-proxy
cd /opt/bambu-proxy

# Build (or copy pre-built binary)
./BuildLinux.sh -isfr

# Run setup
bash deploy/setup-lxc.sh

# Copy your bambu_networking.so
scp user@desktop:~/.config/BambuStudio/plugins/bambu_networking.so \
    /opt/bambu-proxy/bin/bambu_networking.so

systemctl start bambu-proxy
```

---

## REST API Reference

Base URL: `http://<host>:13618`

### `GET /api/devices`

List all printers bound to the logged-in account.

**Response 200:**
```json
[
  {
    "dev_id": "01234567890ABCDE",
    "name": "P1S Wohnzimmer",
    "dev_ip": "192.168.1.42",
    "online": true,
    "print_status": "RUNNING"
  }
]
```

---

### `GET /api/status/{dev_id}`

Full printer status.

**Response 200:**
```json
{
  "dev_id": "01234567890ABCDE",
  "name": "P1S Wohnzimmer",
  "dev_ip": "192.168.1.42",
  "online": true,
  "print_status": "RUNNING",
  "print_type": "cloud",
  "subtask_name": "benchy_0.20mm_PLA",
  "mc_percent": 42,
  "mc_left_time": 3600,
  "curr_layer": 84,
  "total_layers": 200,
  "speed_mag": 100,
  "bed_temp": 60.0,
  "bed_temp_target": 60.0,
  "nozzle_temp": 220,
  "nozzle_temp_target": 220,
  "nozzles": [
    { "temp": 220, "temp_target": 220 }
  ],
  "chamber_temp": 35.0,
  "chamber_temp_target": 0.0
}
```

**Response 404:** `{"error": "device not found"}`

---

### `POST /api/command/{dev_id}/{cmd}`

Send a command to the printer.

#### `pause` / `resume` / `stop`

No body required.

```bash
curl -X POST http://localhost:13618/api/command/01234567890ABCDE/pause
curl -X POST http://localhost:13618/api/command/01234567890ABCDE/resume
curl -X POST http://localhost:13618/api/command/01234567890ABCDE/stop
```

#### `temperature`

```bash
curl -X POST http://localhost:13618/api/command/01234567890ABCDE/temperature \
  -H "Content-Type: application/json" \
  -d '{"bed": 60, "nozzle": 220}'
```

#### `gcode`

```bash
curl -X POST http://localhost:13618/api/command/01234567890ABCDE/gcode \
  -H "Content-Type: application/json" \
  -d '{"gcode": "G28\n"}'
```

#### `speed`

Speed levels: `1`=Silence, `2`=Normal, `3`=Rapid, `4`=Rampage

```bash
curl -X POST http://localhost:13618/api/command/01234567890ABCDE/speed \
  -H "Content-Type: application/json" \
  -d '{"level": 3}'
```

**Response:**
```json
{"result": "ok", "rc": 0}
```

---

### `POST /api/print/start`

Start a print job.

**Required fields:** `dev_id`, `filename`

```bash
curl -X POST http://localhost:13618/api/print/start \
  -H "Content-Type: application/json" \
  -d '{
    "dev_id": "01234567890ABCDE",
    "filename": "/path/to/model.3mf",
    "task_name": "My Print",
    "plate_index": 0,
    "connection_type": "cloud",
    "task_bed_leveling": true,
    "task_use_ams": true
  }'
```

**Full `PrintParams` fields:**

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `dev_id` | string | **required** | Printer device ID |
| `filename` | string | **required** | Path to .3mf file |
| `task_name` | string | `"api_print"` | Job name shown in app |
| `project_name` | string | `"api_project"` | Project name |
| `preset_name` | string | `""` | Preset to use |
| `plate_index` | int | `0` | Plate index (0-based) |
| `ftp_folder` | string | `""` | FTP upload folder |
| `ftp_file` | string | `""` | FTP filename |
| `ftp_file_md5` | string | `""` | MD5 checksum |
| `ams_mapping` | string | `""` | AMS slot mapping JSON |
| `ams_mapping2` | string | `""` | Extended AMS mapping |
| `ams_mapping_info` | string | `""` | AMS mapping metadata |
| `nozzle_mapping` | string | `""` | Multi-nozzle mapping |
| `connection_type` | string | `"cloud"` | `"cloud"` or `"lan"` |
| `dev_ip` | string | `""` | Printer IP (LAN mode) |
| `username` | string | `"bblp"` | MQTT/FTP username |
| `password` | string | `""` | Access code (LAN mode) |
| `use_ssl_for_ftp` | bool | `true` | TLS for FTP |
| `use_ssl_for_mqtt` | bool | `true` | TLS for MQTT |
| `task_bed_leveling` | bool | `true` | Auto bed leveling |
| `task_flow_cali` | bool | `false` | Flow calibration |
| `task_vibration_cali` | bool | `false` | Vibration calibration |
| `task_layer_inspect` | bool | `false` | AI layer inspection |
| `task_record_timelapse` | bool | `false` | Record timelapse |
| `task_use_ams` | bool | `false` | Use AMS |
| `task_bed_type` | string | `""` | Bed type code |
| `auto_bed_leveling` | int | `0` | 0=default, 1=force, -1=skip |
| `auto_flow_cali` | int | `0` | 0=default, 1=force, -1=skip |
| `auto_offset_cali` | int | `0` | 0=default, 1=force, -1=skip |
| `task_ext_change_assist` | bool | `false` | Filament change assist |
| `try_emmc_print` | bool | `false` | Print from eMMC |

---

## MQTT API Reference

Connect to `mqtt://<host>:8884` with any MQTT client. No authentication required
(the proxy authenticates with Bambu Cloud internally).

### Topics

| Topic | Direction | Description |
|-------|-----------|-------------|
| `device/{dev_id}/report` | Broker → Client | Real-time printer status JSON (same format as Bambu Cloud MQTT) |
| `device/{dev_id}/request` | Client → Broker | Commands to printer (same JSON as Bambu Cloud MQTT) |

### Subscribe to printer status

```python
import paho.mqtt.client as mqtt

def on_message(client, userdata, msg):
    print(f"{msg.topic}: {msg.payload.decode()}")

client = mqtt.Client()
client.connect("192.168.1.100", 8884)
client.subscribe("device/01234567890ABCDE/report")
client.loop_forever()
```

### Send a command

```python
import json, paho.mqtt.client as mqtt

client = mqtt.Client()
client.connect("192.168.1.100", 8884)

# Pause print
cmd = {"print": {"command": "pause", "sequence_id": "1"}}
client.publish("device/01234567890ABCDE/request", json.dumps(cmd))
```

### Panda Touch configuration

In the Panda Touch network settings, set:
- **MQTT Host:** `<proxy-ip>`
- **MQTT Port:** `8884`
- **Username:** any (e.g., `panda`)
- **Password:** any (e.g., `panda`)

### OrcaSlicer / PrusaSlicer configuration

Add the printer with:
- **Connection:** LAN
- **IP:** `<proxy-ip>`
- **MQTT Port:** `8884`
- **Access Code:** any (proxy ignores auth)

### Home Assistant Bambu Lab integration

In `configuration.yaml`:
```yaml
bambu_lab:
  host: <proxy-ip>
  serial: <dev_id>
  access_code: proxy
  mqtt_port: 8884
```

---

## Architecture

```
┌─────────────────────────────────────────────────────┐
│  BambuStudio (headless, port 13618 + 8884)          │
│                                                      │
│  ┌─────────────┐    ┌──────────────────────────┐    │
│  │  HttpServer  │    │    LocalMqttBroker        │    │
│  │  :13618      │    │    :8884                  │    │
│  │  REST API    │    │    MQTT 3.1.1             │    │
│  └──────┬──────┘    └────────────┬─────────────┘    │
│         │                        │                   │
│         └──────┬─────────────────┘                   │
│                ▼                                      │
│    wxGetApp().CallAfter() [main thread]              │
│                │                                      │
│    ┌───────────▼──────────┐                          │
│    │  DeviceManager       │   ◄─── MQTT callbacks    │
│    │  MachineObject       │   ────► parse_json()     │
│    │  command_*()         │                          │
│    │  publish_json()      │                          │
│    └───────────┬──────────┘                          │
│                │                                      │
│    ┌───────────▼──────────┐                          │
│    │  NetworkAgent        │                          │
│    │  bambu_networking.so │ ◄── proprietary plugin  │
│    └───────────┬──────────┘                          │
└────────────────│────────────────────────────────────┘
                 │  TLS MQTT :8883 / REST HTTPS
                 ▼
         Bambu Lab Cloud  /  Printer (LAN)
```

## Building

```bash
# Linux (Ubuntu 22.04)
sudo ./BuildLinux.sh -ur    # install deps once
./BuildLinux.sh -isfr       # build + AppImage

# macOS (arm64)
./BuildMac.sh -x -a arm64

# The bambu_networking.so is loaded at runtime from:
# ~/.config/BambuStudio/plugins/bambu_networking.so
```
