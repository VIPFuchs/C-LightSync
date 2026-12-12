# Entwicklungsstand

Die Phasen beschreiben den Firmwarestand. Ein Hardwaretest ist jeweils zusätzlich in [TEST.md](docs/TEST.md) beschrieben.

| Phase | Stand |
| --- | --- |
| 1 AirPlay 2 und PCM | Implementiert auf Grundlage des erprobten Ports. PCM-Abgriff am virtuellen Wiedergabepunkt. N16R8-Binärdatei kompiliert. Gemeinsames Streaming auf dem separaten N16R8 testen. |
| 2 FFT und Auswertung | Implementiert. Host-Test für Sinus, Stille, Beat und zwei Abtastraten. |
| 3 WLED UDP | Implementiert. 44-Byte-Testvektor im Host-Test. Multicast und Latenz am Zielgerät prüfen. |
| 4 WLED JSON und Suche | Implementiert. Effektmetadaten gegen den Crown-Katalog abgeglichen. mDNS-Suche und Schreibpfad am Testgerät prüfen. |
| 5 Partymodus | Automatische Aktivierung, Pause mit Einfrieren oder Ausblenden, NVS-Journal, Wiederanlauf und Schutz vor Überschreiben erkennbarer externer Änderungen implementiert. Hardwaretests offen. |
| 6 Webinterface | Dashboard auf dem ESP, Gerätesuche, Zonen, Effektparameter, Diagnose und Zugriff ohne Anmeldung im LAN implementiert. |
| 7 Presets | Persistente Presets, Zonen-Overrides, Import/Export und Auswahl während des Streams implementiert. |
| 8 MQTT | Discovery, Status, Schalter, Preset/Effekt/Palette, Regler und Neustart implementiert. HA-End-to-End-Test offen. |
| 9 Konfiguration und OTA | WLAN-Captive-Portal, gesicherte Einstellungen, OTA per Dashboard oder ESPHome, Neustart und Werksreset implementiert. USB-Flash und Boot auf einem separaten N16R8 geprüft. USB-WLAN-Einrichtung und Dashboard-OTA auf Ground geprüft. |
| 10 Integration | Build und Hosttests separat protokolliert. Multiroom, zwei Instanzen, LED-Reaktion, Strombedarf und Langzeitausführung sind auf Hardware zu prüfen. |

## Ergebnis des Builds 0.1.0

- ESPHome 2026.11.1 und ESP-IDF 5.5.6. Erfolgreich kompiliert am 12.12.2026 um 17:06 Uhr.
- App-Image 1.315.824 Byte. Statischer RAM 128.847 von 341.760 Byte. Die FFT-Arbeitsdaten werden beim Start im PSRAM angelegt.
- ESP32-S3-Header, 16-MB-Flashprofil, Factory-Partitionslayout und eingebetteter OTA-Digest geprüft.
- Hosttests für Stille, vier Frequenzen bei 44,1 und 48 kHz, Beat-Erkennung, WLED-Effektflags und den 44-Byte-Paketvektor bestanden. JavaScript-Syntaxprüfung bestanden.
- Auf dem separaten N16R8 (COM9, 16 MB Flash und 8 MB PSRAM) per USB geflasht und Flash-Hash bestätigt. Serielle Startprüfung bestätigt Dashboard auf TCP 80 sowie AirPlay- und RAOP-Dienste. Improv über USB und Dashboard-OTA auf diesem separaten Board ebenfalls geprüft. Der JBL-ESP wurde nicht geflasht.

- Beim gleichzeitigen AirPlay-Streaming und WLED-Katalogimport wurde ein Reset auf eine Speicheranforderung im HTTP-Antwortpuffer zurückgeführt. Der Puffer, der JSON-Baum und der Katalog-Cache liegen jetzt im PSRAM. OTA und ein erneuter Katalogimport während der Wiedergabe auf Ground wurden geprüft. Im anschließenden 60-Sekunden-Test blieb AirPlay verbunden, WLED meldete bei 22 von 22 Abfragen UDP Sound Sync v2 und alle vier Segmente liefen auf Pixels.

- Ground: Lautstärke auf WLED-Intensität und pro Sitzung wechselnde Audioeffekte über Dashboard-Optionen aktiviert. Bei gleichem Stream bleibt der gewählte Effekt bestehen.

- Ground: Das Webinterface ist im lokalen WLAN auf TCP 80 ohne Anmeldung erreichbar. Zugriff, Speichern der Konfiguration und weitere AirPlay-Ankündigung nach OTA geprüft. Das ESPHome-Einrichtungsportal nutzt TCP 80 während das Gerät noch nicht mit dem WLAN verbunden ist.

- Ground: Live-Effekt- und Farbauswahl getrennt vom Preset-Editor, Random Cycle als Palette für geeignete Effekte ohne eigene Vorgabe sowie Strobe-Taster und Bass-Strobe ergänzt. OTA, Dashboard-API und manueller UDP-Realtime-Blitz am WLED-Controller geprüft.

- Ground: Freqmap mit Random Cycle und neutralem Hintergrund live geprüft. Der abschaltbare Weißkanal steht auf Aus und bleibt gespeichert. Während AirPlay-Wiedergabe meldeten alle vier WLED-Segmente den Weißwert 0. Lokal gesicherte Konfiguration und Wiederaufnahme siehe [RESUME_HERE.md](RESUME_HERE.md).
