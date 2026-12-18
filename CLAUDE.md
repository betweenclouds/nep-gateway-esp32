# Projekt: NEP-Wechselrichter-Gateway auf ESP32

## Ziel

Firmware für einen **Seeed XIAO ESP32-C6** (PlatformIO, Arduino-Framework), die einen NEP-Mikrowechselrichter (BDM-400, BDM-600, BDM-800 und umgelabelte Varianten) **komplett lokal** ausliest:

1. Der ESP32 öffnet einen **eigenen WLAN-Access-Point**, mit dem sich der Wechselrichter verbindet.
2. Ein **DNS-Server** auf dem ESP32 beantwortet `www.nepviewer.net` (und jede andere Anfrage) mit der AP-IP des ESP32.
3. Ein **HTTP-Server auf Port 80** nimmt `POST /i.php` an, wertet das 45-Byte-Binärpaket aus und antwortet mit der aktuellen Uhrzeit.
4. Gleichzeitig ist der ESP32 als **Station** im Heim-WLAN eingebucht, holt die Zeit per **NTP** und schickt die Messwerte per **MQTT** (mit Home-Assistant-Discovery) an den Mosquitto-Broker in Home Assistant.

Vorbild ist das Rust-Projekt https://github.com/Nic0w/nep-local-gw (Crates `nep-protocol` und `nep-gw`). Übernimm dessen Logik nach C++. Den Rust-Code selbst nicht verwenden. Im README auf das Projekt und auf https://github.com/BlinxFox/nep-gw verweisen.

## Konventionen

- **Code-Kommentare, Log-Meldungen und Bezeichner auf Englisch.** Das README darf Deutsch sein.
- Zugangsdaten werden ausschliesslich im Betrieb über das Setup-Formular erfasst (Setup-Modus beim ersten Start, Werte im NVS via `Preferences`), siehe `src/settings.cpp`. Keine `secrets.h` mehr.
- Setup-Formular ohne Passwort: erreichbar, bis STA und MQTT je einmal erfolgreich waren (`provisioned`-Flag), danach 404. Zurücksetzen durch 3 s Halten der BOOT-Taste (GPIO9) im Betrieb, nicht beim Einschalten (Strapping-Pin).
- Kleine, getrennte Module statt einer riesigen `main.cpp`.

## Projektstruktur (Vorschlag)

```
platformio.ini
include/config.h              // non-secret constants (AP IP, topics, TZ, ...)
lib/NepProtocol/              // pure C++ parser, no Arduino dependency
  NepProtocol.h / NepProtocol.cpp
src/main.cpp                  // setup/loop, WiFi AP+STA
src/dns_hijack.cpp/.h         // DNSServer wrapper
src/http_gateway.cpp/.h       // raw TCP HTTP server for POST /i.php
src/mqtt_publisher.cpp/.h     // MQTT + HA discovery
test/test_native/test_parser.cpp
README.md
```

`platformio.ini`:
- Zielboard ist der **Seeed XIAO ESP32-C6**: `[env:xiao_esp32c6]` mit `board = seeed_xiao_esp32c6`, `framework = arduino`, `monitor_speed = 115200`. Der C6 braucht Arduino-Core 3.x oder neuer, deshalb `platform = https://github.com/pioarduino/platform-espressif32/releases/download/stable/platform-espressif32.zip` (die offizielle `espressif32`-Plattform liefert nur Core 2.x)
- Der XIAO-Variant schaltet die Antenne (GPIO3 `WIFI_ENABLE`, GPIO14 `WIFI_ANT_CONFIG`) selbst ein; externe Antenne über `config.h` wählbar
- `lib_deps`: `knolleary/PubSubClient`, `bblanchon/ArduinoJson@^7`
- `[env:native]` mit `platform = native` und `test_framework = unity` für die Parser-Tests (nur `lib/NepProtocol` bauen)

## Protokoll

### Anfrage des Wechselrichters

- Unverschlüsseltes HTTP, `POST /i.php`, Host `www.nepviewer.net`, Port 80
- Body: **genau 45 Bytes Binärdaten** (enthält `0x00`-Bytes!)

### Antwort

- HTTP 200, Body = aktuelle **lokale** Zeit als `YYYYMMDDHHMMSS` (z. B. `20261218073500`), damit der Wechselrichter seine RTC stellt
- Zeitzone Europe/Zurich, POSIX-TZ `CET-1CEST,M3.5.0,M10.5.0/3`
- Header: `Content-Type: text/html`, korrekte `Content-Length`, `Connection: close`
- Ist NTP noch nicht synchronisiert, trotzdem mit 200 antworten und eine Warnung loggen (Verhalten konfigurierbar lassen)
- Bei ungültigem Paket: HTTP 400, aber Rohdaten loggen

### Paketaufbau (45 Bytes)

| Offset | Grösse | Typ | Skalierung | Bedeutung |
|---|---|---|---|---|
| 0 | 1 | u8 | konstant `0x79` | Startsignatur |
| 1–2 | 2 | u16 LE | konstant `0x0026` (38) | Länge |
| 3–4 | 2 | Bytes | konstant `0x40 0x14` | Kommando |
| 5–12 | 8 | Bytes | modellabhängig | Gateway-ID: `0xFF` ×8 beim BDM-400, `00 00 0f 0f 0f 0f 00 00` beim BDM-600/800. Nicht prüfen, sondern zur Modellerkennung nutzen |
| 13–14 | 2 | u16 LE | konstant `0x001C` (28) | Länge Datenteil |
| 15–18 | 4 | Bytes | `0xC3` ×4, nach einem Reset auch `0xFF` ×4 | Sync-Marker |
| 19–22 | 4 | u32 LE | – | Seriennummer (als `%08x` darstellen) |
| 23–24 | 2 | u16 LE | – | Statuscode |
| 25–26 | 2 | u16 LE | BDM-400: / 100.0 → W; BDM-600/800: / (25·π) = / 78.54 → W | AC-Wirkleistung |
| 27–28 | 2 | u16 LE | / 25.6 → V | Interne Busspannung (`bus_voltage_v`), **nicht** die Netzspannung; beim BDM-600 am 230-V-Netz etwa 350 V |
| 29–30 | 2 | u16 LE | – | Betriebsflags |
| 31–32 | 2 | BDM-400: **u16 BE** / 10.0 → A; BDM-600/800: je ein Byte pro Eingang, / 10.0 → A | DC-Strom (bei zwei Eingängen Summe plus Einzelwerte) |
| 33–34 | 2 | u16 LE | / 256.0 → Hz | Netzfrequenz |
| 35–36 | 2 | u16 LE | / 100.0 → °C | Temperatur |
| 37–38 | 2 | u16 LE | BDM-400: / 5.0 → Wh; BDM-600/800: × 0.2308 → Wh | Tagesertrag |
| 39–40 | 2 | u16 LE | – | Version/Zustand (`version_raw`) |
| 41–42 | 2 | **i16 LE** | / 100.0 → VAR | Blindleistung (vorzeichenbehaftet) |
| 43 | 1 | u8 | – | Summen-Prüfsumme: Summe Bytes 1..42 mod 256 |
| 44 | 1 | u8 | – | XOR-Prüfsumme: XOR Bytes 1..42 |

Signatur, Längen, Kommando, Sync-Marker und beide Prüfsummen prüfen. Bei Abweichung gilt das Paket als ungültig. Die Gateway-ID wird nicht geprüft, sondern bestimmt das Modell (`nep::Model`, Auto-Erkennung, Override über `cfg::kInverterModel`). Die Skalierung für BDM-600/800 stammt aus der Kalibrierung des Forks https://github.com/cronnelly/nep-local-gw (BDM-800 gegen Referenzzähler) und deckt sich mit BlinxFox/nep-gw (MMI-600, / 78.6).

### Abgeleitete Werte

- `dc_voltage_v` = `ac_power_w / (0.96 * dc_current_a)`, maximal 60.0. Bei `dc_current_a <= 0.05` ist der Wert 0
- `dc_power_w` = `dc_voltage_v * dc_current_a`
- `efficiency_percent` = `ac_power_w / dc_power_w * 100`, maximal 100. Bei `dc_power_w <= 0` ist der Wert 0
- `version` = `"%u.%02u"` aus `version_raw / 100` und `version_raw % 100`
- `error_state` aus dem Statuscode: `0x0000` → `"OK"`, `0x0020` → `"Grid Loss / Islanding"`, `0x0004` → `"Anti-Islanding Reconnection Sync Timer"`, sonst `"Unknown Error"`
- `operating_mode` aus `version_raw & 0xFF`: `0x01` → `"Deep Sleep"`, `0x04` → `"Awake Standby"`, `0x05` → `"Active Standby"` (BDM-400) bzw. `"Generating"` (BDM-600/800), `0x06` → `"Generating"`, sonst `"Unknown State"`
- `status`: `"OK"` bei Statuscode 0, sonst `"Error"`

### Testvektoren (müssen als Unity-Tests in `env:native` laufen)

```
7926004014ffffffffffffffff1c00c3c3c3c3785634120000755752172010002bfe31cf145c1a0684bb2e395f
  serial = 0x12345678, ac_power_w = 223.89, bus_voltage_v = 233.203125,
  ac_freq_hz = 49.9921875, temp_c = 53.27, daily_energy_wh = 1349.6

7926004014ffffffffffffffff1c00c3c3c3c3785634120000443552183010001af8312f136a21068402026f5b
  serial = 0x12345678, ac_power_w = 136.36, dc_current_a = 2.6,
  reactive_power_var = 5.14, temp_c = 49.11, daily_energy_wh = 1710.8

792600401400000f0f0f0f00001c00c3c3c3c37856341200007b26ea2200101613aa31700b8800058a02f037f3
  (echter BDM-600, Seriennummer anonymisiert) model = DualInput,
  ac_power_w = 125.43, bus_voltage_v = 349.14, dc_current_ch1_a = 2.2,
  dc_current_ch2_a = 1.9, dc_current_a = 4.1, daily_energy_wh = 31.39,
  operating_mode = "Generating"
```

Ergänze Negativtests: falsche Prüfsumme, zu kurzes Paket, falsche Signatur.

## Umsetzungsdetails

### WLAN (AP + STA)

- `WiFi.mode(WIFI_AP_STA)`, `WiFi.setSleep(false)`
- AP: SSID und Passwort aus den gespeicherten Settings, feste IP `192.168.4.1/24`, maximal 4 Clients
- Den eingebauten DHCP-Server des SoftAP nutzen (Leases ab `192.168.4.2`). **Explizit sicherstellen, dass der DHCP als DNS-Server `192.168.4.1` ausgibt**: im Arduino-Core 3.x über den `dns`-Parameter von `WiFi.softAPConfig(...)`, sonst über `esp_netif_dhcps_option(..., ESP_NETIF_DOMAIN_NAME_SERVER, ...)` und `esp_netif_set_dns_info`. Prüfe das am Ende mit einem Laptop im AP: `nslookup www.nepviewer.net` muss `192.168.4.1` liefern.
- Die Lease des Wechselrichters (MAC, IP) ins Log schreiben (Event `ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED`).
- STA: Heim-WLAN aus den gespeicherten Settings, mit automatischem Reconnect. Der AP muss weiterlaufen, auch wenn die STA-Verbindung fehlt.
- Hinweis ins README: Der AP-Kanal folgt zwangsläufig dem Kanal des Heim-WLANs.

### DNS

- `DNSServer` aus dem Arduino-Core, Wildcard `"*"` → AP-IP
- Nur auf dem AP-Interface, `dns.processNextRequest()` im `loop()`

### HTTP-Server

- **Nicht** die `WebServer`-Bibliothek verwenden, weil sie den Body als `String` liefert und Binärdaten mit `0x00` dabei kaputtgehen.
- Stattdessen ein eigener `WiFiServer` auf Port 80:
  - Headerzeilen bis `\r\n\r\n` lesen, mit Timeout (z. B. 3 s) und Längenlimit
  - Methode und Pfad prüfen, `Content-Length` lesen (Gross-/Kleinschreibung ignorieren)
  - Genau `Content-Length` Bytes in einen `uint8_t`-Puffer lesen (maximal z. B. 256)
  - Kein `Content-Length` vorhanden: bis zum Timeout oder Verbindungsende lesen
- Jede Anfrage loggen: Methode, Pfad, Header, Body als Hex. Das ist wichtig zur Fehlersuche, falls ein anderes Modell ein abweichendes Format schickt.
- Andere Pfade: 404. Optional `GET /` mit einer kleinen Statusseite (letzte Werte, letzte Paketzeit, WLAN/MQTT-Status), auch aus dem Heim-WLAN erreichbar.

### Zeit

- `configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com")` nach dem STA-Connect
- Synchronisiert gilt die Zeit, wenn `time()` ein plausibles Jahr liefert (≥ 2024)

### MQTT

- PubSubClient mit `setBufferSize(1024)`, sonst passen die Discovery-Nachrichten nicht
- Broker, Port, Benutzer und Passwort aus den gespeicherten Settings. Der Mosquitto-Add-on von HA verlangt Benutzer und Passwort.
- Client-ID `nep-gw-<chip-id>`
- **Availability**: LWT auf `nep/gateway/status` mit `offline` (retained), nach dem Connect `online` (retained)
- **Telemetrie**: JSON auf `nep/telemetry/<serial>` (nicht retained) mit diesen Schlüsseln, auf 2 Nachkommastellen gerundet:
  `online, ac_power_w, bus_voltage_v, ac_freq_hz, dc_voltage_v, dc_current_a, dc_power_w, efficiency_percent, temperature_c, daily_energy_wh, reactive_power_var, status, error_state, operating_mode, version, model, gateway_id`; bei zwei DC-Eingängen zusätzlich `dc_current_1_a, dc_current_2_a`
- **Offline-Telemetrie**: Der Wechselrichter wird von der PV-Seite versorgt und ist nachts aus. Kommt `cfg::kInverterSilentAfterMs` (12 min) lang kein Paket, sendet das Gateway einmalig dieselbe Nachricht mit `online: false`, Leistung/Ströme/DC-Werte/Wirkungsgrad/Blindleistung `0`, `bus_voltage_v`, `ac_freq_hz` und `temperature_c` als `null` (HA: unknown), `operating_mode: "Offline"` und dem **unveränderten** `daily_energy_wh` (kein Reset der `total_increasing`-Statistik). Das nächste Paket setzt den Zustand zurück. Die Wiederholung nach Discovery sendet nach Ablauf des Timeouts ebenfalls die Offline-Variante statt veralteter Werte.
- **Debug**: Rohpaket als Hex auf `nep/raw/<serial>`, bei ungültigen Paketen auf `nep/raw/invalid`
- **Discovery** (retained) auf `homeassistant/sensor/nep_<serial>/<id>/config`:
  - Senden beim ersten gültigen Paket einer Seriennummer, nach jedem MQTT-Reconnect und wenn auf `homeassistant/status` die Nachricht `online` kommt (abonnieren)
  - `device`: `identifiers: ["nep_bdm_<serial>"]`, `name: "NEP BDM (<serial>)"`, `manufacturer: "Northern Electric Power (NEP)"`, `model: <erkanntes Modell, z. B. "BDM-600/800 (dual input)">`, `sw_version: <version>`
  - Jeder Sensor bekommt `state_topic`, `value_template: "{{ value_json.<key> }}"`, `unique_id: "nep_<serial>_<id>"`, `availability_topic: "nep/gateway/status"` und den `device`-Block
  - Sensoren (id, Name, device_class, Einheit, JSON-Key, state_class):

| id | Name | device_class | Einheit | Key | state_class |
|---|---|---|---|---|---|
| ac_power | AC Output Power | power | W | ac_power_w | measurement |
| bus_voltage | Internal Bus Voltage | voltage | V | bus_voltage_v | measurement |
| ac_freq | AC Grid Frequency | frequency | Hz | ac_freq_hz | measurement |
| dc_voltage | DC PV Voltage | voltage | V | dc_voltage_v | measurement |
| dc_current | DC PV Current | current | A | dc_current_a | measurement |
| dc_current_1 | DC Current Input 1 | current | A | dc_current_1_a | measurement (nur bei zwei Eingängen) |
| dc_current_2 | DC Current Input 2 | current | A | dc_current_2_a | measurement (nur bei zwei Eingängen) |
| dc_power | DC PV Power | power | W | dc_power_w | measurement |
| efficiency | Inverter Efficiency | – | % | efficiency_percent | measurement |
| temperature | DSP Temperature | temperature | °C | temperature_c | measurement |
| daily_energy | Daily Energy | energy | Wh | daily_energy_wh | total_increasing |
| reactive_power | Reactive Power | reactive_power | var | reactive_power_var | measurement |
| error_state | Error State | enum | – | error_state | – (mit `options`) |
| operating_mode | Operating Mode | enum | – | operating_mode | – (mit `options`) |

  Zusätzlich ein `binary_sensor` auf `homeassistant/binary_sensor/nep_<serial>/online/config`: Name `Inverter Online`, `device_class: connectivity`, `entity_category: diagnostic`, `value_template: "{{ 'ON' if value_json.online else 'OFF' }}"`, `unique_id: nep_<serial>_online`.

  - `options` für error_state: `["OK","Grid Loss / Islanding","Anti-Islanding Reconnection Sync Timer","Unknown Error"]`
  - `options` für operating_mode: `["Deep Sleep","Awake Standby","Active Standby","Generating","Unknown State","Offline"]` (`Offline` setzt nur das Gateway, nie der Parser)
- Ist MQTT gerade nicht verbunden, trotzdem per HTTP antworten. Nur den letzten Messwert puffern und nach dem Reconnect senden.

### Robustheit

- Nichts im `loop()` darf lange blockieren. DNS, HTTP, MQTT und WLAN-Reconnect laufen nicht-blockierend.
- Hardware-Watchdog aktivieren (Task-Watchdog, IDF-5/6-API `esp_task_wdt_reconfigure`)
- Optional: ArduinoOTA mit Passwort aus den gespeicherten Settings (leer = aus)

## Fertig ist das Projekt, wenn

1. `pio test -e native` grün ist (Testvektoren und Negativtests)
2. `pio run -e xiao_esp32c6` ohne Warnungen baut
3. Ein Testskript `tools/send_test_packet.py` existiert, das einen Testvektor per HTTP an `http://<esp-ip>/i.php` schickt und die Zeit-Antwort ausgibt. Damit lässt sich das Gerät ohne Wechselrichter testen.
4. Das README (Deutsch) erklärt:
   - Einrichtung (Flashen, Setup-Formular)
   - wie man den Wechselrichter mit dem AP des ESP32 verbindet (über den Konfigurationsmodus bzw. die App des Wechselrichters)
   - die Mosquitto-Einrichtung in Home Assistant
   - Fehlersuche über den seriellen Monitor und `nep/raw/#`