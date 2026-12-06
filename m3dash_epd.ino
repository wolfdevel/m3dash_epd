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
  - Beim Einschalten stehen die Startmeldungen (WLAN, BME280, MQTT, Bildabruf) auf dem Display, bis das erste
    Bild da ist. So sieht man ohne serielle Konsole, ob alles verbunden ist. Seriell kommt alles weiterhin.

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
#include <Fonts/FreeMono9pt7b.h>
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

// --- Startmeldungen: seriell und, bis das erste Bild da ist, auf dem Display -------------------
const int LOG_ZEILEN = 15;               // 15 Zeilen à 19 px passen auf 300 px Höhe
const int LOG_ZEICHEN = 35;              // FreeMono 9pt: 11 px je Zeichen, 400 px Breite
String logZeilen[LOG_ZEILEN];
int logAnzahl = 0;
bool startPhase = true;                  // false, sobald das erste Bild angezeigt wurde
bool logSchonGezeichnet = false;

void logZeichnen() {
  // erstes Mal voll, danach Teil-Aktualisierung (schnell, ohne Flackern)
  if (logSchonGezeichnet) display.setPartialWindow(0, 0, display.width(), display.height());
  else display.setFullWindow();
  display.setFont(&FreeMono9pt7b);
  display.setTextColor(GxEPD_BLACK);
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
    for (int i = 0; i < logAnzahl; i++) {
      display.setCursor(4, 16 + i * 19);
      display.print(logZeilen[i]);
    }
  } while (display.nextPage());
  display.powerOff();
  logSchonGezeichnet = true;
}

// Meldung seriell ausgeben und in der Startphase auch aufs Display (zeichnen=false: nur sammeln)
void meldung(const String& text, bool zeichnen = true) {
  Serial.println(text);
  if (!startPhase) return;
  if (logAnzahl == LOG_ZEILEN) {
    for (int i = 1; i < LOG_ZEILEN; i++) logZeilen[i - 1] = logZeilen[i];
    logAnzahl--;
  }
  // Display-Schrift kennt nur ASCII: Umlaute umschreiben
  String z = text;
  z.replace("ä", "ae"); z.replace("ö", "oe"); z.replace("ü", "ue");
  z.replace("Ä", "Ae"); z.replace("Ö", "Oe"); z.replace("Ü", "Ue"); z.replace("ß", "ss");
  logZeilen[logAnzahl++] = z.substring(0, LOG_ZEICHEN);
  if (zeichnen) logZeichnen();
}

String ohneToken(const char* url) {        // Bildadresse ohne ?token=... für die Anzeige
  String u = url;
  int q = u.indexOf('?');
  if (q >= 0) u = u.substring(0, q);
  if (u.startsWith("http://")) u = u.substring(7);
  return u;
}

// --- WLAN ----------------------------------------------------------------------------------
bool wlanVerbinden() {
  if (WiFi.status() == WL_CONNECTED) return true;
  meldung(String("WLAN ") + wifi_ssid + " ...");
  WiFi.begin(wifi_ssid, wifi_pass);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > 20000) { meldung("WLAN FEHLER, neuer Versuch"); return false; }
    delay(200);
  }
  meldung("WLAN ok, IP " + WiFi.localIP().toString(), false);
  meldung("Signal " + String(WiFi.RSSI()) + " dBm");
  return true;
}

// --- MQTT ----------------------------------------------------------------------------------
void mqttVerbinden() {
  if (mqtt.connected() || WiFi.status() != WL_CONNECTED) return;
  if (millis() - letzterMqttVersuch < 10000 && letzterMqttVersuch != 0) return;  // nicht im Dauerfeuer
  letzterMqttVersuch = millis();
  String status = basisTopic + "/status";
  meldung(String("MQTT ") + mqtt_server + " ...", false);
  if (mqtt.connect(clientId.c_str(), mqtt_user, mqtt_pass, status.c_str(), 0, true, "offline")) {
    mqtt.publish(status.c_str(), "online", true);
    meldung("MQTT ok");
  } else {
    // 4 = Benutzer/Passwort falsch, 5 = nicht berechtigt, -2 = Broker nicht erreichbar
    meldung("MQTT FEHLER, Status " + String(mqtt.state()));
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

  if (startPhase) {
    String u = ohneToken(BILD_URL);
    int pfad = u.indexOf('/');
    meldung("Bild von " + u.substring(0, pfad), false);
    meldung("  " + u.substring(pfad) + " ...");
  }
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
      startPhase = false;  // ab jetzt zeigt das Display das Dashboard
    } else {
      meldung("Bild: Übertragung abgebrochen");
    }
  } else if (code == 304) {
    Serial.println("Bild unverändert");
  } else if (code == 403) {
    meldung("Bild: HTTP 403, Token falsch");
  } else if (code == 404) {
    meldung("Bild: HTTP 404, Kurzname falsch");
  } else if (code == 200) {
    meldung("Bild: falsche Größe " + String(http.getSize()));
  } else if (code < 0) {
    meldung("Bild: m3dash nicht erreichbar");
  } else {
    meldung("Bild: HTTP " + String(code));
  }
  http.end();
}

// -------------------------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  Serial.println();
  // Waveshare-Module mit eigener Reset-Schaltung brauchen den kurzen Reset-Puls (2 ms, true)
  display.init(115200, true, 2, false);

  clientId = "m3dash_epd-" + String(ESP.getChipId(), HEX);
#ifdef MQTT_TOPIC
  basisTopic = MQTT_TOPIC;
#else
  basisTopic = clientId;               // der Broker erlaubt Schreiben nur unter der eigenen Client-ID
#endif
  meldung("m3dash_epd startet", false);
  meldung("ID " + clientId, false);
  Serial.printf("MQTT-Topic %s/...\n", basisTopic.c_str());

  Wire.begin(/*SDA=D2*/ 4, /*SCL=D1*/ 5);
  if (bme.begin(0x76, &Wire)) { bmeOk = true; meldung("BME280 ok (0x76)"); }
  else if (bme.begin(0x77, &Wire)) { bmeOk = true; meldung("BME280 ok (0x77)"); }
  else meldung("BME280 FEHLER: nicht gefunden");

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  mqtt.setServer(mqtt_server, MQTT_PORT);
  mqtt.setBufferSize(512);              // Platz für das JSON
  configTime(ZEITZONE, NTP_SERVER);     // Uhrzeit für "Time" im JSON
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
  // solange noch kein Bild da ist, alle 30 s neu versuchen, danach im eingestellten Intervall
  unsigned long bildIntervall = startPhase ? 30000UL : INTERVALL_MINUTEN * 60UL * 1000UL;
  if (ersterDurchlauf || jetzt - letztesBild >= bildIntervall) {
    letztesBild = jetzt;
    bildHolen();
  }
  ersterDurchlauf = false;
  delay(20);
}
