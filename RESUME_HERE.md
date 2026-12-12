# C-LightSync weiterführen

Stand 12. Dezember 2026. **C-LightSyncGround** ist die laufende Installation für Crown/CandyQueen. Candyman ist als zweite Installation vorgesehen. Die AirPlay-Firmware der JBL ist ein separates Projekt.

## Aktueller Betrieb

- Hardware ist ein separater ESP32-S3 N16R8 mit 16 MB Flash und 8 MB Octal-PSRAM. Beim USB-Flash am Laptop zuletzt COM9.
- Das Dashboard ist im lokalen WLAN über die DHCP-Adresse oder den mDNS-Rechnernamen erreichbar. Die standortspezifischen Adressen stehen in der lokalen Sicherung.
- Die Ground-Zone steuert einen WLED-Controller mit vier Segmenten. Audio Reactive ist am Controller auf **Receive** und „None – network receive only“ gestellt. Beide Seiten nutzen denselben UDP-Port.
- Ein AirPlay-Stream aktiviert automatisch das ausgewählte Party-Preset. Beim Trennen stellt die Firmware den vorherigen Zustand wieder her, sofern er zwischenzeitlich nicht extern verändert wurde.
- Live-Auswahl für Effekt, Palette und RGB-Farbe ist unabhängig vom Preset-Editor. „Live-Auswahl übernehmen“ kopiert die Auswahl in den Editor. „Preset speichern“ sichert sie.
- Der eigene AirPlay-Lautstärkeregler passt die WLED-Effektintensität an. Die Helligkeit wird separat geregelt. Der Auto-Effekt wechselt pro neuer AirPlay-Sitzung.
- Palettenfähige Effekte ohne eigene Vorgabe verwenden Random Cycle. In diesem Fall ist die geerbte Hintergrundfarbe Schwarz. Der gespeicherte Weißkanal-Schalter steht auf **Aus**. Auf allen vier Segmenten waren die WLED-Weißwerte bei laufender Musik null.
- Der Strobe-Taster hat einen UDP-Realtime-Blitz ausgelöst. WLED wechselte zurück zum vorherigen Effekt. Bass-Strobe ist im Dashboard abschaltbar und reagiert nur auf erkannte Bassimpulse im Partymodus.

## Wiederaufnahme und Sicherung

1. [README](README.md) für Build und Flash, [Architektur](ARCHITECTURE.md) für den Datenpfad und [Entwicklungsstand](ROADMAP.md) für Prüfergebnisse lesen.
2. Vor einem Update den richtigen ESP identifizieren und laufendes AirPlay auf Ground beenden. Im Dashboard nur das OTA-Image auswählen. Das Factory-Image ist für eine separate Platine am USB-Port.
3. Der vollständige Git-Verlauf ist im Repository und als Git-Bundle in der lokalen Sicherung vorhanden. Eine Wiederherstellung ist auch ohne GitHub möglich:

   ```powershell
   git clone .\C-LightSync.bundle C-LightSync
   ```
4. Die lokale Sicherung enthält die Ground-Konfiguration als JSON, die Einstellungen des WLED-Audioempfängers, den zuletzt geprüften Firmwarestand, Prüfsummen und die lokalen Build-Geheimnisse. Das Dashboard kann die exportierte Ground-Konfiguration über **System → Import** wieder einlesen. Den Weißkanal anschließend anhand der Sicherungsnotiz einstellen. WLAN-Zugangsdaten zur Provisionierung liegen separat im bestehenden privaten Smarthome-Zugangsbereich.
5. Candyman bekommt einen eigenen AirPlay-Namen, eigene WLED-Zonen und einen vom Ground-Port verschiedenen UDP-Port.

Firmwaredateien enthalten Build-Zugangsdaten. Die Quellcode-Sicherung enthält die Vorlage für eigene Zugangsdaten. Offene Tests sind ein längerer Test im AirPlay-Verbund, die separate Candyman-Installation, Home-Assistant-MQTT und die sichtbare Abstimmung des Bass-Strobes.

- [WLED-Protokoll](docs/WLED.md)
- [Home Assistant und MQTT](docs/HOME_ASSISTANT.md)
- [Testablauf](docs/TEST.md)
