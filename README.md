# WaveScope Hybrid
## 3-Node ESP32 Environmental and 2.4 GHz Wireless Activity Monitor

**CodeAlpha IoT Internship — Task 3**

WaveScope Hybrid combines environmental monitoring, local alerting, passive Wi-Fi and BLE activity monitoring, and a live web dashboard.

The system uses three ESP32 DevKit V1 boards, each assigned a separate role:

- **Board A:** Temperature and humidity monitoring.
- **Board B:** ESP-NOW gateway, OLED display, local alerts, and MQTT communication.
- **Board C:** Passive Wi-Fi and BLE monitoring with USB serial output.

The three-node architecture separates environmental telemetry from wireless activity monitoring.

---

## 1. System Architecture

```text
BOARD A — ENVIRONMENTAL SENSOR
ESP32 + DHT11
Temperature / Humidity
        |
        | ESP-NOW
        | Wi-Fi Channel 6
        v
BOARD B — GATEWAY
ESP32 + OLED + LED + Buzzer
        |
        | MQTT over TLS :8883
        v
EMQX MQTT BROKER
        |
        v
PYTHON BACKEND
FastAPI + MQTT + PySerial
        |
        +------ WebSocket /ws
        +------ HTTP /api/state
        |
        v
LIVE WEB DASHBOARD
index.html


BOARD C — WIRELESS ACTIVITY PROBE
ESP32 + Potentiometer + 5-LED Bar
Wi-Fi Promiscuous Capture + BLE Scan
        |
        | USB Serial JSON
        | 921600 baud
        v
PYTHON BACKEND
```

## 2. Hardware Components

| Component | Quantity | Function |
|---|---:|---|
| ESP32 DevKit V1 | 3 | Distributed processing |
| DHT11 sensor module | 1 | Temperature and humidity |
| SSD1306 OLED 128×64 | 1 | Gateway display |
| Active buzzer | 1 | Audible alert |
| Alert LED | 1 | Gateway visual alert |
| B10K potentiometer | 1 | RF signal threshold adjustment |
| LEDs | 5 | RF activity indication |
| Current-limiting resistors | 5 | LED protection |
| Breadboards and jumper wires | As needed | Circuit connections |
| USB data cables | 3 | Power and serial communication |

Component ratings and physical wiring should be checked against the actual assembled hardware.

## 3. GPIO Pin Assignment

### Board A — Environmental Sensor

| ESP32 Pin | Function | Component |
|---|---|---|
| GPIO 4 | Digital input | DHT11 DATA |

### Board B — Gateway

| ESP32 Pin | Function | Component |
|---|---|---|
| GPIO 21 | I2C SDA | OLED SDA |
| GPIO 22 | I2C SCL | OLED SCL |
| GPIO 25 | Digital output | Buzzer |
| GPIO 27 | Digital output | Alert LED |

OLED I2C address: `0x3C`.

### Board C — Wireless Activity Probe

| ESP32 Pin | Function | Component |
|---|---|---|
| GPIO 34 | ADC input | B10K potentiometer |
| GPIO 25 | Digital output | LED 1 |
| GPIO 26 | Digital output | LED 2 |
| GPIO 27 | Digital output | LED 3 |
| GPIO 32 | Digital output | LED 4 |
| GPIO 33 | Digital output | LED 5 |

GPIO 34 is used as an analog input for the signal threshold adjustment.

See `docs/circuit_diagram.svg` for the circuit diagram.

## 4. Repository Structure

```text
wavescope-hybrid/
│
├── README.md
├── .gitignore
├── .env.example
├── requirements.txt
│
├── firmware/
│   ├── Board_A_Sensor/
│   │   └── Board_A_Sensor.ino
│   │
│   ├── Board_B_Gateway/
│   │   ├── Board_B_Gateway.ino
│   │   └── secrets.h.example
│   │
│   ├── Board_C_Probe/
│   │   └── Board_C_Probe.ino
│   │
│   └── libraries/
│       ├── Adafruit_BusIO/
│       ├── Adafruit_GFX_Library/
│       ├── Adafruit_SSD1306/
│       ├── Adafruit_Unified_Sensor/
│       ├── DHT_sensor_library/
│       ├── NimBLE-Arduino/
│       └── PubSubClient/
│
├── dashboard/
│   ├── server.py
│   └── index.html
│
├── docs/
│   └── circuit_diagram.svg
│
└── outputs/
    └── Demonstration photos and videos
```

## 5. Firmware Overview

### Board A — Environmental Sensor

- Reads temperature and humidity using the DHT11.
- Packages measurements into a 14-byte packed telemetry structure.
- Transmits data to Board B using ESP-NOW.
- Uses a fixed Wi-Fi channel compatible with the gateway.
- Uses deep sleep between measurement cycles.

The approximate reporting cycle is 17 seconds, including the sleep and sensor stabilization periods.

### Board B — Gateway

- Receives ESP-NOW telemetry.
- Records incoming packet RSSI.
- Displays temperature, humidity, and link information on the OLED.
- Activates the local LED and buzzer when alert conditions are met.
- Publishes sensor data and gateway status through MQTT.

Alert thresholds:

- Temperature greater than 30°C.
- Humidity greater than 70%.

### Board C — Wireless Activity Probe

- Uses Wi-Fi promiscuous capture for passive wireless activity monitoring.
- Monitors Wi-Fi channels 1–13.
- Performs passive BLE scanning.
- Uses the potentiometer to adjust the signal threshold.
- Uses a five-LED bar for activity indication.
- Sends JSON-formatted records through USB serial at 921600 baud.

## 6. Communication Protocols

| Protocol | Purpose |
|---|---|
| ESP-NOW | Board A to Board B sensor telemetry |
| MQTT over TLS | Board B to EMQX broker |
| USB Serial | Board C to Python backend |
| WebSocket | Live backend-to-dashboard updates |
| HTTP | Dashboard state retrieval |

**Channel compatibility:** Board A and Board B must use compatible Wi-Fi channels for ESP-NOW communication. The gateway's connected Wi-Fi channel should be taken into account when configuring Board A.

## 7. Software Setup and Installation

### Requirements

- Python 3
- Arduino IDE
- ESP32 Arduino board support
- Required Arduino libraries:
  - DHT sensor library
  - Adafruit Unified Sensor
  - Adafruit BusIO
  - Adafruit GFX
  - Adafruit SSD1306
  - PubSubClient
  - NimBLE-Arduino

Library source directories are included under `firmware/libraries/`.

### Step 1 — Configure the Gateway

Copy:

`firmware/Board_B_Gateway/secrets.h.example`

to:

`firmware/Board_B_Gateway/secrets.h`

Edit the private header with your own Wi-Fi and MQTT credentials.

Never commit `secrets.h`.

### Step 2 — Configure the Sensor Node

1. Flash Board B first.
2. Open the Serial Monitor at 115200 baud.
3. Record the gateway MAC address and connected Wi-Fi channel.
4. Configure the gateway MAC address and matching channel in Board A's firmware.
5. Flash Board A.

### Step 3 — Configure the RF Probe

Flash Board C using its sketch:

`firmware/Board_C_Probe/Board_C_Probe.ino`

Connect it through a USB data cable.

### Step 4 — Configure the Python Backend

From the repository root, install dependencies:

```bash
python -m pip install -r requirements.txt
```

Copy `.env.example` to `.env`:

```bash
copy .env.example .env
```

Edit `.env` with your own MQTT configuration values.

The backend reads these environment variables:

```ini
MQTT_HOST=broker.emqx.io
MQTT_PORT=8883
MQTT_USER=YOUR_MQTT_USERNAME
MQTT_PASS=YOUR_MQTT_PASSWORD
TOPIC_STATUS=YOUR_STATUS_TOPIC
TOPIC_DATA=YOUR_DATA_TOPIC
```

Keep `.env` private.

### Step 5 — Start the Dashboard

From the repository root, run:

```bash
python dashboard/server.py
```

Open:

`http://127.0.0.1:8000`

Close the Arduino Serial Monitor before running the backend if both applications need to access Board C's COM port.

## 8. Dashboard Features

The dashboard brings together the environmental and wireless monitoring data.

Implemented functionality includes:

- Live temperature and humidity telemetry.
- Gateway connection status.
- Environmental threshold alerts.
- Wi-Fi and BLE device information.
- RSSI display.
- Approximate RSSI-based distance estimation.
- Wireless activity visualization.
- Historical telemetry containing up to 30 samples.
- Retention of up to 150 discovered wireless devices.
- WebSocket updates with HTTP state retrieval.

## 9. Known Limitations and Engineering Notes

**Distance estimation**

RSSI-based distance is an approximation, not a direct distance measurement. The backend uses:

`d = 10^((tx_power - rssi) / (10 × 2.4))`

The implementation uses a fallback transmit-power value of -59 dBm and clamps estimates between 0.1 m and 99.9 m.

Signal reflections, obstructions, antenna orientation, and transmit-power uncertainty affect accuracy.

**Radar visualization**

The displayed bearing is generated from a deterministic FNV-1a hash of the device MAC address. It is a visual separation mechanism, not actual angle-of-arrival or direction-finding information.

**Device retention**

The backend maintains a maximum of 150 wireless device records using FIFO eviction. It does not currently implement an inactivity timeout.

**TLS configuration**

The Python backend requires broker certificate validation using `ssl.CERT_REQUIRED`.

Board B currently uses `net.setInsecure()`. Its MQTT connection is encrypted but does not validate the broker's root certificate.

**MQTT reconnection**

Board B currently uses a blocking MQTT reconnection loop. Broker outages can delay other gateway processing.

**Wireless frame classification**

Board C identifies certain 802.11 Action frames as ESP-NOW-related activity without strict Espressif OUI filtering. Therefore, this classification is indicative rather than definitive.

**Serial concurrency**

Board C writes serial JSON from wireless callbacks without a dedicated mutex. Occasional malformed records may occur; the Python backend discards invalid JSON records.

**Physical verification**

Software startup and dashboard functionality have been tested locally. Full physical integration testing should be performed with all three boards and their connected peripherals before treating the complete system as hardware-validated.

## 10. Testing and Verification

The following software checks have been completed:

- Python syntax compilation.
- Python dependency installation.
- Backend startup.
- Successful MQTT broker connection over TLS.
- Local dashboard access through a web browser.

Hardware-dependent tests should be repeated with the complete assembled system.

## 11. Demonstration Outputs

The `outputs/` directory contains project demonstration photos and videos.

The `docs/` directory contains the circuit diagram.

---

**Project:** WaveScope Hybrid

**Program:** CodeAlpha IoT Internship

**Submission:** Task 3 — IoT Prototype