# m3dash_epd

E-Paper-Client für [m3dash](https://github.com/wolfdevel/m3dash): Ein Wemos/LOLIN D1 mini (ESP8266) holt das
Schwarz-Weiß-Bild eines m3dash-Dashboards (`/epaper/<kurzname>.bin?token=…`) und zeigt es auf einem
Waveshare 4,2" E-Paper (400×300) an. Zusätzlich liest er einen BME280 und sendet Temperatur, Luftfeuchte und
Luftdruck per MQTT. Der D1 mini läuft dauerhaft (kein Deep Sleep).

- Das Bild kommt in Stücken zu 20 Zeilen und geht direkt in den Display-Speicher (kein 15-KB-Puffer nötig).
- m3dash liefert ein ETag. Ist das Bild unverändert, antwortet der Server mit 304 und das Display zeichnet nicht neu.
- MQTT (retained): `<topic>/temperature` (°C), `/humidity` (%), `/pressure` (hPa) und `/status`
  (`online`, beim Verbindungsabbruch `offline` per Last Will). `<topic>` ist die Client-ID
  `m3dash_epd-<Chip-ID>` (passt zu Brokern, die Geräten nur ihr eigenes Topic erlauben). Sie steht beim Start
  im seriellen Monitor. Mit `MQTT_TOPIC` in `m3dash_epd_cfg.h` lässt sich das Topic übersteuern.

## Einrichten

1. Arduino-IDE: ESP8266-Boardpaket installieren, Board „LOLIN(WEMOS) D1 R2 & mini“ wählen und über den
   Bibliotheksverwalter installieren: **GxEPD2**, **Adafruit BME280 Library**, **PubSubClient**
   (Adafruit GFX und Adafruit Unified Sensor kommen automatisch mit).
2. Verdrahten:

   | Display | D1 mini | | BME280 | D1 mini |
   |---|---|---|---|---|
   | VCC | 3V3 | | VIN | 3V3 |
   | GND | G | | GND | G |
   | DIN | D7 (MOSI) | | SDA | D2 |
   | CLK | D5 (SCK) | | SCL | D1 |
   | CS | D8 | | | |
   | DC | D3 | | | |
   | RST | D4 | | | |
   | BUSY | D6 | | | |

3. Zugangsdaten und Einstellungen. Alle drei Dateien bleiben lokal, `.gitignore` hält sie aus dem Repository heraus:
   - WLAN: `cy_wifi_cfg.h` mit `wifi_ssid` und `wifi_pass`.
   - MQTT: `cy_mqtt3_cfg.h` mit `#define mqtt_server "…"`, `mqtt_user` und `mqtt_pass`.
   - Einstellungen: `m3dash_epd_cfg.h.example` nach `m3dash_epd_cfg.h` kopieren und ausfüllen:
     `BILD_URL` (Pflicht, steht auf der Vorschau-Seite des E-Paper-Dashboards in m3dash), dazu optional
     `INTERVALL_MINUTEN` (Bild, Standard 5), `SENSOR_SEKUNDEN` (BME280, Standard 60), `MQTT_TOPIC`,
     `MQTT_PORT` und `HOEHE_UEBER_MEER` (rechnet den Luftdruck auf Meereshöhe um).
     Fehlt die Datei, bricht das Kompilieren mit einem Hinweis ab.

   `cy_wifi_cfg.h` und `cy_mqtt3_cfg.h` können im Sketch-Ordner oder unter `~/Arduino/libraries` liegen.
4. Display-Version wählen: Für ein älteres Waveshare-Modul bleibt die erste `display`-Zeile aktiv, bei „V2“
   bzw. neueren Modulen die zweite.
5. Hochladen. Im seriellen Monitor (115200) erscheinen „BME280 gefunden“, „MQTT verbunden“, die gesendeten
   Werte und „HTTP 200“ bzw. „Bild unverändert“.

Der Ordner muss beim Öffnen in der Arduino-IDE `m3dash_epd` heißen (wie die `.ino`-Datei), das passt beim
Klonen dieses Repositorys automatisch.

Das Layout des Bildes (Werte, Symbole, Verläufe, Glättung) wird in m3dash im Block `"epaper"` des Dashboards
festgelegt, siehe README von m3dash, Abschnitt „E-Paper-Display mit ESP32“. Die BME280-Werte kann man dort
direkt als `value` mit `"topic": "m3dash_epd-<Chip-ID>/temperature"` anzeigen.
