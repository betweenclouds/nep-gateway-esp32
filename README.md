# NEP-Wechselrichter-Gateway auf dem Seeed XIAO ESP32-C6

Firmware für den **Seeed Studio XIAO ESP32-C6**, die einen NEP-Mikrowechselrichter
(BDM-400 / BDM-600 und umgelabelte Varianten) **komplett lokal** ausliest, ohne
Cloud und ohne Internetzugang für den Wechselrichter.

Der Wechselrichter will seine Daten an `www.nepviewer.net` schicken. Das Gateway
spielt diesen Server nach:

1. Der ESP32-C6 öffnet einen **eigenen WLAN-Access-Point**, mit dem sich der
   Wechselrichter verbindet.
2. Ein **DNS-Server** auf dem ESP32 beantwortet `www.nepviewer.net` (und jede
   andere Anfrage) mit der eigenen IP `192.168.4.1`.
3. Ein **HTTP-Server auf Port 80** nimmt `POST /i.php` an, wertet das 45-Byte-
   Binärpaket aus und antwortet mit der aktuellen Uhrzeit, mit der der
   Wechselrichter seine RTC stellt.
4. Gleichzeitig ist der ESP32 als **Station** im Heim-WLAN, holt die Zeit per
   **NTP** und publiziert die Messwerte per **MQTT** mit
   **Home-Assistant-Discovery** an den Mosquitto-Broker.

Vorbild ist das Rust-Projekt [Nic0w/nep-local-gw](https://github.com/Nic0w/nep-local-gw)
(Crates `nep-protocol` und `nep-gw`), dessen Protokoll-Logik hier nach C++
übertragen wurde. Siehe auch [BlinxFox/nep-gw](https://github.com/BlinxFox/nep-gw).

## Hardware

- Seeed Studio XIAO ESP32-C6 (RISC-V, 4 MB Flash, 2.4-GHz-WLAN)
- USB-C-Kabel zum Flashen und für den seriellen Monitor
- Optional: externe Antenne am U.FL-Anschluss (dann in `include/config.h`
  `kUseExternalAntenna = true` setzen). Standardmässig wird die eingebaute
  Keramikantenne benutzt.

Der ESP32-C6 braucht den Arduino-Core 3.x oder neuer. Die offizielle
PlatformIO-Plattform `espressif32` liefert nur den Core 2.x, deshalb verwendet
`platformio.ini` die Plattform von [pioarduino](https://github.com/pioarduino/platform-espressif32).

## Projektstruktur

```
platformio.ini
include/secrets.example.h      Vorlage für Zugangsdaten
include/config.h               nicht geheime Konstanten (AP-IP, Topics, Zeitzone, ...)
lib/NepProtocol/               reiner C++-Parser für das 45-Byte-Paket, ohne Arduino
src/main.cpp                   setup/loop, Watchdog, OTA
src/wifi_manager.cpp           WLAN AP+STA, DHCP-DNS-Option, Ereignis-Log
src/dns_hijack.cpp             Wildcard-DNS auf dem AP
src/http_gateway.cpp           eigener HTTP-Server für POST /i.php und Statusseite
src/time_sync.cpp              NTP und Zeitformat des Wechselrichters
src/mqtt_publisher.cpp         MQTT, Home-Assistant-Discovery, Puffer bei Ausfall
test/test_native/              Unity-Tests für den Parser (laufen auf dem PC)
tools/send_test_packet.py      schickt ein Testpaket an das Gateway
```

## Einrichtung

### 1. PlatformIO installieren

Entweder die PlatformIO-Erweiterung in VS Code oder die CLI:

```sh
python3 -m venv ~/.pio-venv
~/.pio-venv/bin/pip install platformio
export PATH=~/.pio-venv/bin:$PATH
```

### 2. Zugangsdaten eintragen

```sh
cp include/secrets.example.h include/secrets.h
```

In `include/secrets.h` eintragen:

| Makro | Bedeutung |
|---|---|
| `WIFI_STA_SSID` / `WIFI_STA_PASS` | Heim-WLAN (2.4 GHz) |
| `WIFI_AP_SSID` / `WIFI_AP_PASS` | Access Point für den Wechselrichter, WPA2, mindestens 8 Zeichen |
| `MQTT_HOST` / `MQTT_PORT` | Adresse von Home Assistant bzw. des Mosquitto-Brokers |
| `MQTT_USER` / `MQTT_PASS` | MQTT-Benutzer (siehe unten) |
| `OTA_ENABLED` / `OTA_PASSWORD` | Over-the-Air-Updates, Zeile `OTA_ENABLED` auskommentieren zum Abschalten |

`include/secrets.h` steht in `.gitignore` und wird nie eingecheckt.

Weitere Einstellungen wie AP-IP, Zeitzone, NTP-Server, MQTT-Topics und
Watchdog-Timeout stehen in `include/config.h`. Die Zeitzone ist auf
Europe/Zurich (`CET-1CEST,M3.5.0,M10.5.0/3`) voreingestellt.

### 3. Tests und Build

```sh
pio test -e native          # Parser-Tests auf dem PC
pio run                     # Firmware für den XIAO ESP32-C6 bauen
```

### 4. Flashen

XIAO per USB-C anschliessen. Beim ersten Flashen oder wenn der Port nicht
erkannt wird: die Taste **BOOT** gedrückt halten, kurz **RESET** drücken, BOOT
loslassen. Dann:

```sh
pio run -t upload
pio device monitor          # serieller Monitor, 115200 Baud
```

Der XIAO ESP32-C6 meldet sich über die native USB-Schnittstelle, der serielle
Monitor läuft also über denselben USB-Anschluss. Nach dem ersten Flashen sind
Updates auch per OTA möglich: `pio run -t upload --upload-port nep-gateway.local`
(mit `upload_protocol = espota` und `upload_flags = --auth=<OTA_PASSWORD>` in
`platformio.ini`).

## Wechselrichter mit dem Gateway verbinden

Der Wechselrichter muss sich mit dem Access Point des ESP32 verbinden statt mit
dem Heim-WLAN. Dazu wird er wie bei der normalen Inbetriebnahme über seinen
Konfigurationsmodus eingerichtet, nur mit den AP-Daten des Gateways:

1. Gateway einschalten und warten, bis im seriellen Monitor `AP started` steht.
2. Wechselrichter in den Konfigurationsmodus versetzen. Bei den BDM-Modellen
   geschieht das über die NEP-App (NEPViewer / „Micro Inverter Setup“) oder
   über den WLAN-Hotspot des Wechselrichters (`MI-xxxxxxxx` o. ä.): mit dem
   Handy mit diesem Hotspot verbinden und im Browser `10.10.100.254` öffnen,
   Standard-Login `admin` / `admin`.
3. Als WLAN-Netz die SSID aus `WIFI_AP_SSID` und das Passwort aus `WIFI_AP_PASS`
   eintragen und speichern. DHCP eingeschaltet lassen.
4. Nach dem Neustart des Wechselrichters erscheinen im seriellen Monitor die
   Zeilen `AP client joined: MAC ...` und `AP DHCP lease: MAC ... -> IP 192.168.4.x`.
   Kurz darauf trifft die erste Anfrage auf `POST /i.php` ein, typischerweise
   alle paar Minuten, solange die PV-Module Spannung liefern.

Der Wechselrichter funkt nur bei Sonnenlicht, nachts ist er stromlos und
verschwindet aus dem AP. Das ist normal.

**Hinweis zum Kanal:** Im AP+STA-Betrieb teilt sich der Access Point zwangsläufig
den Funkkanal der Station. Der AP folgt also immer dem Kanal des Heim-WLANs.
Wechselt der Router den Kanal, zieht der AP mit, und der Wechselrichter
verbindet sich neu.

**DNS prüfen:** Mit einem Laptop in den AP des Gateways einbuchen und
`nslookup www.nepviewer.net` ausführen. Die Antwort muss `192.168.4.1` sein.

## Mosquitto in Home Assistant einrichten

1. In Home Assistant unter *Einstellungen → Add-ons → Add-on Store* das Add-on
   **Mosquitto broker** installieren und starten.
2. Unter *Einstellungen → Personen → Benutzer* einen eigenen Benutzer für das
   Gateway anlegen, z. B. `nepgw` mit einem Passwort. Mosquitto verwendet die
   HA-Benutzer zur Anmeldung. Diese Daten gehören in `MQTT_USER` / `MQTT_PASS`.
3. Unter *Einstellungen → Geräte & Dienste* die Integration **MQTT**
   hinzufügen und mit dem Mosquitto-Add-on verbinden, falls das nicht
   automatisch geschieht. Discovery ist standardmässig aktiv.
4. Nach dem ersten gültigen Paket erscheint unter *Geräte* automatisch das
   Gerät **NEP BDM (<Seriennummer>)** mit zwölf Sensoren: AC-Leistung,
   AC-Spannung, Netzfrequenz, DC-Spannung, DC-Strom, DC-Leistung,
   Wirkungsgrad, Temperatur, Tagesertrag, Blindleistung, Fehlerzustand und
   Betriebsmodus.

### Verwendete MQTT-Topics

| Topic | Inhalt | retained |
|---|---|---|
| `nep/gateway/status` | `online` / `offline` (Last Will) | ja |
| `nep/telemetry/<serial>` | Messwerte als JSON | nein |
| `nep/raw/<serial>` | Rohpaket als Hex | nein |
| `nep/raw/invalid` | ungültige Pakete als Hex | nein |
| `homeassistant/sensor/nep_<serial>/<id>/config` | Discovery | ja |

Discovery wird beim ersten gültigen Paket, nach jedem MQTT-Reconnect und bei
`online` auf `homeassistant/status` gesendet. Ist der Broker nicht erreichbar,
antwortet das Gateway dem Wechselrichter trotzdem und sendet den letzten
Messwert nach dem Reconnect nach.

Beispiel-Telemetrie:

```json
{"ac_power_w":223.89,"ac_voltage_v":233.2,"ac_freq_hz":49.99,"dc_voltage_v":54.24,
 "dc_current_a":4.3,"dc_power_w":233.22,"efficiency_percent":96,"temperature_c":53.27,
 "daily_energy_wh":1349.6,"reactive_power_var":119.63,"status":"OK","error_state":"OK",
 "operating_mode":"Generating","version":"337.98"}
```

Der Tagesertrag (`daily_energy_wh`) ist als `total_increasing` deklariert und
eignet sich direkt für das Energie-Dashboard; er wird vom Wechselrichter
täglich auf null gesetzt.

## Statusseite

Im Heim-WLAN ist unter `http://<IP des Gateways>/` eine kleine Statusseite
erreichbar: Uhrzeit und NTP-Status, WLAN- und MQTT-Status, letzter AP-Client,
Paketzähler und die letzten Messwerte. Die IP steht im seriellen Monitor
(`STA got IP ...`) oder in der Geräteliste des Routers.

## Testen ohne Wechselrichter

```sh
python3 tools/send_test_packet.py <IP des Gateways>              # Testvektor 1
python3 tools/send_test_packet.py <IP des Gateways> --vector 2
python3 tools/send_test_packet.py <IP des Gateways> --corrupt    # erwartet HTTP 400
python3 tools/send_test_packet.py <IP des Gateways> --hex 7926...
```

Das Skript schickt das Paket so wie der Wechselrichter an `POST /i.php` und
gibt die Zeitantwort aus, z. B. `20261218073500`. Es funktioniert sowohl aus dem
Heim-WLAN als auch aus dem AP des Gateways (dort `192.168.4.1` als IP).

## Fehlersuche

### Serieller Monitor

`pio device monitor` zeigt mit Zeitstempel alles, was passiert:

- `AP started`, `AP client joined`, `AP DHCP lease`: Der Wechselrichter hat sich
  verbunden. Fehlt die Lease-Zeile, stimmt das AP-Passwort nicht oder der
  Wechselrichter ist stromlos.
- `AP DHCP advertises DNS server 192.168.4.1`: Die DHCP-Option für den
  DNS-Server ist gesetzt.
- `Request from 192.168.4.x: POST /i.php ...` samt Header-Zeilen und
  `body hex`: Jede Anfrage wird komplett geloggt. Schickt ein anderes
  Modell ein abweichendes Format, sieht man es hier.
- `Invalid packet (...): bad sum checksum`: Das Paket entspricht nicht dem
  erwarteten Format. Die Rohdaten stehen in der Zeile darüber und werden auf
  `nep/raw/invalid` veröffentlicht.
- `WARNING: time not synced`: NTP hat noch keine Zeit geliefert. Das Gateway
  antwortet trotzdem mit 200 (einstellbar über `kReplyWhenTimeUnsynced` in
  `config.h`).
- `Connect failed, state -2` bei MQTT: Broker nicht erreichbar. `state 5`
  bedeutet falscher Benutzer oder Passwort.
- `Heartbeat: ...` einmal pro Minute mit WLAN-, MQTT- und Zeitstatus,
  Anzahl AP-Clients, Paketzählern und freiem Heap.

### Rohdaten per MQTT

Mit einem MQTT-Client die Rohpakete mitlesen:

```sh
mosquitto_sub -h <broker> -u <user> -P <pass> -t 'nep/raw/#' -v
mosquitto_sub -h <broker> -u <user> -P <pass> -t 'nep/#' -v
```

Ein Rohpaket lässt sich direkt mit `tools/send_test_packet.py --hex <hex>`
wieder abspielen oder mit dem Parser in `lib/NepProtocol` untersuchen.

### Häufige Probleme

| Symptom | Ursache / Abhilfe |
|---|---|
| Wechselrichter verbindet sich, schickt aber nichts | `nslookup www.nepviewer.net` im AP prüfen, muss `192.168.4.1` liefern |
| Kein `STA got IP` | SSID/Passwort des Heim-WLANs prüfen, nur 2.4 GHz wird unterstützt |
| Gerät erscheint nicht in HA | MQTT-Integration und Discovery aktiv? Topic `homeassistant/sensor/nep_#` abonnieren |
| Zeit in der Antwort ist 1970 | NTP blockiert, NTP-Server in `config.h` anpassen |
| Gateway startet neu | Watchdog (30 s) hat zugeschlagen, Log vor dem Reset beachten |

## Paketformat

Das 45-Byte-Paket und alle abgeleiteten Werte sind in `lib/NepProtocol/NepProtocol.cpp`
dokumentiert und in `test/test_native/test_parser.cpp` mit zwei Referenzpaketen
abgesichert. Alle konstanten Felder sowie Summen- und XOR-Prüfsumme werden
geprüft; bei Abweichung gilt das Paket als ungültig.

## Lizenz

MIT
