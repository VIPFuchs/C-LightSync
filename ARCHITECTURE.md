# Architektur und Machbarkeit

## Auswahl der Basis

Die vorhandene Crown-Edition-Basis hat AirPlay 2, AAC/ALAC, verschlüsselte RTSP-Sitzungen und PTP bereits auf einem N16R8 demonstriert. Die Wiedergabe an einem HomePod und an der JBL über den damaligen Receiver lief gemeinsam. C-LightSync ist ein eigener Build und verwendet seine eigene Netzwerkidentität. Der überprüfte AirPlay-Stand ist `d685a40e25abf010cbf644c0ce03ce0118b7175a` plus lokale Port-Anpassungen für die gemeinsame libsodium-Implementierung und die virtuelle, getaktete Audioausgabe.

| Projekt | Bewertung |
| --- | --- |
| [rbouteiller/airplay-esp32](https://github.com/rbouteiller/airplay-esp32) | Aktive autonome AirPlay-2-Basis mit ESP-IDF und PTP. GPL-3.0 mit Espressif-Ausnahme laut Repository. Als alternative Basis geeignet. Der bereits erprobte Port spart hier einen Wechsel des Toolchains und des Audio-Backends. |
| [henriklied/esphome-airplay2](https://github.com/henriklied/esphome-airplay2) | Gewählte Basis mit PTP, AirPlay 2, S3/PSRAM und PCM im Wiedergabepfad. Der vendorte Port ist nicht kommerziell lizenziert. |
| [jptrsn/esp-airsync](https://github.com/jptrsn/esp-airsync) | AirPlay 1 mit eigener Multiroom- und WLED-Integration. Die Empfangsschicht erfüllt die AirPlay-2-Anforderung nicht. Das GPL-3.0-Projekt wird nicht eingebunden. |
| [netmindz/WLED-sync](https://github.com/netmindz/WLED-sync) | Referenz für interoperable Audiodaten. Die Repository-Metadaten weisen keine Lizenz aus. Es wurde kein Quellcode übernommen. |
| [wled/WLED](https://github.com/wled/WLED) | Zielsystem. Sound-Sync-Paket und JSON-Vertrag anhand der Implementierung geprüft. EUPL-1.2 laut Repository. Kein WLED-Quellcode im Build. |

ESP-IDF 5.5.6 übernimmt WLAN, NVS, HTTP, MQTT, OTA-Partitionen und FreeRTOS. ESPHome 2026.11.1 erzeugt die lauffähige Firmware und stellt das bekannte AirPlay-Komponentenmodell, WLAN-Provisionierung und ESPHome OTA bereit. Es gibt keine Home-Assistant-Abhängigkeit. PlatformIO ist für den verwendeten ESP-IDF-Buildpfad nicht erforderlich.

## Audiodaten

Die AirPlay-Transport-Tasks liefern Audio an den vorhandenen Jitterpuffer. Die Wiedergabe-Engine liest mit der PTP/RTP-Zeitbasis. C-LightSync entnimmt die dekodierten Samples erst am virtuellen Wiedergabepunkt und vor einer eventuellen AirPlay-Lautstärkeabsenkung. Die Audio-Task kopiert kleine Mono-PCM-Blöcke in eine begrenzte Queue ohne Wartezeit. Luftdruck, Audioverstärker und Mikrofon spielen dabei keine Rolle.

Core 0 wertet die PCM-Daten per Fenster-FFT mit 2048 Samples aus. Die Analyse liefert 16 Frequenzbänder, Peak-Frequenz und -Amplitude, Pegel, Bass und einen Beat-Impuls mit Mindestabstand. Auswerteabstand ist mindestens 20 ms. AGC und Empfindlichkeit beeinflussen nur die Auswertung. Der Offset verzögert die Sound-Sync-Ausgabe um 0–1000 ms. Die Akustik benachbarter AirPlay-Lautsprecher lässt sich erst im Raum vergleichen. Kein PCM landet im Dateisystem.

Core 1 führt lokale WLED-JSON-Aufgaben und Wiederholversuche aus. Die HTTP-Antwortpuffer und die daraus erzeugten JSON-Bäume liegen im PSRAM. Das hält den internen RAM für WLAN und AirPlay frei. HTTP und MQTT sind separate ESP-IDF-Dienste. Diagnose und Datenpfad verwenden kurze Synchronisation und begrenzte Puffer.

## Partymodus und Wiederherstellung

Vor der ersten Änderung legt C-LightSync den rückschreibbaren WLED-Zustand samt Segmenten im NVS-Journal ab. Eine fehlerhafte Sicherung verhindert die Änderung. Sobald ein Controller bestätigt ist, werden dessen Sound-Sync-Pakete über den Zonenport gesendet. Beim Stoppen, Verbindungsabbruch und nach einem Neustart versucht der Controller, offene Zustände wiederherzustellen. Ein Vergleich mit dem zuletzt gesetzten Zustand schützt erkennbar manuelle Änderungen. Bei unklarer Antwort zwischen POST und anschließendem GET kann dieser Schutz eingeschränkt sein. Controller mit laufender WLED-Playlist werden ausgelassen, weil die aktuelle Playlistposition nicht verlustfrei rückspielbar ist.

Nach der eingestellten Pausenzeit friert C-LightSync die WLED-Segmente ein oder reduziert die Helligkeit mit einem Übergang. Nach fünf Minuten ohne verwertbare Samples stellt die Firmware den Zustand wieder her, auch wenn die RTSP-Verbindung noch geöffnet ist. Ein erneuter Stream aktiviert den Modus wieder. WLAN und MQTT verbinden sich unabhängig neu.

## Grenzen

Die ESPHome- und IDF-Versionen sowie die Abhängigkeiten sind festgelegt. Mehrere Instanzen benötigen getrennte UDP-Ports, getrennte WLED-Gerätegruppen und am besten unterschiedliche AirPlay-Namen. Eine IP kann in einer Firmware nur einer Zone zugeordnet werden. Multicast trennt die Empfänger anhand des Ports, nicht anhand der Geräteliste. Die Audio-Reaktionslatenz hängt zusätzlich von WLED und der WLAN-Strecke ab. Die Wiedergabeposition von WLED-Playlists, interne Effektphasen und laufende Transitionen lassen sich über die WLED-API nicht exakt wiederherstellen.
