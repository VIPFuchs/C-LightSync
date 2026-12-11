# Home Assistant

Im C-LightSync-Webinterface einen lokalen MQTT-Broker als `mqtt://<Broker>:1883` und bei Bedarf Zugangsdaten eintragen. Im Home Assistant muss die MQTT-Integration mit demselben Broker verbunden sein. Die Erkennung benutzt das übliche Präfix `homeassistant`.

Das Gerät erhält die Kennung `c_lightsync_<MAC>`, die Zustände und Befehle verwenden `c-lightsync/<MAC>/state/<Entität>` und `c-lightsync/<MAC>/set/<Entität>`. Das Dashboard ist als Konfigurationslink hinterlegt. Der MQTT-Broker erhält ein Verfügbarkeits-Topic und eine Last Will-Meldung.

Die Entitäten decken Partymodus, Automatik, AirPlay-Verbindung, Wiedergabe, Preset, Effekt, Palette, Helligkeit, Geschwindigkeit, Intensität, Audiopegel, Empfindlichkeit, Offset, erreichbare WLED-Controller, WLAN-Pegel, Firmwareversion, Betriebszeit und Neustart ab. Die Optionen für Effekt und Palette stammen aus einem erreichbaren WLED-Katalog. Zone-spezifische Werte werden im Webinterface eingestellt. Vor einem MQTT-Neustartbefehl den Partymodus beenden.

MQTT darf leer bleiben. Der AirPlay-Empfang, die Analyse, der Partymodus und das Webinterface funktionieren dann autonom.
