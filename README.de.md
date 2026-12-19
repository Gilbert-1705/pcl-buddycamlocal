# BuddyCam Local (pcl-buddycamlocal)

[English](README.md)

Lokale Firmware für die Buddy3D-Druckerkamera, verwaltet aus
Prusa Connect Local. Die Kamera spricht nur mit deinem eigenen Netz: keine
Hersteller-App, keine Cloud.

> **Stand: frühe Entwicklung (0.1.2, privat).** Die Firmware liefert
> JPEG-Bilder über HTTP mit Passwort; eine Seite in Connect Local füllt ihre
> Einstellungsdatei aus. 0.1.0 lief auf einer Kamera (WLAN, Bilder,
> Passwort); 0.1.1/0.1.2 beheben deren Log- und Farbprobleme; auf einer
> Kamera noch nicht bestätigt. Kopplung mit Connect Local, an die
> Kamera gesendete Einstellungen und signierte Updates folgen (siehe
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
Herunterladen an und zeigt die Bildadresse für Zeitraffer und Bed Guard. Sie
läuft ganz im Browser: kein Prozess, keine Rechte, nichts wird gesendet oder
gespeichert.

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
- Details: [docs/security-notes.md](docs/security-notes.md).

## Fahrplan

1. **Bilder über HTTP mit Passwort** (diese Version).
2. Seite zum Einrichten in Connect Local (diese Version). Danach: Kopplung
   (Code im Kamerabild), Status und Einstellungen aus Connect Local.
3. Vorschau in Connect Local, Nachtmodus.
4. Signierte Updates mit Rückfall auf die vorige Version.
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
