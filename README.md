# m3dash_epd

E-Paper-Client für [m3dash](https://github.com/wolfdevel/m3dash): Ein Wemos/LOLIN D1 mini (ESP8266) holt das
Schwarz-Weiß-Bild eines m3dash-Dashboards (`/epaper/<kurzname>.bin?token=…`) und zeigt es auf einem
Waveshare 4,2" E-Paper (400×300) an. Zusätzlich liest er einen BME280 und sendet Temperatur, Luftfeuchte und
Luftdruck per MQTT. Der D1 mini läuft dauerhaft (kein Deep Sleep).

- Das Bild kommt in Stücken zu 20 Zeilen und geht direkt in den Display-Speicher (kein 15-KB-Puffer nötig).
- Startmeldungen auf dem Display: Nach dem Einschalten zeigt das Display Zeile für Zeile Chip-ID, BME280, WLAN
  (IP, Signal), MQTT und den Bildabruf, bis das erste Bild da ist. Fehler stehen im Klartext da (z.B.
  „MQTT FEHLER, Status 5“ = nicht berechtigt, „Bild: HTTP 403, Token falsch“). Solange kein Bild kam, versucht
  er es alle 30 Sekunden. Alles erscheint weiterhin auch im seriellen Monitor.
- m3dash liefert ein ETag. Ist das Bild unverändert, antwortet der Server mit 304 und das Display zeichnet nicht neu.
- MQTT: alle `SENSOR_SEKUNDEN` ein JSON wie bei Tasmota an `<topic>/tele/SENSOR`:
  `{"Time":"2026-12-06T12:40:00","BME280":{"Temperature":21.3,"Humidity":45.2,"DewPoint":9.1,"Pressure":1013.2},"PressureUnit":"hPa","TempUnit":"C"}`.
  Dazu `<topic>/status` (`online`, beim Verbindungsabbruch `offline` per Last Will, retained).
  `<topic>` ist die Client-ID `m3dash_epd-<Chip-ID>` (passt zu Brokern, die Geräten nur ihr eigenes Topic
  erlauben). Sie steht beim Start im seriellen Monitor. Mit `MQTT_TOPIC` in `m3dash_epd_cfg.h` lässt sich das
  Topic übersteuern. Die Uhrzeit für `Time` kommt per NTP (`NTP_SERVER`, `ZEITZONE`, Standard Europe/Vienna).
- OTA-Update über WLAN: Nach dem ersten Hochladen per USB erscheint der D1 mini in der Arduino-IDE unter
  Werkzeuge → Port als Netzwerkport `m3dash-epd-<Chip-ID>` (passwortgeschützt, Passwort aus `cy_ota_cfg.h`).
  Während des Updates zeigt das Display „OTA-Update“, den Gerätenamen und einen Fortschrittsbalken, der alle
  `OTA_SCHRITT_PROZENT` (Standard 20 %) per Teil-Aktualisierung nachgezogen wird, am Ende „fertig, Neustart …“.
  Bei einem Fehler (z.B. „FEHLER: Passwort falsch“) bleibt das alte Programm aktiv, nach 15 Sekunden kommt wieder
  das Dashboard.

## Einrichten

1. Arduino-IDE: ESP8266-Boardpaket installieren, Board „LOLIN(WEMOS) D1 R2 & mini“ wählen,
   Werkzeuge → Flash Size „4MB (FS:2MB OTA:~1019KB)“ (lässt Platz für OTA) und über den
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

3. Zugangsdaten und Einstellungen. Alle Dateien bleiben lokal, `.gitignore` hält sie aus dem Repository heraus:
   - WLAN: `cy_wifi_cfg.h` mit `wifi_ssid` und `wifi_pass`.
   - MQTT: `cy_mqtt3_cfg.h` mit `#define mqtt_server "…"`, `mqtt_user` und `mqtt_pass`.
   - OTA: `cy_ota_cfg.h` mit `const char* ota_pass = "…";` (ohne OTA: `#define OTA_AKTIV 0` in
     `m3dash_epd_cfg.h`, dann ist die Datei nicht nötig).
   - Einstellungen: `m3dash_epd_cfg.h.example` nach `m3dash_epd_cfg.h` kopieren und ausfüllen:
     `BILD_URL` (Pflicht, steht auf der Vorschau-Seite des E-Paper-Dashboards in m3dash), dazu optional
     `INTERVALL_MINUTEN` (Bild, Standard 5), `SENSOR_SEKUNDEN` (BME280, Standard 60), `MQTT_TOPIC`,
     `MQTT_PORT` und `HOEHE_UEBER_MEER` (rechnet den Luftdruck auf Meereshöhe um).
     Fehlt die Datei, bricht das Kompilieren mit einem Hinweis ab.

   `cy_wifi_cfg.h`, `cy_mqtt3_cfg.h` und `cy_ota_cfg.h` können im Sketch-Ordner oder unter `~/Arduino/libraries` liegen.
4. Display-Version wählen: Für ein älteres Waveshare-Modul bleibt die erste `display`-Zeile aktiv, bei „V2“
   bzw. neueren Modulen die zweite.
5. Das erste Mal per USB hochladen. Im seriellen Monitor (115200) erscheinen „BME280 ok“, „MQTT ok“,
   „OTA bereit: m3dash-epd-…“, die gesendeten Werte und „HTTP 200“ bzw. „Bild unverändert“.
6. Ab dann geht es ohne Kabel: Werkzeuge → Port → unter „Network ports“ `m3dash-epd-<Chip-ID>` wählen und
   hochladen, die IDE fragt einmal nach dem OTA-Passwort. Mit `OTA_HOSTNAME` in `m3dash_epd_cfg.h` lässt sich
   der Name ändern. Erscheint der Port nicht, muss der PC im selben Netz sein (mDNS, unter Ubuntu `avahi-daemon`);
   eine aktive Firewall (`ufw`) muss eingehende Verbindungen vom D1 mini zulassen, weil er sich für die
   Übertragung zum PC zurückverbindet.

Der Ordner muss beim Öffnen in der Arduino-IDE `m3dash_epd` heißen (wie die `.ino`-Datei), das passt beim
Klonen dieses Repositorys automatisch.

Das Layout des Bildes (Werte, Symbole, Verläufe, Glättung) wird in m3dash im Block `"epaper"` des Dashboards
festgelegt, siehe README von m3dash, Abschnitt „E-Paper-Display mit ESP32“. Die BME280-Werte kann man dort
direkt als `value` anzeigen, z.B. `"topic": "m3dash_epd-<Chip-ID>/tele/SENSOR", "json_path": "BME280.Temperature"`.
