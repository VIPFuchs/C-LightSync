# Testanleitung

## Automatisiert

Die Tests können ohne ESP laufen. Ein C++20-Hostcompiler baut das portable FFT- und Wire-Modul mit den Testfällen für vier Sinustöne bei 44,1 und 48 kHz, Stille, Beat und einen bytegenauen WLED-Testvektor.

```sh
c++ -std=c++20 -O1 -I components/light_sync tests/audio_test.cpp components/light_sync/spectrum.cpp -o audio_test
./audio_test
python tests/ui_syntax.py
```

## Am separaten N16R8

1. Flash- und PSRAM-Kennung prüfen. Image auf das Testboard flashen und den ersten Start am USB-Log verfolgen.
2. WLAN per AP einrichten. Dashboard unter der normalen IP-Adresse ohne Anmeldung öffnen und den AirPlay-Namen im iPhone bestätigen.
3. C-LightSync und einen gewöhnlichen AirPlay-2-Lautsprecher gleichzeitig auswählen. PTP-Lock, durchgehenden Ton am echten Lautsprecher und einen laufenden Audiopegel auf C-LightSync bestätigen.
4. Eine WLED-Testzone auf den gewählten Port setzen. WLED mDNS-Suche und manuellen Geräteimport prüfen. Bias zuerst mit einem Metronom beurteilen und nötigenfalls den Offset in kleinen Schritten erhöhen.
5. Lichtzustand vor Party protokollieren. Aktivierung, Pause und Fortsetzen prüfen. Preset wechseln. Verbindung beenden und Zustand vergleichen. Danach Kabelziehen, WLED-Netzwerkunterbruch und manuelle Eingriffe testen.
6. Zweite Instanz mit anderem AirPlay-Namen und anderem Sound-Sync-Port hinzufügen. Beide im selben iPhone-Stream auswählen. Lichtzonen wechseln und prüfen, dass sich die Controller nicht gegenseitig beeinflussen.
7. MQTT Discovery, Befehle und Availability in Home Assistant prüfen. Broker ausschalten und den autonomen Betrieb prüfen.
8. OTA, Wiederverbindung nach WLAN-Ausfall und mehrstündigen Stream prüfen. Heap, Watchdog, USB-Log, LED-Latenz und Leistungsaufnahme protokollieren.

Die JBL-Firmware ist für keinen dieser Tests neu zu flashen.
