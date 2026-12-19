# NEP-Wechselrichter-Gateway auf dem Seeed XIAO ESP32-C6

Firmware für den **Seeed Studio XIAO ESP32-C6**, die einen NEP-Mikrowechselrichter
(BDM-400, BDM-600, BDM-800 und umgelabelte Varianten) **komplett lokal** ausliest, ohne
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
include/config.h               nicht geheime Konstanten (AP-IP, Topics, Zeitzone, ...)
lib/NepProtocol/               reiner C++-Parser für das 45-Byte-Paket, ohne Arduino
src/main.cpp                   setup/loop, Watchdog, OTA, Reset-Taste
src/settings.cpp               Einstellungen im NVS, Werksvorgaben
src/wifi_manager.cpp           WLAN AP+STA, DHCP-DNS-Option, Ereignis-Log
src/dns_hijack.cpp             Wildcard-DNS auf dem AP
src/http_gateway.cpp           eigener HTTP-Server: POST /i.php, Statusseite, Setup-Formular
src/time_sync.cpp              NTP und Zeitformat des Wechselrichters
src/mqtt_publisher.cpp         MQTT, Home-Assistant-Discovery, Puffer bei Ausfall
test/test_native/              Unity-Tests für den Parser (laufen auf dem PC)
tools/send_test_packet.py      schickt ein Testpaket an das Gateway
homeassistant/dashboard.yaml   fertiges Lovelace-Dashboard
homeassistant/utility_meter.yaml  Helfer für Monats-, Jahres- und Gesamtertrag
```

## Einrichtung

### 1. PlatformIO installieren

Entweder die PlatformIO-Erweiterung in VS Code oder die CLI:

```sh
python3 -m venv ~/.pio-venv
~/.pio-venv/bin/pip install platformio
export PATH=~/.pio-venv/bin:$PATH
```

### 2. Tests und Build

```sh
pio test -e native          # Parser-Tests auf dem PC
pio run                     # Firmware für den XIAO ESP32-C6 bauen
```

Zugangsdaten müssen nicht in die Firmware. Sie werden nach dem Flashen über
das Setup-Formular eingegeben (nächster Abschnitt).

### 3. Flashen

XIAO per USB-C anschliessen. Beim ersten Flashen oder wenn der Port nicht
erkannt wird: die Taste **BOOT** gedrückt halten, kurz **RESET** drücken, BOOT
loslassen. Dann:

```sh
pio run -t upload
pio device monitor          # serieller Monitor, 115200 Baud
```

Der XIAO ESP32-C6 meldet sich über die native USB-Schnittstelle, der serielle
Monitor läuft also über denselben USB-Anschluss.

### 4. Ersteinrichtung über das Setup-Formular

Nach dem ersten Start, nach einem Zurücksetzen oder nach `pio run -t erase`
läuft das Gateway im **Setup-Modus**. Im seriellen Monitor steht dann
`SETUP MODE: join AP 'nep-gateway-xxxxxx' (password 'nepgateway')`.

1. Mit Laptop oder Handy mit dem WLAN `nep-gateway-xxxxxx` verbinden,
   Passwort `nepgateway`. Die sechs Zeichen stammen aus der MAC-Adresse des
   Boards.
2. Im Browser `http://192.168.4.1/` öffnen. Jede andere Adresse leitet im
   Setup-Modus ebenfalls dorthin um.
3. Eintragen:
   - **Home WiFi**: SSID und Passwort des Heim-WLANs (nur 2.4 GHz)
   - **Access point**: SSID und Passwort, mit denen sich der Wechselrichter
     verbindet. Vorgabe ist `nep-gateway-xxxxxx` / `nepgateway`, kann so
     bleiben, sollte aber ein eigenes Passwort bekommen (mindestens 8 Zeichen).
   - **MQTT broker**: Adresse von Home Assistant, Port 1883, Benutzer und
     Passwort (siehe Mosquitto-Abschnitt). Leerer Host schaltet MQTT ab.
   - **OTA password**: Passwort für Updates über WLAN, leer lassen schaltet
     OTA ab.
4. **Save and restart** klicken. Das Gateway startet neu, verbindet sich mit
   dem Heim-WLAN und holt die Zeit per NTP.

Die Einstellungen liegen im NVS-Bereich des Flash und überleben ein normales
Firmware-Update per `pio run -t upload`. Zugangsdaten werden nie in die
Firmware eingebaut.

**Tippfehler-Absicherung:** Das Formular bleibt unter `http://192.168.4.1/config`
(und unter der IP im Heim-WLAN) erreichbar, bis das Gateway zum ersten Mal
erfolgreich im Heim-WLAN **und** beim MQTT-Broker angemeldet war. Ist kein
Broker eingetragen, genügt das WLAN. Klappt etwas nicht, zeigt die
Statusseite den Grund (z. B. `unauthorized (check user/password)`) und einen
Link zum Formular. Nach der ersten erfolgreichen Verbindung ist das Formular
gesperrt und antwortet mit 404. So braucht es kein Admin-Passwort: Wer das
Gateway umkonfigurieren will, braucht physischen Zugriff auf die BOOT-Taste.

**Zurücksetzen:** Im laufenden Betrieb die Taste **BOOT** drei Sekunden
gedrückt halten (nicht beim Einschalten, dann landet der Chip im
USB-Bootloader). Das Log meldet `Settings erased`, das Gateway startet im
Setup-Modus. Alternativ löscht `pio run -t erase` den gesamten Flash.

Weitere Einstellungen wie AP-IP, Zeitzone, NTP-Server, MQTT-Topics,
Watchdog-Timeout und WLAN-Sendeleistung (`kWifiTxPower`, Standard 20 dBm)
stehen in `include/config.h`. Die Zeitzone ist auf Europe/Zurich
(`CET-1CEST,M3.5.0,M10.5.0/3`) voreingestellt. Die Sendeleistung gilt für AP
und Station gemeinsam; sie zu senken verkleinert die Reichweite des AP,
schwächt aber auch die Verbindung zum Router und ändert nichts daran, wie
gut der Wechselrichter empfangen wird.

### 5. Updates per OTA

Ist ein OTA-Passwort gesetzt, lassen sich Updates über das Heim-WLAN
einspielen, ohne USB-Kabel:

```sh
pio run -t upload --upload-port <IP des Gateways> --upload-protocol espota --upload-flags --auth=<OTA-Passwort>
```

Statt der IP geht auch `nep-gateway.local`, wenn mDNS im Netz funktioniert.
Während des Updates ist der Watchdog ausgesetzt, danach startet das Gateway
neu. Ohne OTA-Passwort ist OTA abgeschaltet.

## Wechselrichter mit dem Gateway verbinden

Der Wechselrichter muss sich mit dem Access Point des ESP32 verbinden statt mit
dem Heim-WLAN. Dazu wird er wie bei der normalen Inbetriebnahme über seinen
Konfigurationsmodus eingerichtet, nur mit den AP-Daten des Gateways. Die
Ersteinrichtung des Gateways (Setup-Formular) muss vorher abgeschlossen sein,
damit es dem Wechselrichter die Uhrzeit liefern kann.

### Vorbereitung

- Gateway läuft, Statusseite erreichbar, `AP started` im Log.
- SSID und Passwort des Gateway-AP bereithalten (Abschnitt *Access point* im
  Setup-Formular, Vorgabe `nep-gateway-xxxxxx`).
- Handy oder Laptop mit WLAN und Browser. Die NEPViewer-App ist nicht nötig.
- Die *AP Number* vom Typenschild des Wechselrichters (acht Zeichen unter dem
  Barcode), sie ist Teil des Hotspot-Namens.
- Tageslicht: Der Wechselrichter wird nur von den PV-Modulen versorgt. Ohne
  Sonne ist er stromlos und lässt sich nicht konfigurieren.

### Ablauf beim BDM-600

Laut NEP-Handbuch („BDM-600WiFi Installation User Manual“, Abschnitt
*Monitoring Configuration*) ist der Konfigurationsmodus des Wechselrichters
genau dann aktiv, wenn **DC anliegt und AC getrennt ist**. Wurde AC
versehentlich angeschlossen, müssen AC und DC getrennt werden, damit der
Wechselrichter seinen Zustand vergisst. Daraus ergibt sich diese
Reihenfolge:

1. **AC aus**: Netzstecker des Wechselrichters ziehen bzw. die Sicherung
   ausschalten. Immer zuerst AC, dann erst DC.
2. **DC aus**: Die MC4-Stecker der PV-Module abziehen. Nie unter Last
   trennen; das Modul vorher abdecken hilft. Kurz warten, bis die LED
   erloschen ist.
3. **DC ein**: PV-Module wieder anstecken. Die LED blinkt jetzt **rot** im
   Zwei-Sekunden-Takt. Das ist in diesem Schritt normal und kein Defekt:
   Ohne AC fehlt dem Wechselrichter das Netz, er kann nicht einspeisen und
   hat noch keine WLAN-Verbindung. Genau so beschreibt es die
   Beltrona-Kurzanleitung zum BDM-600 („Rot: BDM produziert keinen Strom und
   hat keine Verbindung zum WiFi oder Gateway“). Etwa eine Minute warten,
   dann öffnet der Wechselrichter seinen eigenen WLAN-Hotspot
   `MI-xxxxxxxx`. Die acht Zeichen sind die *AP Number*, sie steht unter dem
   Barcode auf dem Typenschild. Das Hotspot-Passwort ist `12345678`. Der
   Hotspot bleibt, solange DC anliegt und AC getrennt ist.
4. **Verbinden**: Mit Handy oder Laptop mit dem Hotspot `MI-xxxxxxxx`
   verbinden (Passwort `12345678`). Die NEP-App ist dafür nicht nötig, der
   Browser-Weg aus dem Handbuch reicht und passt besser zum lokalen Gateway:
   - Im Browser `http://10.10.100.254/` öffnen, ausdrücklich mit `http://`,
     nicht `https://`. Fragt die Seite nach einem Login, lauten Benutzername
     und Passwort `admin` / `admin` (Werkseinstellung des WLAN-Moduls).
   - Über *Search* die SSID des Gateway-AP wählen oder SSID und AP-Passwort
     von Hand eintragen, jeweils mit OK bestätigen. Nur 2.4 GHz wird
     unterstützt, der Gateway-AP erfüllt das.
   - Handy-Tipp: Manche Android-Geräte wechseln automatisch zurück ins
     Heim-WLAN, weil der Hotspot kein Internet hat. Dann in den
     WLAN-Einstellungen „trotzdem verbunden bleiben“ wählen oder kurz die
     mobilen Daten ausschalten.

   Alternativ geht es auch mit der NEPViewer-App (NEP-Tech-Note „Configuring
   BDM WiFi“): dort *WiFi Configuration* wählen, SSID und Passwort des
   Gateway-AP eintragen, Handy mit dem Hotspot verbinden, zur App zurück und
   warten, bis der Wechselrichter neu gestartet ist. Die Prüfschritte am
   Ende (Verbindung zur NEP-Cloud, Konto) schlagen beim lokalen Gateway
   erwartbar fehl und können übersprungen werden.
5. **AC ein**: Netzstecker wieder einstecken bzw. Sicherung einschalten. Laut
   Handbuch ist das WLAN danach verbunden. Die LED wechselt zuerst auf
   orange (speist ein, noch keine Verbindung) und nach einigen Minuten auf
   grün (speist ein und ist mit dem Gateway verbunden). Beltrona nennt dafür
   etwa 10 Minuten, NEP gibt an, dass die Datenübertragung erst nach etwa
   20 Minuten beginnt. Der erste `POST /i.php` am Gateway kann also
   entsprechend auf sich warten lassen.

   LED-Farben im Überblick (NEP-Handbuch und Beltrona-Kurzanleitung):

   | LED | Bedeutung |
   |---|---|
   | Rot blinkend | Keine Einspeisung, keine WLAN-Verbindung. Normal ohne AC, also während der Einrichtung. Bleibt es nach *AC ein* rot, Netzspannung und Verkabelung prüfen. |
   | Rot dauerhaft | Erdschlussfehler (GFDI). Anlage prüfen lassen. |
   | Orange blinkend | Einspeisung läuft, aber keine Verbindung zum WLAN/Gateway. |
   | Grün blinkend | Einspeisung läuft und Verbindung zum Gateway steht. |

### Erfolgskontrolle

Auf der Statusseite oder im seriellen Monitor:

- `AP client joined: MAC ...` und `AP DHCP lease: MAC ... -> IP 192.168.4.x`:
  Der Wechselrichter ist im AP. Unter *AP clients* steht seine Signalstärke;
  besser als -70 dBm ist gut.
- `Request from 192.168.4.x: POST /i.php` mit `body hex`: Die erste
  Datensendung, typischerweise innerhalb weniger Minuten, danach in
  regelmässigen Abständen, solange die Module Spannung liefern.
- `Serial xxxxxxxx: ... W AC` und `Published HA discovery`: Die Werte sind in
  Home Assistant.

Erscheint kein Client im AP: Reihenfolge wiederholen (AC aus, DC aus, DC
ein) und prüfen, ob im Wechselrichter wirklich die SSID des Gateways steht
und das Passwort stimmt. Der Hotspot `MI-...` ist nur bei getrenntem AC
aktiv.

Nachts ist der Wechselrichter stromlos und verschwindet aus dem AP. Das ist
normal, am Morgen verbindet er sich von selbst wieder.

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
   HA-Benutzer zur Anmeldung. Diese Daten gehören ins Setup-Formular unter
   *MQTT broker*.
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
| `nep/gateway/version` | Firmware-Version und Build-Zeit | ja |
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
{"online":true,"ac_power_w":125.43,"bus_voltage_v":349.14,"ac_freq_hz":49.66,"dc_voltage_v":31.87,
 "dc_current_a":4.1,"dc_current_1_a":2.2,"dc_current_2_a":1.9,"dc_power_w":130.65,
 "efficiency_percent":96,"temperature_c":29.28,"daily_energy_wh":31.39,
 "reactive_power_var":-40.94,"status":"OK","error_state":"OK","operating_mode":"Generating",
 "version":"353.33","model":"BDM-600/800 (dual input)","gateway_id":"00000f0f0f0f0000"}
```

Die Schlüssel `dc_current_1_a` und `dc_current_2_a` gibt es nur bei Modellen
mit zwei DC-Eingängen (BDM-600/800). Was die einzelnen Werte bedeuten und wie
verlässlich sie sind, steht im Abschnitt [Paketformat](#paketformat).

Der Tagesertrag (`daily_energy_wh`) ist als `total_increasing` deklariert und
eignet sich direkt für das Energie-Dashboard; er wird vom Wechselrichter
täglich auf null gesetzt.

## Statusseite

Im Heim-WLAN und im AP ist unter `http://<IP des Gateways>/` (nur http, kein
https) eine kleine
Statusseite erreichbar: Uhrzeit und NTP-Status, WLAN- und MQTT-Status mit
Klartext-Fehlerursache, die verbundenen AP-Clients mit Signalstärke (RSSI,
praktisch beim Aufstellen: besser als -70 dBm ist gut, schlechter als -80 dBm
wird unzuverlässig), letzter AP-Client, Paketzähler, die letzten Messwerte
und die letzten 40 Log-Zeilen (ohne die HTTP-Header-Dumps, die nur auf dem
seriellen Monitor erscheinen). Die Seite aktualisiert sich alle 10 Sekunden.
Solange WLAN oder MQTT noch nie erfolgreich waren, verlinkt sie auf das
Setup-Formular. Die IP steht im seriellen Monitor
(`STA got IP ...`) oder in der Geräteliste des Routers.

## Dashboard in Home Assistant

In `homeassistant/dashboard.yaml` liegt ein fertiges Dashboard mit
Standardkarten (ohne HACS): Leistungs-Gauge, Tages-, Monats-, Jahres- und
Gesamtertrag, Betriebsart, Strom je Eingang, Verlaufsgrafiken, Ertrag pro Tag
und pro Monat als Balken, ein Hinweis, wenn der Wechselrichter offline ist, und
eine Warnung bei Störung.

Einrichten: *Einstellungen → Dashboards → Dashboard hinzufügen → Neues
Dashboard von Grund auf*, dann öffnen, *Bearbeiten → ⋮ → Raw-Konfigurationseditor*,
den Inhalt der Datei einfügen und speichern. Vorher `30ca0390` in der Datei
durch die eigene Seriennummer ersetzen (steht auf der Statusseite des
Gateways). Die Entitäts-IDs folgen dem Schema
`sensor.nep_bdm_<serial>_<sensorname>`; die tatsächlichen IDs stehen unter
*Einstellungen → Geräte → NEP BDM (<serial>)*.

Die Karte *Wechselrichter offline* erscheint, sobald der Binärsensor
`Inverter Online` aus ist (siehe [Nachts und bei Ausfall](#nachts-und-bei-ausfall)).

Für das Energie-Dashboard von HA eignet sich `Daily Energy` als
Solarproduktion (*Einstellungen → Dashboards → Energie → Solarmodule*). Das
Energie-Dashboard zeigt damit von sich aus Tages-, Wochen-, Monats- und
Jahreswerte.

### Monats-, Jahres- und Gesamtertrag

Der Wechselrichter meldet nur den Tagesertrag. Die Kacheln *Dieser Monat*,
*Dieses Jahr* und *Gesamt* im Dashboard brauchen deshalb drei
Utility-Meter-Helfer in HA, die aus dem Tageszähler weiterzählen. Der Block
dafür steht in `homeassistant/utility_meter.yaml`: in die `configuration.yaml`
übernehmen (Seriennummer anpassen) und HA neu starten. Alternativ die drei
Helfer unter *Einstellungen → Geräte & Dienste → Helfer → Utility Meter*
anlegen, mit den Namen `NEP Ertrag Monat`, `NEP Ertrag Jahr` und
`NEP Ertrag Total`, Quelle `Daily Energy`, Zyklus monatlich, jährlich bzw.
keiner. Die Entitäts-IDs lauten dann `sensor.nep_ertrag_monat`,
`sensor.nep_ertrag_jahr` und `sensor.nep_ertrag_total`.

Die Zähler beginnen bei 0, wenn sie angelegt werden; der nächtliche Reset des
Tageszählers wird korrekt als neuer Tag erkannt. Sie zählen in Wh. Wer kWh
sehen will, stellt die Anzeigeeinheit in den Einstellungen der jeweiligen
Entität um. Wer die Helfer nicht anlegt, löscht die drei Kacheln aus dem
Dashboard. Die Balkengrafik *Ertrag pro Monat* braucht keinen Helfer, sie
kommt aus den Langzeitstatistiken des Tageszählers.

## Nachts und bei Ausfall

Der Wechselrichter wird von den Modulen versorgt. Nachts ist er stromlos,
verlässt das WLAN und schickt keine Pakete. Damit HA dann nicht bis zum Morgen
die letzte Leistung anzeigt, meldet das Gateway nach 12 Minuten ohne Paket
(zwei verpasste Sendungen) einmalig einen Offline-Zustand:

| Wert | nachts / bei Ausfall |
|---|---|
| `Inverter Online` (Binärsensor) | aus |
| Leistung, DC-Ströme, DC-Spannung, DC-Leistung, Wirkungsgrad, Blindleistung | 0 |
| Busspannung, Netzfrequenz, Temperatur, `Operating Mode` | unbekannt (Kacheln im Dashboard werden grau) |
| `Daily Energy` | bleibt auf dem letzten Wert (kein Reset der Statistik) |

**AC kurz ziehen** (etwa um die Steckdose umzustecken) kostet tagsüber rund
20 Minuten Daten, mehr nicht. Beobachtet am 19.12.2026 mit dem BDM-600, AC
war nur wenige Sekunden weg: Der Wechselrichter sendete zunächst weiter,
verliess etwa 6 Minuten später den Gateway-AP und öffnete seinen
Konfigurations-Hotspot `MI-...`, obwohl AC längst wieder anlag. Nach weiteren
15 Minuten kam er von selbst zurück und sendete wieder, der Tageszähler lief
dabei weiter. Das Gateway meldete HA dazwischen planmässig „offline“. Die
gespeicherten WLAN-Einstellungen bleiben in jedem Fall erhalten; nichts
anfassen, nicht mit dem Hotspot verbinden, einfach warten. Abends nach
Sonnenuntergang ist Umstecken folgenlos, weil der Wechselrichter dann ohnehin
aus ist.

Mit dem ersten Paket am Morgen ist alles wieder live. Der Tageszähler des
Wechselrichters beginnt dann von vorn, was HA als neuen Tag erkennt. Die
Wartezeit steht in `include/config.h` (`kInverterSilentAfterMs`). Im Log
erscheint `No packet from inverter ... publishing offline telemetry` bzw.
`Inverter ... is back`.

## Testen ohne Wechselrichter

```sh
python3 tools/send_test_packet.py <IP des Gateways>              # Testvektor 1
python3 tools/send_test_packet.py <IP des Gateways> --vector 2
python3 tools/send_test_packet.py <IP des Gateways> --vector 3     # BDM-600 (zwei Eingänge)
python3 tools/send_test_packet.py <IP des Gateways> --corrupt    # erwartet HTTP 400
python3 tools/send_test_packet.py <IP des Gateways> --hex 7926...
```

Das Skript schickt das Paket so wie der Wechselrichter an `POST /i.php` und
gibt die Zeitantwort aus, z. B. `20261218073500`. Es funktioniert sowohl aus dem
Heim-WLAN als auch aus dem AP des Gateways (dort `192.168.4.1` als IP).

## Fehlersuche

### Statusseite

Der schnellste Blick: `http://<IP des Gateways>/` zeigt den MQTT-Zustand im
Klartext und die letzten Log-Zeilen, auch ohne USB-Kabel.

### Serieller Monitor

`pio device monitor` zeigt mit Zeitstempel alles, was passiert, inklusive der
kompletten HTTP-Header jeder Anfrage:

- `SETUP MODE: ...`: Es sind keine Zugangsdaten gespeichert, siehe
  Ersteinrichtung. `Loaded settings from NVS (provisioned: no)` heisst,
  die Daten sind da, aber das Heim-WLAN wurde noch nie erreicht.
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
- Die erste Zeile nach dem Start nennt die Firmware-Version, z. B.
  `NEP gateway v1.0-3-g967dbd5 (built 2026-12-18T09:40)`. Die Version kommt
  aus `git describe`, ein `-dirty` am Ende heisst, der Build enthielt nicht
  committete Änderungen. Mit `git tag v1.0` bekommt sie einen lesbaren Namen.
  Dieselbe Angabe steht auf der Statusseite und auf `nep/gateway/version`.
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
| Wechselrichter verbindet sich, schickt aber nichts | Nach dem Einstecken von AC bis zu 20 Minuten warten, danach kommt alle 5 Minuten ein Paket. Sonst `nslookup www.nepviewer.net` im AP prüfen, muss `192.168.4.1` liefern |
| `Invalid packet ... bad sync marker` o. ä. | Unbekanntes Modell oder abweichende Firmware. Rohdaten aus dem Log bzw. `nep/raw/invalid` als Issue melden |
| Werte unplausibel (z. B. 500 A DC-Strom) | Modell wurde falsch erkannt. `kInverterModel` in `config.h` auf `SingleInput` oder `DualInput` festlegen |
| Kein `STA got IP` | SSID/Passwort des Heim-WLANs prüfen, nur 2.4 GHz wird unterstützt. Solange es nie geklappt hat, ist das Formular unter `192.168.4.1/config` noch offen |
| Setup-Seite liefert 404 | Gateway ist bereits eingerichtet. BOOT im Betrieb 3 s halten setzt zurück |
| Gerät erscheint nicht in HA | MQTT-Integration und Discovery aktiv? Topic `homeassistant/sensor/nep_#` abonnieren |
| Zeit in der Antwort ist 1970 | NTP blockiert, NTP-Server in `config.h` anpassen |
| Gateway startet neu | Watchdog (30 s) hat zugeschlagen, Log vor dem Reset beachten |

## Paketformat

Das 45-Byte-Paket und alle abgeleiteten Werte sind in `lib/NepProtocol/NepProtocol.cpp`
dokumentiert und in `test/test_native/test_parser.cpp` mit Referenzpaketen
abgesichert (zwei vom BDM-400, ein echtes vom BDM-600, eines vom BDM-800).
Signatur, Längen, Sync-Marker sowie Summen- und XOR-Prüfsumme werden geprüft;
bei Abweichung gilt das Paket als ungültig.

### Modelle

Der Rahmen ist bei allen Modellen gleich, die Skalierung nicht. Das Gateway
erkennt das Modell an den acht Bytes „Gateway-ID“ (Offset 5–12):

| Gateway-ID | Modell | Leistung | DC-Strom | Tagesertrag |
|---|---|---|---|---|
| `ffffffffffffffff` | BDM-400 (ein Eingang) | Rohwert / 100 | u16 BE / 10 | Rohwert / 5 |
| `00000f0f0f0f0000` | BDM-600 / BDM-800 (zwei Eingänge) | Rohwert / 78.54 (25·π) | je ein Byte pro Eingang, / 10 | Rohwert × 0.2308 |

Die BDM-400-Skalierung stammt von [Nic0w/nep-local-gw](https://github.com/Nic0w/nep-local-gw).
Die Skalierung für zwei Eingänge wurde im Fork
[cronnelly/nep-local-gw](https://github.com/cronnelly/nep-local-gw) an einem
BDM-800 gegen einen Referenzzähler (Shelly) kalibriert; der BDM-600-Bridge
[BlinxFox/nep-gw](https://github.com/BlinxFox/nep-gw) verwendet mit / 78.6
denselben Leistungsfaktor. Für den BDM-600 ist die Kalibrierung also plausibel,
aber nicht mit einem eigenen Zähler bestätigt. Wer einen Zähler an der
Steckdose hat, kann `ac_power_w` damit vergleichen. Mit `kInverterModel` in
`config.h` lässt sich die Erkennung übersteuern.

Der Zustands-Byte-Wert `0x05` bedeutet beim BDM-600/800 „Generating“, beim
BDM-400 „Active Standby“.

### Was die Werte bedeuten

- **AC-Leistung, Frequenz, Temperatur, Tagesertrag**: direkt aus dem Paket,
  mit obiger Skalierung.
- **Interne Busspannung** (`bus_voltage_v`): Offset 27–28 / 25.6. In älteren
  Projekten als „AC-Netzspannung“ bezeichnet, das stimmt aber nur zufällig in
  einem schmalen Leistungsbereich des BDM-400. Beim BDM-600 am 230-V-Netz liegt
  der Wert um 350 V, das ist der DC-Zwischenkreis des Wechselrichters. Die
  echte Netzspannung steht nicht im Paket.
- **DC-Strom**: beim BDM-600/800 pro Eingang ein Byte in 0.1 A, dazu die Summe.
- **DC-Spannung, DC-Leistung, Wirkungsgrad**: nicht im Paket enthalten,
  sondern aus AC-Leistung und DC-Strom mit angenommenen 96 % Wirkungsgrad
  zurückgerechnet (Formel von Nic0w für den BDM-400). Beim BDM-600/800 sind
  diese drei Werte entsprechend nur Schätzwerte.
- **Blindleistung** (`reactive_power_var`): Offset 41–42 als i16 / 100. Mehrere
  Projekte bezweifeln, dass es wirklich Blindleistung ist (negative Werte bei
  offenem Relais). Nur als Diagnosewert betrachten.
- **Gateway-ID und Modell** werden im JSON mitgeliefert, damit sich abweichende
  Geräte erkennen lassen.

## Lizenz

MIT
