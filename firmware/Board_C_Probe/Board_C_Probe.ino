#include <Arduino.h>
#include <esp_wifi.h>
#include <NimBLEDevice.h>

#define SQUELCH_PIN 34
const uint8_t BAR_PINS[5] = {25, 26, 27, 32, 33};
const uint32_t RATE_TH[5] = {2, 8, 18, 30, 45};

volatile int squelchDbm = -95;
volatile uint32_t pktWindow = 0;

typedef struct {
  uint16_t frame_ctrl;
  uint16_t duration_id;
  uint8_t addr1[6];
  uint8_t addr2[6];
  uint8_t addr3[6];
  uint16_t seq_ctrl;
} wifi_ieee80211_mac_hdr_t;

void setupProbePanel() {
  for (int i = 0; i < 5; i++) {
    pinMode(BAR_PINS[i], OUTPUT);
    digitalWrite(BAR_PINS[i], HIGH);
  }
  delay(1500);
  for (int i = 0; i < 5; i++) {
    digitalWrite(BAR_PINS[i], LOW);
  }
}

void updateSquelch() {
  long sum = 0;
  for (int i = 0; i < 8; i++) {
    sum += analogRead(SQUELCH_PIN);
  }
  int raw = constrain((int)(sum / 8), 0, 4095);
  squelchDbm = (int)map(raw, 0, 4095, -95, -45);
}

void updateBar(unsigned long now) {
  static unsigned long lastBarMs = 0;
  if (now - lastBarMs < 500) return;

  unsigned long dt = now - lastBarMs;
  lastBarMs = now;

  uint32_t count = __atomic_exchange_n(&pktWindow, 0, __ATOMIC_RELAXED);
  uint32_t rate = (count * 1000UL) / (dt ? dt : 1);

  for (int i = 0; i < 5; i++) {
    digitalWrite(BAR_PINS[i], rate >= RATE_TH[i] ? HIGH : LOW);
  }
}

void wifi_sniffer_cb(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA) return;

  const wifi_promiscuous_pkt_t* pkt = (wifi_promiscuous_pkt_t*)buf;
  const wifi_pkt_rx_ctrl_t& ctrl = pkt->rx_ctrl;
  const uint8_t* payload = pkt->payload;

  if (ctrl.sig_len < 28) return;
  if (ctrl.rssi < squelchDbm) return;

  const wifi_ieee80211_mac_hdr_t* hdr = (wifi_ieee80211_mac_hdr_t*)payload;

  char macStr[18];
  snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X",
           hdr->addr2[0], hdr->addr2[1], hdr->addr2[2],
           hdr->addr2[3], hdr->addr2[4], hdr->addr2[5]);

  char ssid[33] = "";
  int txPower = -127;

  uint8_t frameType = (payload[0] & 0x0C) >> 2;
  uint8_t frameSubType = (payload[0] & 0xF0) >> 4;

  if (frameType == 0 && frameSubType == 13) {
    strcpy(ssid, "ESP-NOW_Link");
  }

  if (frameType == 0 && frameSubType == 8 && ctrl.sig_len > 38) {
    int pos = 36;
    int maxLen = ctrl.sig_len - 4;
    while (pos + 2 <= maxLen) {
      uint8_t tagId = payload[pos];
      uint8_t tagLen = payload[pos + 1];
      if (pos + 2 + tagLen > maxLen) break;
      if (tagId == 0x00 && tagLen > 0 && tagLen <= 32) {
        memcpy(ssid, &payload[pos + 2], tagLen);
        ssid[tagLen] = '\0';
        for (int i = 0; i < tagLen; i++) {
          if (ssid[i] == '"' || ssid[i] == '\\' || ssid[i] < 32) ssid[i] = '_';
        }
      }
      if (tagId == 0x23 && tagLen >= 1) {
        txPower = (int8_t)payload[pos + 2];
      }
      pos += 2 + tagLen;
    }
  }

  __atomic_fetch_add(&pktWindow, 1, __ATOMIC_RELAXED);
  Serial.printf("{\"t\":\"W\",\"ch\":%d,\"mac\":\"%s\",\"ssid\":\"%s\",\"rssi\":%d,\"len\":%d,\"txp\":%d}\n",
                ctrl.channel, macStr, ssid, ctrl.rssi, ctrl.sig_len, txPower);
}

class MyBLECallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    int rssi = dev->getRSSI();
    if (rssi < squelchDbm) return;

    std::string mac = dev->getAddress().toString();
    int txp = dev->haveTXPower() ? dev->getTXPower() : -127;
    char name[33] = "";
    if (dev->haveName()) {
      strncpy(name, dev->getName().c_str(), 32);
      name[32] = '\0';
      for (int i = 0; i < 32 && name[i] != '\0'; i++) {
        if (name[i] == '"' || name[i] == '\\' || name[i] < 32) name[i] = '_';
      }
    }

    __atomic_fetch_add(&pktWindow, 1, __ATOMIC_RELAXED);
    Serial.printf("{\"t\":\"B\",\"mac\":\"%s\",\"name\":\"%s\",\"rssi\":%d,\"txp\":%d}\n",
                  mac.c_str(), name, rssi, txp);
  }
};

void setup() {
  Serial.begin(921600);
  setupProbePanel();
  updateSquelch();

  delay(1000);
  Serial.println("{\"role\":\"WAVESCOPE_PROBE\"}");

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  esp_wifi_init(&cfg);
  esp_wifi_set_storage(WIFI_STORAGE_RAM);
  esp_wifi_set_mode(WIFI_MODE_NULL);
  esp_wifi_start();
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_promiscuous_rx_cb(&wifi_sniffer_cb);

  NimBLEDevice::init("");
  NimBLEScan* pScan = NimBLEDevice::getScan();
  pScan->setScanCallbacks(new MyBLECallbacks(), true);
  pScan->setActiveScan(false);
  pScan->setInterval(80);
  pScan->setWindow(40);
  pScan->start(0, false, false);
}

int currentChannel = 1;

void loop() {
  unsigned long now = millis();
  static unsigned long lastHello = 0;

  updateSquelch();
  updateBar(now);

  if (now - lastHello > 2000) {
    Serial.println("{\"role\":\"WAVESCOPE_PROBE\"}");
    lastHello = now;
  }

  esp_wifi_set_channel(currentChannel, WIFI_SECOND_CHAN_NONE);
  currentChannel++;
  if (currentChannel > 13) currentChannel = 1;
  delay(160);
}