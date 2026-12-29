# C-LightSync

AirPlay 2 to WLED Bridge für den ESP32-S3 N16R8. Der Empfänger analysiert Musik digital und sendet Audio-Sync-Daten an WLED. Der ESP braucht keinen Lautsprecher, DAC und kein Mikrofon. JBL Crown Edition ist ein separates Projekt.

## Status und Lizenz

Diese Version enthält den ESP32-S3-Quellcode (Entwicklungsstand). Die Container-Variante ist noch nicht Teil dieses Repositories. Eine vorgefertigte Firmware wird hier nicht angeboten; bitte mit eigenen Zugangsdaten bauen.

Die AirPlay-Empfangsschicht basiert auf dem nichtkommerziell lizenzierten ESPHome-Port [henriklied/esphome-airplay2, Stand 27.11.2026](https://github.com/henriklied/esphome-airplay2/tree/d685a40e25abf010cbf644c0ce03ce0118b7175a). Seine [Lizenz](https://github.com/henriklied/esphome-airplay2/blob/d685a40e25abf010cbf644c0ce03ce0118b7175a/LICENSE) und die Urheberhinweise bleiben erhalten. Das ursprüngliche Projekt [rbouteiller/airplay-esp32](https://github.com/rbouteiller/airplay-esp32) verwendet seit 20.09.2026 GPL-3.0-or-later mit einer zusätzlichen Ausnahme; die hier verwendete Portierung wird nicht automatisch umlizenziert. Es gelten die [Lizenz dieses Repositories](LICENSE) und die [Hinweise zu Drittkomponenten](docs/PORT-NOTICES.md). Nur nichtkommerzielle Nutzung und Weitergabe.

## Inbetriebnahme

1. Einen separaten **ESP32-S3 N16R8** mit 16 MB Flash und 8 MB Octal-PSRAM per USB verbinden.
2. Eigenen Build erstellen oder die lokale Factory-Datei verwenden. Die 16-MB-Partitionierung ist Teil der Factory-Datei.
3. WLAN über den ESPHome-Einrichtungs-Access-Point oder Improv über USB einrichten. Das Zugangspasswort steht lokal in `config/secrets.yaml`.
4. Im LAN `http://c-lightsync-<MAC-Endung>.local/` oder die per DHCP vergebene IPv4-Adresse öffnen. Das Dashboard ist auf dem normalen HTTP-Port ohne Anmeldung erreichbar.
5. Die WLED-Geräte per Suche oder IPv4 hinzufügen und einer Lichtzone zuweisen. In WLED Audio Reactive und **Receive** für den Port der Zone aktivieren. Für Crown und Candyman getrennte Ports einstellen.
6. Ein Preset wählen und C-LightSync zu den AirPlay-2-Zielen auf dem iPhone hinzufügen. Das Dashboard zeigt Verbindung, Wiedergabe, Spektrum und aktive Controller.

Für Einrichtung und OTA das lokale, vertrauenswürdige Netz verwenden. Das Dashboard verwendet HTTP und ist im lokalen Netz ohne Anmeldung bedienbar. WLAN, MQTT und OTA-Zugangsdaten gehören nicht ins Git. Die Firmware enthält das AP- und OTA-Passwort des Builds.

Im Dashboard unter **System** lassen sich zwei Musikoptionen aktivieren. Der individuelle AirPlay-Lautstärkeregler kann die WLED-Effektintensität steuern. Die eingestellte Helligkeit wird dabei nicht verändert. Der Effektwechsel pro Sitzung wählt einen anderen audioreaktiven Effekt. Während einer Pause oder beim Titelwechsel bleibt der Effekt erhalten.

## Live-Steuerung

Effekt, Farbpalette und eigene RGB-Farbe lassen sich während des Partymodus direkt auswählen. Die Live-Auswahl ist temporär. Mit „Live-Auswahl übernehmen“ und „Preset speichern“ wird sie im ausgewählten Preset oder in dessen ausgewählter Zone abgelegt. Ohne eigene Farbe oder explizite Palette nutzt die Firmware **Random Cycle** für Effekte mit Palettenunterstützung ohne vorgegebene Palette. Andere Effekte behalten ihre eigene Farbgebung.

Mit **Weißkanal** können die dedizierten Weißanteile der WLED-Farben im Partymodus freigegeben werden. Die Einstellung ist standardmäßig aus und wird gespeichert.

Der Strobe-Taster löst einen kurzen Blitz aus. Der Bass-Strobe-Modus löst während der Musikwiedergabe kurze Blitze auf erkannten Bassimpulsen aus. Zwischen zwei Blitzen liegen mindestens 500 ms. Beide verwenden den WLED-Realtime-Empfang im lokalen Netzwerk. Stroboskop-Effekte können bei lichtempfindlichen Personen gesundheitliche Beschwerden auslösen; bei entsprechenden Risiken deaktiviert lassen.

## Bauen und flashen

Voraussetzungen sind Python 3.12, ESPHome 2026.11.1 und ESP-IDF 5.5.6. Auf einem neuen Rechner zuerst die Umgebung anlegen.

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements-lock.txt
Copy-Item config/secrets.example.yaml config/secrets.yaml
```

Für beide Platzhalter in `config/secrets.yaml` eigene Passwörter setzen. Das Windows-Skript nutzt bei Bedarf den freien Laufwerksbuchstaben L:, damit der native Compiler mit dem Windows-Projektpfad umgehen kann.

```powershell
.\scripts\build.ps1 -Action config
.\scripts\build.ps1 -Action compile
.\scripts\build.ps1 -Action upload -Port COMxx
.\scripts\build.ps1 -Action logs -Port COMxx
```

Vor Upload den COM-Port des separaten N16R8 zuordnen. Ist vorher andere Firmware mit einer abweichenden Partitionstabelle installiert, die Factory-Datei ab Adresse `0x0` schreiben. Auf Linux/macOS kann man `esphome compile config/c-lightsync.yaml` direkt im Projektordner verwenden.

Für OTA im Dashboard die OTA-Datei auswählen. Alternativ mit bestehender C-LightSync-Partitionierung `esphome upload config/c-lightsync.yaml --device <Host-oder-IP>` verwenden. Der normale Betrieb benötigt weder Home Assistant noch MQTT. Internetzugriff wird beim erstmaligen Auflösen der Build-Abhängigkeiten gebraucht.

- [Weiterarbeiten und wiederherstellen](RESUME_HERE.md)
- [Architektur und Projektauswahl](ARCHITECTURE.md)
- [Entwicklungsstand](ROADMAP.md)
- [WLED-Sound-Sync und JSON API](docs/WLED.md)
- [Home Assistant und MQTT](docs/HOME_ASSISTANT.md)
- [Testanleitung](docs/TEST.md)
- [Lizenz](LICENSE) und [Hinweise zu Abhängigkeiten](docs/PORT-NOTICES.md)
