# BuddyCam Local (pcl-buddycamlocal)

[English](README.md)

Lokale Firmware für die Buddy3D-Druckerkamera, verwaltet aus
Prusa Connect Local. Die Kamera spricht nur mit deinem eigenen Netz: keine
Hersteller-App, keine Cloud.

> **Stand: 0.5.1.** Getestet an einer Buddy3D-Kamera eines Prusa CORE One:
> Bilder über HTTP, RTSP-Video, Kopplung, Status, Einstellungen, Logs, Neustart und signierte Updates mit
> Rückfall, alles aus Connect Local und ohne API-Token. Nutzung auf eigene
> Verantwortung, siehe [Sicherheit](#sicherheit).

Es braucht zwei Teile:

- **Die Firmware** auf der microSD-Karte der Kamera. Die Original-Firmware
  im Flash der Kamera bleibt unangetastet: Karte raus, und die Kamera startet
  wie ab Werk.
- **Die Erweiterung** für Prusa Connect Local, aus dem Plugin Marketplace
  (Einstellungen → Erweiterungen) oder aus einem GitHub-Release.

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
entkoppeln; nur diese Person sieht Adresse, Einstellungen und Logs, alle
anderen mit Zugang nur den Status.
Die Kamera ruft immer selbst an; auf ihr lauscht nichts für die Verwaltung.
Protokoll: [docs/device-api.md](docs/device-api.md).

Bei mehreren Kameras listet **BuddyCam Local** in der Seitenleiste (0.5.0) sie
mit je einer Zeile; *Einstellungen* öffnet das Formular direkt dort.
*Übernehmen von* füllt es mit den Einstellungen einer anderen Kamera, zum
Prüfen und Speichern; Ausrichtung, Bild-Benutzer und Passwort bleiben die der
Kamera. Wer den Eintrag in der Seitenleiste nicht möchte, schaltet ihn auf der
Seite der Erweiterung unter *Where it shows* aus.

### Video über RTSP (0.5.0, standardmäßig aus)

`rtsp=1` in `camera.conf` oder **Video (RTSP)** in den Einstellungen der Kamera
im Tab Cameras liefert H.264-Video unter

```
rtsp://<kamera>:554/video
```

für Connect Local, Home Assistant, VLC, ffmpeg oder einen Rekorder, mit Benutzer
und Passwort der Bilder. Standard: 15 Bilder pro Sekunde bei etwa 2 Mbit/s (`rtsp_fps`,
`rtsp_kbps`), in der eingestellten Bildgröße. Höchstens zwei Zuschauer; der
Encoder läuft nur, solange jemand zuschaut. Das Video geht nur über TCP; die
meisten Player stellen sich selbst um, andere brauchen eine Einstellung wie
`-rtsp_transport tcp`. Das Video ist nicht verschlüsselt. Connect Local
zeigt es live, wenn diese Adresse als Stream der Kamera eines Druckers
eingetragen ist; ein Browser allein kann RTSP nicht abspielen.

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

1. **Erweiterung:** *BuddyCam Local* in Prusa Connect Local aus dem Plugin
   Marketplace installieren oder aus einem
   [Release](https://github.com/Gilbert-1705/pcl-buddycamlocal/releases) mit
   `prusa-connect module add github.com/gilbert-1705/pcl-buddycamlocal@<version> -from <entpacktes Release> -approve`.
   Bei der Installation die öffentlichen Routen und den Datenordner
   freigeben (siehe oben). Connect Local braucht einen Datensatz-Speicher
   (`resources.db`, z. B. SQLite).
2. **Karte:** microSD-Karte mit FAT32 formatieren und den Inhalt von
   `pcl-buddycamlocal-<version>-sdcard.zip` aus demselben Release ins
   Hauptverzeichnis kopieren. Darin liegt `buddycam/update.pub`, der
   Schlüssel, mit dem Updates geprüft werden.
3. **Einstellungen:** Im Tab **Cameras** dem Assistenten *Add a camera*
   folgen oder **Camera setup** nutzen: Die Seite erzeugt `camera.conf` mit
   denselben Prüfungen wie die Firmware. Ins Hauptverzeichnis der Karte
   speichern. Oder `camera.conf.example` nach `camera.conf` kopieren und
   mindestens `wifi_ssid`, `wifi_psk` und `still_password` eintragen; jede
   Einstellung ist in der Datei beschrieben.
4. Karte in die Kamera, neu starten und mit dem sechsstelligen Code aus dem
   Bild koppeln.

Spätere Versionen kommen als Update im Tab Cameras (`.bclup` aus einem
Release).

Logs liegen auf der Karte in `buddycam/logs/` (`boot.log`, `camd.log`) und
lassen sich im Tab Cameras abholen.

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
  signiert, nach meiner Freigabe in einem geschützten Environment; die Kamera nimmt nur Pakete an, die zum Schlüssel auf ihrer
  Karte passen und neuer sind als ihre Version.
- Details: [docs/security-notes.md](docs/security-notes.md).

## Fahrplan

1. Bilder über HTTP mit Passwort (0.1).
2. Seite zum Einrichten in Connect Local; Kopplung, Status, Einstellungen,
   Logs und Neustart aus Connect Local (0.2).
3. Signierte Updates mit Rückfall auf die vorige Version (0.3).
4. Prusa Plugin Marketplace (0.4).
5. RTSP-Video (0.5).
6. Vorschau in Connect Local, Nachtmodus.

## Danksagung

Die Details der Platine (Pins, IR-Cut-Treiber) hat zuerst das Projekt
[buddy3d-local](https://github.com/shmuelzon/buddy3d-local) herausgefunden und
veröffentlicht. Diese Firmware ist neu geschrieben; siehe
[docs/hardware.md](docs/hardware.md).

Keine Verbindung zu Prusa Research. „Buddy3D“ bezeichnet die Kamera, für die
diese Firmware gedacht ist.

## Lizenz

[MIT](LICENSE). Fremde Teile beim Bauen oder zur Laufzeit: [NOTICE](NOTICE).
