# WLED-Protokoll

Der Sender verwendet das native WLED Sound Sync V2. Das Paket enthält 44 Bytes, der Identifier besteht aus fünf ASCII-Zeichen `00002` und einem Nullbyte. Numerische Werte sind Little Endian.

| Offset | Feld |
| --- | --- |
| 0 | Identifier, 6 Byte |
| 6 | Reserviert, 2 Byte |
| 8 | Rohpegel, Float32 |
| 12 | Geglätteter Pegel, Float32 |
| 16 | Beat-Impuls, 1 Byte |
| 17 | Reserviert, 1 Byte |
| 18 | 16 Frequenzbänder, je 1 Byte |
| 34 | Reserviert, 2 Byte |
| 36 | FFT-Peak-Amplitude, Float32 |
| 40 | FFT-Peak-Frequenz in Hz, Float32 |

Multicast-Gruppe ist `239.0.0.1`, TTL 1. WLED verwendet standardmäßig Port 11988. C-LightSync schlägt pro Gerät einen aus seiner MAC abgeleiteten Port vor, der im Dashboard angezeigt wird. Andere Ports können pro Zone gewählt werden. Jeder WLED-Controller muss in den Audio-Reactive-Einstellungen auf Receive am passenden Port stehen. C-LightSync sendet nur für aktivierte Zonen mit bestätigten Geräten. Mehrere Instanzen müssen verschiedene Ports verwenden, wenn ihre Pakete unabhängig bleiben sollen.

WLED wird über `_wled._tcp` gesucht. `/json/info`, `/json/effects`, `/json/fxdata`, `/json/palettes` und `/json/state` stellen Inventar, Effektmetadaten und Zustand bereit. C-LightSync speichert Effekt- und Palettennamen im Preset und löst die IDs am jeweiligen Controller auf. Der Filter akzeptiert die Metadatenflags `v` und `f`; Builds ohne verfügbare Effektflags werden nicht blind umgeschaltet.

- [Offizieller WLED-JSON-Vertrag](https://kno.wled.ge/interfaces/json-api/)
- [Offizielle Sound-Sync-Dokumentation](https://kno.wled.ge/interfaces/udp-realtime/#udp-sound-sync-v2-v2)
- [44-Byte-Paket im WLED-Quellcode](https://github.com/wled/WLED/blob/main/usermods/audioreactive_v1/audio_reactive.cpp)

## Strobe

Die Firmware sendet kurze weiße DNRGB-Realtime-Frames per UDP direkt an die aktivierten WLED-Geräte. Port und LED-Anzahl stammen aus `/json/info`. Nach 85 ms beendet ein UDP-Frame mit Timeout 0 die Realtime-Anzeige. Ohne Abschluss-Frame beendet WLED sie nach einer Sekunde. Die normale Effektkonfiguration wird dabei nicht überschrieben. In WLED muss der UDP-Realtime-Empfang eingeschaltet sein.

- [WLED UDP Realtime](https://kno.wled.ge/interfaces/udp-realtime/)
