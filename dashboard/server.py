import asyncio
from contextlib import asynccontextmanager
import json
import math
import os
from dotenv import load_dotenv
load_dotenv()
import ssl
import threading
import time
from typing import Any, Dict, Optional, Set

from fastapi import FastAPI, WebSocket, WebSocketDisconnect
from fastapi.responses import HTMLResponse
import paho.mqtt.client as mqtt
import serial
import serial.tools.list_ports
import uvicorn

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
INDEX_PATH = os.path.join(BASE_DIR, "index.html")

MQTT_HOST = "broker.emqx.io"
MQTT_PORT = 8883
MQTT_USER = os.getenv("MQTT_USER", "")
MQTT_PASS = os.getenv("MQTT_PASS", "")
TOPIC_STATUS = "wavescope_jm_2026/gateway/status"
TOPIC_DATA = "wavescope_jm_2026/node1/data"

state: Dict[str, Any] = {
    "mqtt_connected": False,
    "gateway_status": "offline",
    "probe_connected": False,
    "probe_port": None,
    "telemetry": None,
    "telemetry_history": [],
    "rf_devices": {},
}

clients: Set[WebSocket] = set()
main_loop: Optional[asyncio.AbstractEventLoop] = None


def estimate_distance(rssi: int, tx_power: int = -59) -> float:
    if tx_power == -127 or tx_power == 0:
        tx_power = -59
    ratio = (tx_power - rssi) / (10.0 * 2.4)
    return round(max(0.1, min(99.9, math.pow(10, ratio))), 1)


async def broadcast(payload: Dict[str, Any]):
    if not clients:
        return
    msg = json.dumps(payload)
    dead = []
    for ws in list(clients):
        try:
            await ws.send_text(msg)
        except Exception:
            dead.append(ws)
    for ws in dead:
        clients.discard(ws)


def push_update(payload: Dict[str, Any]):
    if main_loop and main_loop.is_running():
        asyncio.run_coroutine_threadsafe(broadcast(payload), main_loop)


def on_mqtt_connect(client, userdata, flags, rc):
    if rc == 0:
        state["mqtt_connected"] = True
        client.subscribe("wavescope_jm_2026/#")
        print("[MQTT] Connected to broker.emqx.io:8883 (TLS)")
    else:
        state["mqtt_connected"] = False
        print(f"[MQTT] Connection failed with code {rc}")
    push_update({"type": "status", "state": get_public_state()})


def on_mqtt_disconnect(client, userdata, rc):
    state["mqtt_connected"] = False
    print("[MQTT] Disconnected from broker")
    push_update({"type": "status", "state": get_public_state()})


def on_mqtt_message(client, userdata, msg):
    topic = msg.topic
    payload_str = msg.payload.decode("utf-8", errors="ignore").strip()
    if topic == TOPIC_STATUS:
        state["gateway_status"] = payload_str
        push_update({"type": "status", "state": get_public_state()})
    elif topic == TOPIC_DATA:
        try:
            data = json.loads(payload_str)
            data["ts"] = time.strftime("%H:%M:%S")
            state["telemetry"] = data
            state["gateway_status"] = "online"
            state["telemetry_history"].append(data)
            if len(state["telemetry_history"]) > 30:
                state["telemetry_history"].pop(0)
            push_update({"type": "telemetry", "data": data, "state": get_public_state()})
        except json.JSONDecodeError:
            pass


def start_mqtt():
    cid = f"wavescope-dash-{int(time.time())}"
    if hasattr(mqtt, "CallbackAPIVersion"):
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION1, client_id=cid)
    else:
        client = mqtt.Client(client_id=cid)

    client.tls_set(cert_reqs=ssl.CERT_REQUIRED)
    client.username_pw_set(MQTT_USER, MQTT_PASS)
    client.on_connect = on_mqtt_connect
    client.on_disconnect = on_mqtt_disconnect
    client.on_message = on_mqtt_message

    while True:
        try:
            client.connect(MQTT_HOST, MQTT_PORT, keepalive=30)
            client.loop_forever()
        except Exception as exc:
            state["mqtt_connected"] = False
            push_update({"type": "status", "state": get_public_state()})
            print(f"[MQTT] Retrying in 3s ({exc})...")
            time.sleep(3)


def serial_worker():
    while True:
        probe_port = None
        for p in serial.tools.list_ports.comports():
            desc = (p.description or "").upper()
            if any(k in desc for k in ("CP210", "CH340", "CH910", "UART", "USB SERIAL")):
                try:
                    ser = serial.Serial(p.device, 921600, timeout=1.2)
                    deadline = time.time() + 2.5
                    while time.time() < deadline:
                        line = ser.readline().decode("utf-8", errors="ignore").strip()
                        if "WAVESCOPE_PROBE" in line or ('"t":"W"' in line) or ('"t":"B"' in line):
                            probe_port = p.device
                            break
                    if probe_port:
                        break
                    ser.close()
                except Exception:
                    pass

        if not probe_port:
            time.sleep(2.5)
            continue

        state["probe_connected"] = True
        state["probe_port"] = probe_port
        print(f"[PROBE] Connected to RF Sniffer on {probe_port}")
        push_update({"type": "status", "state": get_public_state()})

        try:
            while True:
                raw = ser.readline().decode("utf-8", errors="ignore").strip()
                if not raw or not raw.startswith("{"):
                    continue
                try:
                    pkt = json.loads(raw)
                except json.JSONDecodeError:
                    continue

                ptype = pkt.get("t")
                if ptype in ("W", "B"):
                    mac = pkt.get("mac", "00:00:00:00:00:00")
                    rssi = int(pkt.get("rssi", -90))
                    txp = int(pkt.get("txp", -127))
                    existing = state["rf_devices"].get(mac, {})
                    name = pkt.get("ssid") or pkt.get("name") or existing.get("name") or "(Hidden / Unnamed)"
                    dev = {
                        "mac": mac,
                        "proto": "Wi-Fi" if ptype == "W" else "BLE",
                        "name": name,
                        "ch": pkt.get("ch", "-"),
                        "rssi": rssi,
                        "dist": estimate_distance(rssi, txp),
                        "count": existing.get("count", 0) + 1,
                        "last_seen": time.strftime("%H:%M:%S"),
                    }
                    state["rf_devices"][mac] = dev
                    if len(state["rf_devices"]) > 150:
                        oldest_mac = next(iter(state["rf_devices"]))
                        del state["rf_devices"][oldest_mac]
                    push_update({"type": "rf", "device": dev})
        except Exception as exc:
            print(f"[PROBE] Disconnected ({exc})")
        finally:
            try:
                ser.close()
            except Exception:
                pass
            state["probe_connected"] = False
            state["probe_port"] = None
            push_update({"type": "status", "state": get_public_state()})
            time.sleep(2)


def get_public_state() -> Dict[str, Any]:
    return {
        "mqtt_connected": state["mqtt_connected"],
        "gateway_status": state["gateway_status"],
        "probe_connected": state["probe_connected"],
        "probe_port": state["probe_port"],
        "telemetry": state["telemetry"],
        "telemetry_history": state["telemetry_history"],
        "rf_devices": list(state["rf_devices"].values()),
    }


@asynccontextmanager
async def lifespan(app: FastAPI):
    global main_loop
    main_loop = asyncio.get_running_loop()
    threading.Thread(target=start_mqtt, daemon=True).start()
    threading.Thread(target=serial_worker, daemon=True).start()
    yield


app = FastAPI(lifespan=lifespan)


@app.get("/", response_class=HTMLResponse)
async def serve_index():
    with open(INDEX_PATH, "r", encoding="utf-8") as f:
        return f.read()


@app.get("/api/state")
async def api_state():
    return get_public_state()


@app.websocket("/ws")
async def websocket_endpoint(ws: WebSocket):
    await ws.accept()
    clients.add(ws)
    await ws.send_text(json.dumps({"type": "init", "state": get_public_state()}))
    try:
        while True:
            await ws.receive_text()
    except WebSocketDisconnect:
        clients.discard(ws)


if __name__ == "__main__":
    print("Starting WaveScope Hybrid Dashboard at http://127.0.0.1:8000 ...")
    uvicorn.run(app, host="127.0.0.1", port=8000, log_level="warning")