#!/usr/bin/env python3
"""
BambuStudio Local API Proxy — Test Suite
=========================================
Tests the REST API (port 13618) and MQTT broker (port 8884) exposed by the
running BambuStudio instance.

Based on communication patterns from the Bambu-Lab-Cloud-API project
(https://github.com/coelacant1/Bambu-Lab-Cloud-API).

Usage
-----
    # Install dependencies
    pip install requests paho-mqtt

    # Run all tests (auto-discovers printer serial from /api/devices)
    python3 test_local_api.py

    # Specify device explicitly
    python3 test_local_api.py --serial 01P00A123456789

    # Only run REST or MQTT tests
    python3 test_local_api.py --only rest
    python3 test_local_api.py --only mqtt

    # Watch MQTT status stream for N seconds
    python3 test_local_api.py --watch 30

    # Dry-run: skip commands that would change printer state
    python3 test_local_api.py --safe
"""

import argparse
import json
import sys
import threading
import time
from dataclasses import dataclass, field
from typing import Optional

try:
    import requests
except ImportError:
    sys.exit("Missing dependency: pip install requests")

try:
    import paho.mqtt.client as mqtt
    from paho.mqtt.enums import CallbackAPIVersion
    _PAHO_V2 = True
except ImportError:
    try:
        import paho.mqtt.client as mqtt
        _PAHO_V2 = False
    except ImportError:
        sys.exit("Missing dependency: pip install paho-mqtt")

# ---------------------------------------------------------------------------
# Configuration
# ---------------------------------------------------------------------------

REST_HOST = "127.0.0.1"
REST_PORT = 13618
MQTT_HOST = "127.0.0.1"
MQTT_PORT = 8884
REST_BASE = f"http://{REST_HOST}:{REST_PORT}"

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------

PASS = "\033[32m✓\033[0m"
FAIL = "\033[31m✗\033[0m"
INFO = "\033[34mℹ\033[0m"
WARN = "\033[33m⚠\033[0m"


@dataclass
class TestResult:
    name: str
    passed: bool
    detail: str = ""


results: list[TestResult] = []


def report(name: str, passed: bool, detail: str = "") -> TestResult:
    r = TestResult(name, passed, detail)
    results.append(r)
    icon = PASS if passed else FAIL
    line = f"  {icon} {name}"
    if detail:
        line += f"  — {detail}"
    print(line)
    return r


def section(title: str):
    print(f"\n\033[1m{title}\033[0m")
    print("─" * (len(title) + 2))


# ---------------------------------------------------------------------------
# REST API tests
# ---------------------------------------------------------------------------

def test_rest(serial: Optional[str], safe: bool) -> Optional[str]:
    """
    Runs all REST API tests.  Returns discovered/confirmed device serial.
    """
    section("REST API  (port 13618)")

    # ── GET /api/devices ────────────────────────────────────────────────────
    discovered_serial: Optional[str] = None
    try:
        r = requests.get(f"{REST_BASE}/api/devices", timeout=5)
        ok = r.status_code == 200
        body = r.json() if ok else {}
        devices = body.get("devices", [])
        detail = f"HTTP {r.status_code}"
        if ok and devices:
            detail += f", {len(devices)} device(s) found"
            discovered_serial = devices[0].get("dev_id") or devices[0].get("serial")
        elif ok:
            detail += ", no devices (not logged in?)"
        report("GET /api/devices", ok, detail)
        if ok and devices:
            for d in devices:
                print(f"     {INFO} {d}")
    except requests.exceptions.ConnectionError:
        report("GET /api/devices", False,
               f"Connection refused — is BambuStudio running on port {REST_PORT}?")
        return None

    # Use explicitly supplied serial, fall back to discovered one
    dev_id = serial or discovered_serial
    if not dev_id:
        print(f"  {WARN} No device serial available — skipping device-specific tests")
        return None

    # ── GET /api/status/{dev_id} ─────────────────────────────────────────────
    try:
        r = requests.get(f"{REST_BASE}/api/status/{dev_id}", timeout=5)
        ok = r.status_code == 200
        if ok:
            s = r.json()
            temps = (f"bed={s.get('bed_temp','?')}°C "
                     f"nozzle={s.get('nozzle_temp','?')}°C")
            detail = f"state={s.get('state','?')}, {temps}"
        else:
            detail = f"HTTP {r.status_code}: {r.text[:80]}"
        report(f"GET /api/status/{dev_id}", ok, detail)
        if ok:
            print(f"     {INFO} Full status:")
            for k, v in sorted(r.json().items()):
                print(f"       {k}: {v}")
    except Exception as e:
        report(f"GET /api/status/{dev_id}", False, str(e))

    if safe:
        print(f"\n  {WARN} --safe flag: skipping command tests (would change printer state)")
        return dev_id

    # ── POST /api/command — speed ─────────────────────────────────────────────
    try:
        r = requests.post(
            f"{REST_BASE}/api/command/{dev_id}/speed",
            json={"level": 2},
            timeout=5,
        )
        ok = r.status_code == 200
        report("POST /api/command/speed (normal)", ok,
               f"HTTP {r.status_code}: {r.text[:60]}")
    except Exception as e:
        report("POST /api/command/speed", False, str(e))

    # ── POST /api/command — speed (invalid) ──────────────────────────────────
    try:
        r = requests.post(
            f"{REST_BASE}/api/command/{dev_id}/speed",
            json={"level": 99},
            timeout=5,
        )
        ok = r.status_code == 400  # must be rejected
        report("POST /api/command/speed (invalid → 400)", ok,
               f"HTTP {r.status_code}: {r.text[:60]}")
    except Exception as e:
        report("POST /api/command/speed (invalid)", False, str(e))

    # ── POST /api/command — gcode ─────────────────────────────────────────────
    try:
        r = requests.post(
            f"{REST_BASE}/api/command/{dev_id}/gcode",
            json={"gcode": "M115"},
            timeout=5,
        )
        ok = r.status_code == 200
        report("POST /api/command/gcode (M115)", ok,
               f"HTTP {r.status_code}: {r.text[:60]}")
    except Exception as e:
        report("POST /api/command/gcode", False, str(e))

    # ── POST /api/command — unknown command ───────────────────────────────────
    try:
        r = requests.post(
            f"{REST_BASE}/api/command/{dev_id}/nonexistent",
            json={},
            timeout=5,
        )
        ok = r.status_code == 400
        report("POST /api/command/nonexistent (→ 400)", ok,
               f"HTTP {r.status_code}: {r.text[:60]}")
    except Exception as e:
        report("POST /api/command/nonexistent", False, str(e))

    return dev_id


# ---------------------------------------------------------------------------
# MQTT broker tests
# ---------------------------------------------------------------------------

@dataclass
class MqttState:
    connected: bool = False
    connack_rc: int = -1
    messages_received: list[dict] = field(default_factory=list)
    suback_received: bool = False
    error: Optional[str] = None
    _lock: threading.Lock = field(default_factory=threading.Lock)


def _build_client(state: MqttState) -> mqtt.Client:
    if _PAHO_V2:
        client = mqtt.Client(CallbackAPIVersion.VERSION2,
                             client_id="bambu-proxy-test")
    else:
        client = mqtt.Client(client_id="bambu-proxy-test")

    def on_connect(c, userdata, flags, rc, *args):
        with state._lock:
            state.connected = (rc == 0)
            state.connack_rc = rc

    def on_subscribe(c, userdata, mid, granted_qos, *args):
        with state._lock:
            state.suback_received = True

    def on_message(c, userdata, msg):
        try:
            payload = json.loads(msg.payload.decode())
        except Exception:
            payload = {"raw": msg.payload.decode(errors="replace")}
        with state._lock:
            state.messages_received.append({"topic": msg.topic, "payload": payload})

    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    return client


def test_mqtt(serial: Optional[str], watch_secs: int = 0) -> None:
    section("MQTT Broker  (port 8884)")

    state = MqttState()
    client = _build_client(state)

    # ── Connect ───────────────────────────────────────────────────────────────
    try:
        client.connect(MQTT_HOST, MQTT_PORT, keepalive=60)
        client.loop_start()
    except Exception as e:
        report("TCP connect to broker", False,
               f"Connection refused — is BambuStudio running? ({e})")
        return

    deadline = time.time() + 5
    while time.time() < deadline and not state.connected:
        time.sleep(0.1)

    report("MQTT CONNECT → CONNACK",
           state.connected,
           f"rc={state.connack_rc} ({'ok' if state.connack_rc == 0 else 'refused'})")

    if not state.connected:
        client.loop_stop()
        return

    # ── Subscribe to status topic ─────────────────────────────────────────────
    report_topic = f"device/{serial}/report" if serial else "device/+/report"
    client.subscribe(report_topic, qos=0)

    deadline = time.time() + 3
    while time.time() < deadline and not state.suback_received:
        time.sleep(0.1)

    report(f"SUBSCRIBE {report_topic}", state.suback_received)

    # ── Publish a push_all status request to device ───────────────────────────
    if serial:
        request_topic = f"device/{serial}/request"
        push_all_cmd = json.dumps({
            "pushing": {"sequence_id": "0", "command": "pushall"}
        })
        try:
            client.publish(request_topic, push_all_cmd, qos=0)
            report(f"PUBLISH {request_topic} (pushall)", True)
        except Exception as e:
            report(f"PUBLISH {request_topic}", False, str(e))

        # Wait for a status message ────────────────────────────────────────────
        wait = max(watch_secs, 5)
        print(f"\n  {INFO} Waiting up to {wait}s for status messages on {report_topic} …")
        deadline = time.time() + wait
        while time.time() < deadline:
            with state._lock:
                if state.messages_received:
                    break
            time.sleep(0.2)

        with state._lock:
            count = len(state.messages_received)

        report("Received ≥1 status message from printer",
               count > 0,
               f"{count} message(s) received")

        if count > 0:
            with state._lock:
                for i, m in enumerate(state.messages_received):
                    print(f"\n  {INFO} Message {i+1} on '{m['topic']}':")
                    payload_str = json.dumps(m["payload"], indent=4)
                    for line in payload_str.splitlines()[:40]:
                        print(f"     {line}")
                    if len(payload_str.splitlines()) > 40:
                        print(f"     … (truncated)")

    else:
        print(f"  {WARN} No serial known — skipping MQTT publish test")
        if watch_secs > 0:
            print(f"  {INFO} Watching for {watch_secs}s …")
            time.sleep(watch_secs)
            with state._lock:
                count = len(state.messages_received)
            report("Received ≥1 status message (passive watch)", count > 0,
                   f"{count} message(s)")

    client.loop_stop()
    client.disconnect()


# ---------------------------------------------------------------------------
# Watch-only mode (live MQTT stream)
# ---------------------------------------------------------------------------

def watch_mqtt(serial: Optional[str], secs: int) -> None:
    section(f"MQTT Live Watch  ({secs}s, port 8884)")

    state = MqttState()
    client = _build_client(state)

    try:
        client.connect(MQTT_HOST, MQTT_PORT, keepalive=60)
    except Exception as e:
        print(f"  {FAIL} Cannot connect: {e}")
        return

    topic = f"device/{serial}/report" if serial else "device/+/report"
    client.subscribe(topic, qos=0)
    client.loop_start()

    print(f"  {INFO} Subscribed to {topic} — press Ctrl+C to stop early\n")
    seen = 0
    try:
        deadline = time.time() + secs
        while time.time() < deadline:
            with state._lock:
                while len(state.messages_received) > seen:
                    m = state.messages_received[seen]
                    seen += 1
                    ts = time.strftime("%H:%M:%S")
                    print(f"  [{ts}] {m['topic']}")
                    # Pretty-print top-level keys (skip verbose nested objects)
                    p = m["payload"]
                    if isinstance(p, dict):
                        for k, v in p.items():
                            if isinstance(v, dict):
                                print(f"    {k}: {{ {', '.join(f'{kk}={vv}' for kk, vv in list(v.items())[:4])} }}")
                            else:
                                print(f"    {k}: {v}")
                    print()
            time.sleep(0.1)
    except KeyboardInterrupt:
        print("\n  (stopped by user)")

    client.loop_stop()
    client.disconnect()
    print(f"  {INFO} Total messages received: {seen}")


# ---------------------------------------------------------------------------
# Summary
# ---------------------------------------------------------------------------

def print_summary():
    section("Summary")
    passed = sum(1 for r in results if r.passed)
    total = len(results)
    failed = [r for r in results if not r.passed]
    print(f"  {passed}/{total} tests passed")
    if failed:
        print(f"\n  Failed:")
        for r in failed:
            print(f"  {FAIL} {r.name}: {r.detail}")
    print()
    return len(failed) == 0


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description="BambuStudio Local API Proxy — Test Suite")
    parser.add_argument("--serial", "-s", default=None,
                        help="Printer serial number (auto-discovered if omitted)")
    parser.add_argument("--only", choices=["rest", "mqtt"], default=None,
                        help="Run only REST or only MQTT tests")
    parser.add_argument("--watch", type=int, default=0, metavar="SECS",
                        help="Watch MQTT live stream for SECS seconds")
    parser.add_argument("--safe", action="store_true",
                        help="Skip commands that would change printer state")
    args = parser.parse_args()

    print("\n\033[1mBambuStudio Local API Proxy — Test Suite\033[0m")
    print(f"REST  http://{REST_HOST}:{REST_PORT}")
    print(f"MQTT  mqtt://{MQTT_HOST}:{MQTT_PORT}")

    serial = args.serial

    if args.watch and args.only != "rest":
        watch_mqtt(serial, args.watch)
        return

    if args.only != "mqtt":
        discovered = test_rest(serial, args.safe)
        serial = serial or discovered

    if args.only != "rest":
        test_mqtt(serial, watch_secs=args.watch)

    all_passed = print_summary()
    sys.exit(0 if all_passed else 1)


if __name__ == "__main__":
    main()
