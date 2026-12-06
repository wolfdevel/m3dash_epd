/*
  m3dash E-Paper-Client für Wemos/LOLIN D1 mini (ESP8266) + Waveshare 4,2" (400x300, schwarz/weiß)
  mit BME280 (Temperatur, Luftfeuchte, Luftdruck) und MQTT.

  - Holt alle INTERVALL_MINUTEN /epaper/<kurzname>.bin vom m3dash und schreibt es in den Speicher des Displays.
    Das Bild kommt in Stücken zu 20 Zeilen, der D1 mini braucht also keinen 15-KB-Puffer. Hat sich das Bild
    nicht geändert (ETag gleich), antwortet m3dash mit 304 und das Display bleibt, wie es ist.
  - Liest alle SENSOR_SEKUNDEN den BME280 und sendet die Werte als JSON wie Tasmota an <topic>/tele/SENSOR:
      {"Time":"2026-12-06T12:40:00","BME280":{"Temperature":21.3,"Humidity":45.2,"DewPoint":9.1,
       "Pressure":1013.2},"PressureUnit":"hPa","TempUnit":"C"}
    <topic>/status ist "online" bzw. "offline" (Last Will).
    <topic> ist die MQTT-Client-ID "m3dash_epd-<Chip-ID>" (steht beim Start im seriellen Monitor),
    außer MQTT_TOPIC ist in m3dash_epd_cfg.h gesetzt.
  - Läuft dauerhaft (kein Deep Sleep), WLAN und MQTT verbinden sich bei Abbruch neu.

  Bibliotheken (Arduino-IDE, Bibliotheksverwalter):
    "GxEPD2" von Jean-Marc Zingg (installiert Adafruit GFX mit)
    "Adafruit BME280 Library" (installiert Adafruit Unified Sensor mit)
    "PubSubClient" von Nick O'Leary
  Board: "LOLIN(WEMOS) D1 R2 & mini" (ESP8266-Boardpaket)

  Verdrahtung:
    Display  D1 mini          BME280   D1 mini
    VCC      3V3              VIN      3V3
    GND      G                GND      G
    DIN      D7 (MOSI)        SDA      D2
    CLK      D5 (SCK)         SCL      D1
    CS       D8
    DC       D3
    RST      D4
    BUSY     D6

  Eigene Dateien (nicht im Repository, siehe .gitignore):
    cy_wifi_cfg.h      wifi_ssid, wifi_pass
    cy_mqtt3_cfg.h     mqtt_server (#define), mqtt_user, mqtt_pass
    m3dash_epd_cfg.h   BILD_URL und Einstellungen, Vorlage: m3dash_epd_cfg.h.example
*/
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <GxEPD2_BW.h>
#include <Wire.h>
#include <Adafruit_BME280.h>
#include <PubSubClient.h>
#include <time.h>
#include "cy_wifi_cfg.h"
#include "cy_mqtt3_cfg.h"

#if __has_include("m3dash_epd_cfg.h")
#include "m3dash_epd_cfg.h"
#else
#error "m3dash_epd_cfg.h fehlt: m3dash_epd_cfg.h.example kopieren, umbenennen und ausfüllen"
#endif

// Standardwerte, falls m3dash_epd_cfg.h sie nicht setzt
#ifndef INTERVALL_MINUTEN
#define INTERVALL_MINUTEN 5          // wie oft das Bild geholt wird
#endif
#ifndef SENSOR_SEKUNDEN
#define SENSOR_SEKUNDEN 60           // wie oft der BME280 gelesen und gesendet wird
#endif
#ifndef MQTT_PORT
#define MQTT_PORT 1883
#endif
#ifndef ZEITZONE
#define ZEITZONE "CET-1CEST,M3.5.0,M10.5.0/3"   // Europe/Vienna, für "Time" im JSON
#endif
#ifndef NTP_SERVER
#define NTP_SERVER "pool.ntp.org"
#endif
#ifndef HOEHE_UEBER_MEER
#define HOEHE_UEBER_MEER 0           // Meter; > 0 rechnet den Luftdruck auf Meereshöhe um
#endif

// Display-Typ: Waveshare 4,2" gibt es in zwei Versionen. Steht auf der Rückseite "V2" oder ist es
// ein neueres Modul, die zweite Zeile nehmen, sonst die erste.
GxEPD2_BW<GxEPD2_420, 8> display(GxEPD2_420(/*CS=D8*/ SS, /*DC=D3*/ 0, /*RST=D4*/ 2, /*BUSY=D6*/ 12));
// GxEPD2_BW<GxEPD2_420_GDEY042T81, 8> display(GxEPD2_420_GDEY042T81(/*CS=D8*/ SS, /*DC=D3*/ 0, /*RST=D4*/ 2, /*BUSY=D6*/ 12));

const int BREITE = 400, HOEHE = 300;
const int BYTES_JE_ZEILE = BREITE / 8;   // 50
const int ZEILEN_JE_STUECK = 20;         // 20 x 50 = 1000 Byte Puffer

WiFiClient mqttNetz;
PubSubClient mqtt(mqttNetz);
Adafruit_BME280 bme;
bool bmeOk = false;

String etag;                             // ETag des zuletzt gezeigten Bildes
unsigned long letztesBild = 0, letzterSensor = 0, letzterMqttVersuch = 0;
bool ersterDurchlauf = true;
String clientId;                         // "m3dash_epd-<Chip-ID>"
String basisTopic;                       // Standard = clientId, sonst MQTT_TOPIC aus der Config

// --- WLAN ----------------------------------------------------------------------------------
bool wlanVerbinden() {
  if (WiFi.status() == WL_CONNECTED) return true;
  Serial.println("Verbinde WLAN ...");
  WiFi.begin(wifi_ssid, wifi_pass);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > 20000) { Serial.println("WLAN nicht erreichbar"); return false; }
    delay(200);
  }
  Serial.print("WLAN verbunden, IP ");
  Serial.println(WiFi.localIP());
  return true;
}

// --- MQTT ----------------------------------------------------------------------------------
void mqttVerbinden() {
  if (mqtt.connected() || WiFi.status() != WL_CONNECTED) return;
  if (millis() - letzterMqttVersuch < 10000 && letzterMqttVersuch != 0) return;  // nicht im Dauerfeuer
  letzterMqttVersuch = millis();
  String status = basisTopic + "/status";
  Serial.printf("Verbinde MQTT %s als %s ...\n", mqtt_server, clientId.c_str());
  if (mqtt.connect(clientId.c_str(), mqtt_user, mqtt_pass, status.c_str(), 0, true, "offline")) {
    mqtt.publish(status.c_str(), "online", true);
    Serial.println("MQTT verbunden");
  } else {
    Serial.printf("MQTT fehlgeschlagen, Status %d\n", mqtt.state());
  }
}

// --- BME280 --------------------------------------------------------------------------------
void sensorSenden() {
  if (!bmeOk) return;
  float t = bme.readTemperature();
  float h = bme.readHumidity();
  float p = bme.readPressure() / 100.0F;  // hPa
  if (isnan(t) || isnan(h) || isnan(p)) { Serial.println("BME280 liefert keine Werte"); return; }
  if (HOEHE_UEBER_MEER > 0) p = p / pow(1.0 - HOEHE_UEBER_MEER / 44330.0, 5.255);
  // Taupunkt (Magnus-Formel), wie Tasmota ihn mitschickt
  float g = log(h / 100.0) + 17.62 * t / (243.12 + t);
  float tp = 243.12 * g / (17.62 - g);
  if (!mqtt.connected()) { Serial.println("BME280 gelesen, MQTT nicht verbunden"); return; }

  char zeit[24] = "";
  time_t jetzt = time(nullptr);
  if (jetzt > 1600000000) {  // Uhr per NTP gestellt
    strftime(zeit, sizeof(zeit), "%Y-%m-%dT%H:%M:%S", localtime(&jetzt));
  }
  char json[256];
  snprintf(json, sizeof(json),
           "{\"Time\":\"%s\",\"BME280\":{\"Temperature\":%.1f,\"Humidity\":%.1f,\"DewPoint\":%.1f,"
           "\"Pressure\":%.1f},\"PressureUnit\":\"hPa\",\"TempUnit\":\"C\"}",
           zeit, t, h, tp, p);
  String topic = basisTopic + "/tele/SENSOR";
  mqtt.publish(topic.c_str(), json);
  Serial.printf("  %s %s\n", topic.c_str(), json);
}

// --- Bild vom m3dash -----------------------------------------------------------------------
bool liesGenau(WiFiClient* s, uint8_t* ziel, size_t anzahl) {
  size_t gelesen = 0;
  unsigned long start = millis();
  while (gelesen < anzahl && millis() - start < 15000) {
    int n = s->read(ziel + gelesen, anzahl - gelesen);
    if (n > 0) { gelesen += n; start = millis(); } else { delay(5); }
    mqtt.loop();  // MQTT-Verbindung während der Übertragung am Leben halten
  }
  return gelesen == anzahl;
}

void bildHolen() {
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(15000);
  http.begin(client, BILD_URL);
  const char* kopf[] = {"ETag"};
  http.collectHeaders(kopf, 1);
  if (etag.length()) http.addHeader("If-None-Match", etag);

  int code = http.GET();
  Serial.printf("HTTP %d\n", code);
  if (code == 200 && http.getSize() == BYTES_JE_ZEILE * HOEHE) {
    WiFiClient* stream = http.getStreamPtr();
    static uint8_t puffer[BYTES_JE_ZEILE * ZEILEN_JE_STUECK];
    bool ok = true;
    for (int y = 0; y < HOEHE && ok; y += ZEILEN_JE_STUECK) {
      int zeilen = min(ZEILEN_JE_STUECK, HOEHE - y);
      ok = liesGenau(stream, puffer, BYTES_JE_ZEILE * zeilen);
      if (ok) display.writeImage(puffer, 0, y, BREITE, zeilen);  // 1 = weiß, wie m3dash liefert
    }
    if (ok) {
      display.refresh(false);  // ganzes Display neu zeichnen
      display.powerOff();      // Panel ausschalten, das Bild bleibt stehen
      etag = http.header("ETag");
      Serial.println("Bild aktualisiert");
    } else {
      Serial.println("Übertragung abgebrochen");
    }
  } else if (code == 304) {
    Serial.println("Bild unverändert");
  } else if (code == 403) {
    Serial.println("Token falsch oder fehlt");
  } else if (code == 200) {
    Serial.printf("Falsche Bildgröße: %d Byte, erwartet %d (400x300, rotate beachten)\n",
                  http.getSize(), BYTES_JE_ZEILE * HOEHE);
  }
  http.end();
}

// -------------------------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  Serial.println();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  Wire.begin(/*SDA=D2*/ 4, /*SCL=D1*/ 5);
  bmeOk = bme.begin(0x76, &Wire) || bme.begin(0x77, &Wire);  // je nach Modul 0x76 oder 0x77
  Serial.println(bmeOk ? "BME280 gefunden" : "BME280 nicht gefunden (Verdrahtung/Adresse prüfen)");

  clientId = "m3dash_epd-" + String(ESP.getChipId(), HEX);
#ifdef MQTT_TOPIC
  basisTopic = MQTT_TOPIC;
#else
  basisTopic = clientId;               // der Broker erlaubt Schreiben nur unter der eigenen Client-ID
#endif
  Serial.printf("MQTT-Client-ID %s, Topic %s/...\n", clientId.c_str(), basisTopic.c_str());
  mqtt.setServer(mqtt_server, MQTT_PORT);
  mqtt.setBufferSize(512);              // Platz für das JSON
  configTime(ZEITZONE, NTP_SERVER);     // Uhrzeit für "Time" im JSON

  // Waveshare-Module mit eigener Reset-Schaltung brauchen den kurzen Reset-Puls (2 ms, true)
  display.init(115200, true, 2, false);
}

void loop() {
  if (!wlanVerbinden()) { delay(5000); return; }
  mqttVerbinden();
  mqtt.loop();

  unsigned long jetzt = millis();
  if (ersterDurchlauf || jetzt - letzterSensor >= SENSOR_SEKUNDEN * 1000UL) {
    letzterSensor = jetzt;
    sensorSenden();
  }
  if (ersterDurchlauf || jetzt - letztesBild >= INTERVALL_MINUTEN * 60UL * 1000UL) {
    letztesBild = jetzt;
    bildHolen();
  }
  ersterDurchlauf = false;
  delay(20);
}
