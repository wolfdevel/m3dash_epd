/*
  m3dash E-Paper-Client für Wemos/LOLIN D1 mini (ESP8266) + Waveshare 4,2" (400x300, schwarz/weiß)

  Holt alle paar Minuten /epaper/<kurzname>.bin vom m3dash und schreibt es in den Speicher des Displays.
  Der D1 mini läuft dauerhaft (kein Deep Sleep, keine Brücke D0-RST nötig).
  Das Bild wird in kleinen Stücken (20 Zeilen) übertragen, der D1 mini braucht also keinen 15-KB-Puffer.
  Hat sich das Bild nicht geändert (ETag gleich), antwortet m3dash mit 304 und das Display bleibt, wie es ist.

  Bibliotheken (Arduino-IDE, Bibliotheksverwalter): "GxEPD2" von Jean-Marc Zingg (installiert Adafruit GFX mit)
  Board: "LOLIN(WEMOS) D1 R2 & mini" (ESP8266-Boardpaket)

  Verdrahtung:
    Display  D1 mini
    VCC      3V3
    GND      G
    DIN      D7 (MOSI)
    CLK      D5 (SCK)
    CS       D8
    DC       D3
    RST      D4
    BUSY     D6
*/
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <GxEPD2_BW.h>
#include "cy_wifi_cfg.h"   // WLAN-Zugangsdaten: wifi_ssid, wifi_pass (eigene Datei, nicht im Repository)

// Adresse des Bildes mit Token: eigene Datei m3dash_epd_cfg.h im Sketch-Ordner, Git ignoriert sie.
// Anlegen: m3dash_epd_cfg.h.example nach m3dash_epd_cfg.h kopieren und ausfüllen.
#if __has_include("m3dash_epd_cfg.h")
#include "m3dash_epd_cfg.h"
#else
#error "m3dash_epd_cfg.h fehlt: m3dash_epd_cfg.h.example kopieren, umbenennen und BILD_URL eintragen"
#endif

// ---- Einstellungen ------------------------------------------------------------------------
const char* WLAN_SSID     = wifi_ssid;
const char* WLAN_PASSWORT = wifi_pass;
const uint32_t INTERVALL_MINUTEN = 5;   // wie oft das Bild geholt wird

// Display-Typ: Waveshare 4,2" gibt es in zwei Versionen. Steht auf der Rückseite "V2" oder ist es
// ein neueres Modul, die zweite Zeile nehmen, sonst die erste.
GxEPD2_BW<GxEPD2_420, 8> display(GxEPD2_420(/*CS=D8*/ SS, /*DC=D3*/ 0, /*RST=D4*/ 2, /*BUSY=D6*/ 12));
// GxEPD2_BW<GxEPD2_420_GDEY042T81, 8> display(GxEPD2_420_GDEY042T81(/*CS=D8*/ SS, /*DC=D3*/ 0, /*RST=D4*/ 2, /*BUSY=D6*/ 12));
// ------------------------------------------------------------------------------------------

const int BREITE = 400, HOEHE = 300;
const int BYTES_JE_ZEILE = BREITE / 8;   // 50
const int ZEILEN_JE_STUECK = 20;         // 20 x 50 = 1000 Byte Puffer

String etag;                 // ETag des zuletzt gezeigten Bildes
unsigned long letzterAbruf = 0;
bool ersterAbruf = true;

bool wlanVerbinden() {
  if (WiFi.status() == WL_CONNECTED) return true;
  Serial.println("Verbinde WLAN ...");
  WiFi.begin(WLAN_SSID, WLAN_PASSWORT);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > 20000) { Serial.println("WLAN nicht erreichbar"); return false; }
    delay(200);
  }
  Serial.print("WLAN verbunden, IP ");
  Serial.println(WiFi.localIP());
  return true;
}

bool liesGenau(WiFiClient* s, uint8_t* ziel, size_t anzahl) {
  size_t gelesen = 0;
  unsigned long start = millis();
  while (gelesen < anzahl && millis() - start < 15000) {
    int n = s->read(ziel + gelesen, anzahl - gelesen);
    if (n > 0) { gelesen += n; start = millis(); } else { delay(5); }
  }
  return gelesen == anzahl;
}

void bildHolen() {
  if (!wlanVerbinden()) return;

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

void setup() {
  Serial.begin(115200);
  Serial.println();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  // Waveshare-Module mit eigener Reset-Schaltung brauchen den kurzen Reset-Puls (2 ms, true)
  display.init(115200, true, 2, false);
}

void loop() {
  if (ersterAbruf || millis() - letzterAbruf >= INTERVALL_MINUTEN * 60UL * 1000UL) {
    ersterAbruf = false;
    letzterAbruf = millis();
    bildHolen();
  }
  delay(1000);
}
