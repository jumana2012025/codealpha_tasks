#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <esp_now.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "secrets.h"
#define LED_PIN 27
#define BUZZER_PIN 25

typedef struct __attribute__((packed)) {
  uint8_t  nodeId;
  uint32_t bootCount;
  float    temperature;
  float    humidity;
  uint8_t  alert;
} Packet;

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WiFiClientSecure net;
PubSubClient mqtt(net);

volatile bool newData = false;
Packet rxPacket;
volatile int lastPacketRssi = -100;
bool alertState = false;

void onReceive(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len == sizeof(Packet)) {
    memcpy((void*)&rxPacket, data, sizeof(Packet));
    if (info != nullptr && info->rx_ctrl != nullptr) {
      lastPacketRssi = info->rx_ctrl->rssi;
    }
    newData = true;
  }
}

void mqttConnect() {
  while (!mqtt.connected()) {
    Serial.print("Connecting to EMQX TLS Broker...");
    if (mqtt.connect("esp32-gw-jumana-2026", MQTT_USER, MQTT_PASS,
                     TOPIC_STATUS, 1, true, "offline")) {
      Serial.println("OK!");
      mqtt.publish(TOPIC_STATUS, "online", true); // Birth message
    } else {
      Serial.printf("Failed (rc=%d), retrying...\n", mqtt.state());
      delay(2000);
    }
  }
}

void showOLED(const Packet &p, int rssi) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(0, 0);  display.printf("Node %d | Boot #%u", p.nodeId, p.bootCount);
  display.setCursor(0, 14); display.printf("Temp: %.1f C", p.temperature);
  display.setCursor(0, 26); display.printf("Hum : %.1f %%", p.humidity);
  display.setCursor(0, 38); display.printf("Link RSSI: %d dBm", rssi);
  display.setCursor(0, 52); display.print(p.alert ? "!! ALERT !!" : "Status: OK");
  display.display();
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, LOW);

  Wire.begin(21, 22);
  display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(0, 0);
  display.println("WaveScope Gateway");
  display.println("Connecting WiFi...");
  display.display();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
  }

  Serial.println("\n=========================================");
  Serial.printf("Gateway MAC Address : %s\n", WiFi.macAddress().c_str());
  Serial.printf("Router WiFi Channel : %d\n", WiFi.channel());
  Serial.println("=========================================");

  if (esp_now_init() == ESP_OK) {
    esp_now_register_recv_cb(onReceive);
    Serial.println("ESP-NOW Ready!");
  }

  net.setInsecure();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqttConnect();
}

void loop() {
  if (!mqtt.connected()) mqttConnect();
  mqtt.loop();

  if (newData) {
    Packet p;
    memcpy(&p, (const void*)&rxPacket, sizeof(p));
    int rssi = lastPacketRssi;
    newData = false;

    alertState = (p.alert != 0) || (p.temperature > 30.0) || (p.humidity > 70.0);
    p.alert = alertState ? 1 : 0;

    Serial.printf("RX Node=%d Boot=%u T=%.1f H=%.1f Alert=%d RSSI=%d dBm\n",
                  p.nodeId, p.bootCount, p.temperature, p.humidity, p.alert, rssi);

    showOLED(p, rssi);

    char json[200];
    snprintf(json, sizeof(json),
      "{\"node\":%d,\"boot\":%u,\"temp\":%.1f,\"hum\":%.1f,\"alert\":%d,\"rssi\":%d}",
      p.nodeId, p.bootCount, p.temperature, p.humidity, p.alert, rssi);
    mqtt.publish(TOPIC_DATA, json);
  }

  // تشغيل الـ Active Buzzer بصوت متقطع طول ما الإنذار شغال بدون تعطيل الشبكة
  if (alertState) {
    digitalWrite(LED_PIN, HIGH);
    digitalWrite(BUZZER_PIN, (millis() / 300) % 2);
  } else {
    digitalWrite(LED_PIN, LOW);
    digitalWrite(BUZZER_PIN, LOW);
  }
}