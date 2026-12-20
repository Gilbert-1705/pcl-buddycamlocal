# BuddyCam Local (pcl-buddycamlocal)

[English](README.md)

Lokale Firmware für die Buddy3D-Druckerkamera, verwaltet aus
Prusa Connect Local. Die Kamera spricht nur mit deinem eigenen Netz: keine
Hersteller-App, keine Cloud.

> **Stand: frühe Entwicklung (0.2.2, privat).** Die Firmware liefert
> JPEG-Bilder über HTTP mit Passwort und meldet sich bei Connect Local:
> Kopplung mit einem Code im Bild, Status, Einstellungen, Logs und Neustart
> aus dem Tab „Cameras“, ohne API-Token. Das alles lief schon auf einer
> Kamera (0.2.0 und 0.2.1). Signierte Updates folgen (siehe
> [Fahrplan](#fahrplan)).

## So funktioniert es

- Alles liegt auf der microSD-Karte. Das Startskript der Kamera führt
  `lp_app.sh` von der Karte statt der Original-App aus. In den Flash der
  Kamera wird nichts geschrieben: Karte raus, neu starten, und die Kamera ist
  im Werkszustand.
- `lp_app.sh` verbindet das WLAN, stellt die Uhr und hält `camd` am Laufen.
- `camd` nimmt nur dann ein Bild auf, wenn eins angefragt wird: Sensor → ISP →
  Hardware-JPEG-Encoder. Anfragen kurz nacheinander teilen sich ein Bild.

## Bilder

```
GET http://<kamera>/still      (HTTP Basic: still_user / still_password)
```

Ein JPEG je Anfrage, standardmäßig 1920×1080 (rund 80 KB bei Qualität 80).
Ohne `still_password` bleibt der Bildserver aus. Falsche Zugangsdaten
beantwortet er nach kurzer Verzögerung mit 401, mehr als
`still_max_clients` gleichzeitige Verbindungen mit 503.

Programme mit Schnappschuss-Adresse funktionieren ohne Änderung, z. B. die
Connect-Local-Erweiterungen Zeitraffer und Bed Guard:

```
camera_url = http://camera:<still_password>@<kamera>/still
```

## Seite in Connect Local

Die Erweiterung in [`extension/`](extension/README.md) ergänzt Prusa Connect
Local um **Einstellungen → Erweiterungen → BuddyCam Local → Kamera
einrichten**. Sie füllt `camera.conf` mit denselben Prüfungen aus, die die
Firmware anwendet, erzeugt ein zufälliges Bild-Passwort, bietet die Datei zum
Herunterladen an und zeigt die Bildadresse für Zeitraffer und Bed Guard. Diese
Seite läuft ganz im Browser: nichts, was dort eingetippt wird, wird gesendet
oder gespeichert.

Mit `pcl_url` und `pcl_pin` (oder einer CA-Datei) in `camera.conf` (Firmware 0.2.1) meldet sich die
Kamera alle 10 Sekunden über geprüftes TLS bei Connect Local; ein API-Token
ist nicht nötig. Der Tab **Cameras** listet sie, sein Assistent („Kamera
hinzufügen“) führt durch Einstellungsdatei, Netzwerk, Start, Bild und Code:
Gekoppelt wird mit dem sechsstelligen Code, der in ihr Bild eingeblendet
ist. Danach kann die Person, die sie
gekoppelt hat, die Bildeinstellungen ändern, sie neu starten oder
entkoppeln; alle mit Zugang sehen ihren Status und können die Logs holen.
Die Kamera ruft immer selbst an; auf ihr lauscht nichts für die Verwaltung.
Protokoll: [docs/device-api.md](docs/device-api.md).

### Updates (0.3.0)

Wer eine Kamera gekoppelt hat, kann im Tab Cameras ein signiertes Update
(`.bclup`, aus einem GitHub-Release) für sie hochladen. Die Kamera prüft die
Signatur mit `buddycam/update.pub` auf ihrer Karte, behält die vorige
Version und kehrt zu ihr zurück, wenn die neue Connect Local nicht innerhalb
von drei Minuten erreicht. **Geht ein Update auf eine Weise schief, die das
nicht abfängt, muss die Karte heraus und am Computer neu beschrieben
werden.** Updates, die das Startskript ersetzen, sind riskanter; die Seite
weist vorher darauf hin. Kameras mit 0.2.x brauchen 0.3.0 einmal per Karte.
Details: [docs/updates.md](docs/updates.md).

Connect Local braucht dafür einen Datensatz-Speicher (`resources.db`, z. B.
SQLite), wie andere Erweiterungen, die Daten ablegen. Bei der Installation
die öffentlichen Routen der Erweiterung freigeben (`/device/v1/hello`,
`state`, `log`, seit 0.3.0 auch `update/chunk` und `update/result`): Die Kameras haben kein Konto und weisen sich mit dem
Schlüssel aus, mit dem sie gekoppelt wurden.

## Installation

1. microSD-Karte mit FAT32 formatieren.
2. Bauen (unten) und den Inhalt von `firmware/out/sdcard/` in das
   Hauptverzeichnis der Karte kopieren.
3. `camera.conf` auf der Seite in Connect Local erzeugen und ins
   Hauptverzeichnis der Karte speichern, oder `camera.conf.example` nach
   `camera.conf` kopieren und mindestens `wifi_ssid`, `wifi_psk` und
   `still_password` eintragen. Jede Einstellung ist in der Datei beschrieben.
4. Karte in die Kamera stecken und neu starten.

Logs liegen auf der Karte in `buddycam/logs/` (`boot.log`, `camd.log`).

Keine Update-Dateien des Herstellers (`*_update_ota.tar`) auf die Karte
legen: Das Original-Startskript würde sie installieren.

## Bauen

Braucht Linux x86-64 mit `git`, `make` und einem C-Compiler (für die
Host-Tests).

```sh
make -C firmware test     # Host-Tests, ohne Kamera
make -C firmware sdcard   # lädt beim ersten Mal ~370 MB, Ergebnis in firmware/out/sdcard/
```

Cross-Toolchain und Rockit/rkaiq-Header kommen aus einem schlanken Checkout
des [Luckfox Pico SDK](https://github.com/LuckfoxTECH/luckfox-pico) an einem
festen Commit nach `firmware/.sdk/` (nicht Teil des Repos). Zur Laufzeit
nutzt `camd` die Rockchip-Bibliotheken der Kamera selbst.

## Sicherheit

- Das Bildpasswort geht per HTTP Basic über einfaches HTTP. Wer deinen
  WLAN-Verkehr mitlesen kann, kann es lesen. Nimm ein Passwort, das du
  nirgends sonst nutzt, und wenn möglich ein eigenes Netz für Kameras.
- `camera.conf` enthält WLAN- und Bildpasswort im Klartext auf der Karte.
  Die Karte gehört nur dir.
- Kein Fernzugang: kein SSH, kein Telnet.
- Connect Local wird nur über TLS mit festgelegtem Zertifikat oder deiner CA
  erreicht; aus dem Netz lassen sich nur Bildeinstellungen ändern, WLAN und
  Netz bleiben auf der Karte.
- Der Schlüssel der Kamera liegt auf der Karte. Geht die Karte verloren:
  Kamera auf der Seite entkoppeln, dann ist der Schlüssel darauf wertlos.
- Die Routen der Kameras in Connect Local sind öffentlich (ohne Konto). Vor
  der Kopplung können sie nur um Kopplung bitten, höchstens 8 Kameras
  gleichzeitig, und von ihnen wird nichts gespeichert. Connect Local gehört
  ins eigene Netz.
- Updates werden bei einem veröffentlichten Release in GitHub Actions
  signiert; die Kamera nimmt nur Pakete an, die zum Schlüssel auf ihrer
  Karte passen und neuer sind als ihre Version.
- Details: [docs/security-notes.md](docs/security-notes.md).

## Fahrplan

1. **Bilder über HTTP mit Passwort** (diese Version).
2. Seite zum Einrichten in Connect Local; Kopplung, Status, Einstellungen,
   Logs und Neustart aus Connect Local (diese Version).
3. Vorschau in Connect Local, Nachtmodus.
4. Signierte Updates mit Rückfall auf die vorige Version (0.3.0).
5. RTSP-Video.

## Danksagung

Die Details der Platine (Pins, IR-Cut-Treiber) hat zuerst das Projekt
[buddy3d-local](https://github.com/shmuelzon/buddy3d-local) herausgefunden und
veröffentlicht. Diese Firmware ist neu geschrieben; siehe
[docs/hardware.md](docs/hardware.md).

Keine Verbindung zu Prusa Research. „Buddy3D“ bezeichnet die Kamera, für die
diese Firmware gedacht ist.

## Lizenz

[MIT](LICENSE). Fremde Teile beim Bauen oder zur Laufzeit: [NOTICE](NOTICE).
