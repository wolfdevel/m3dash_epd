# m3dash_epd

E-Paper-Client für [m3dash](https://github.com/wolfdevel/m3dash): Ein Wemos/LOLIN D1 mini (ESP8266) holt das
Schwarz-Weiß-Bild eines m3dash-Dashboards (`/epaper/<kurzname>.bin?token=…`) und zeigt es auf einem
Waveshare 4,2" E-Paper (400×300) an. Danach schläft er im Deep Sleep.

- Das Bild kommt in Stücken zu 20 Zeilen und geht direkt in den Display-Speicher (kein 15-KB-Puffer nötig).
- m3dash liefert ein ETag. Ist das Bild unverändert, antwortet der Server mit 304 und das Display zeichnet nicht neu.
- Das ETag liegt im RTC-Speicher und übersteht den Deep Sleep.

## Einrichten

1. Arduino-IDE: ESP8266-Boardpaket installieren, Board „LOLIN(WEMOS) D1 R2 & mini“ wählen, über den
   Bibliotheksverwalter **GxEPD2** installieren (bringt Adafruit GFX mit).
2. Verdrahten:

   | Display | D1 mini |
   |---|---|
   | VCC | 3V3 |
   | GND | G |
   | DIN | D7 (MOSI) |
   | CLK | D5 (SCK) |
   | CS | D8 |
   | DC | D3 |
   | RST | D4 |
   | BUSY | D2 |

   Zusätzlich **D0 mit RST** des D1 mini verbinden, sonst wacht er aus dem Deep Sleep nicht auf.
3. Zugangsdaten eintragen. Beide Dateien bleiben lokal, `.gitignore` hält sie aus dem Repository heraus:
   - WLAN: `cy_wifi_cfg.h` mit `wifi_ssid` und `wifi_pass` (im Sketch-Ordner oder unter `~/Arduino/libraries`).
   - Bildadresse: `m3dash_epd_cfg.h.example` nach `m3dash_epd_cfg.h` kopieren und `BILD_URL` eintragen. Die URL
     steht auf der Vorschau-Seite des E-Paper-Dashboards in m3dash (als Admin angemeldet), mit `.bin` am Ende.
     Fehlt die Datei, bricht das Kompilieren mit einem Hinweis ab.
4. Display-Version wählen: Für ein älteres Waveshare-Modul bleibt die erste `display`-Zeile aktiv, bei „V2“
   bzw. neueren Modulen die zweite.
5. Hochladen. Hängt das Hochladen, die Brücke D0–RST kurz lösen. Im seriellen Monitor (115200) erscheint
   „HTTP 200“ bzw. „Bild unverändert“.

Der Ordner muss beim Öffnen in der Arduino-IDE `m3dash_epd` heißen (wie die `.ino`-Datei), das passt beim
Klonen dieses Repositorys automatisch.

Das Layout des Bildes (Werte, Symbole, Verläufe, Glättung) wird in m3dash im Block `"epaper"` des Dashboards
festgelegt, siehe README von m3dash, Abschnitt „E-Paper-Display mit ESP32“.
