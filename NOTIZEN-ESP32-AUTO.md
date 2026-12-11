# ESP32-Auto — Projektstand & Wissen (Stand: 11.12.2026)

## Was das Projekt ist
Ferngesteuertes Auto: ESP32 (DOIT ESP32 DevKit V1) macht ein eigenes WLAN (AP „ESP-Auto"),
steuerbar per WASD über eine Webseite. Motorsteuerung über L298N-Doppelbrücke.

## Aktueller Zustand (FUNKTIONIERT)
- **Steuerung:** WebSocket (Port 81, Bibliothek `WebSockets` v2.7.2 von Markus Sattler) statt HTTP-Polling.
  HTTP-Polling verursachte Anfrage-Stau (42.660 Befehle in 106 s!), deshalb umgestellt. Keine Verzögerungen mehr.
- **Tempo:** Schieberegler auf der Webseite (20–100 %), wird als `V<n>`-Nachricht gesendet,
  Standard 70 %. Kein Neu-Flashen für Geschwindigkeitsänderungen nötig.
- **Richtungen:** W vor, S zurück, A links drehen, D rechts drehen (Tank-Turn).
  Kanäle sind in Software an die echte Verkabelung angepasst (siehe Pins).
- Not-Stopp: 1,5 s ohne Befehl → Stopp. Weiche Rampe (RAMP_STEP=2 pro 20-ms-Tick).

## Pin-Mapping (ECHTE Verkabelung — wichtig, war mehrfach falsch)
| ESP32 GPIO | L298N | Motor |
|---|---|---|
| GPIO 23 | ENA (PWM) | **rechter** Motor (Kanal A) |
| GPIO 18 | IN1 | rechter Motor |
| GPIO 19 | IN2 | rechter Motor |
| GPIO 22 | ENB (PWM) | **linker** Motor (Kanal B) |
| GPIO 16 | IN3 | linker Motor |
| GPIO 17 | IN4 | linker Motor |

- Kanäle A/B sind physisch vertauscht (A→rechts, B→links) — im Code in `ramp()` zugeordnet.
- Jumper-Kappen auf ENA/ENB müssen AB sein, sonst PWM wirkungslos.
- **GND des ESP32 mit L298N-GND verbinden** (gemeinsame Masse), sonst flackert alles.
- Batteriepack direkt an L298N 12V/VMS; rotes MB-102-Breadboard-Modul ist für Motoren ZU SCHWACH.

## Bekannte Stolperfallen (aus dieser Session)
1. **Seriennummer der Fehler:** abgebrochener Upload → halbes Image → Boot-Loop mit ROM-Meldung
   `try 0x4008059c`. Fix: `esptool erase_flash` + neu flashen.
2. **IDE hängt beim Upload:** Serial-Monitor war offen (hält Port). Vor Upload Monitor schließen,
   oder per CLI flashen: `"/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli" upload -p /dev/cu.usbserial-0001 --fqbn esp32:esp32:esp32 ~/Documents/Arduino/motor_receiver_web`
3. **Komische Symbole im Serial-Monitor:** Baudrate muss 115200 sein (Sketch nutzt 115200);
   Port `/dev/cu.usbserial-0001` verwenden, NICHT `wlan-debug`. Erste 2 Zeilen beim Reset sind immer Müll (Bootloader 74880).
4. **Handy-Safari:** im Vordergrund lassen — iOS pausiert Timer im Hintergrund, Befehle stauen.
   Flugmodus+WLAN hilft zusätzlich. Captive-Portal-Probe wird im Code beantwortet (`onNotFound` → 200).
5. **USB-Kabel sitzt locker** — Port verschwindet sporadisch, Upload bricht dann ab. Neu anstecken.
6. Motoren brauchen hohe PWM-Anfangsleistung (L_MIN/R_MIN): Bei nur ~40 % drehte nichts (zu schwacher Anlauf).
   Die MIN-Werte (L_MIN=60, R_MIN=75) sind Schätzwerte → Kalibrierung offen.

## Offene Punkte (nächste Session)
- **Drift-Kalibrierung:** zieht das Auto beim Geradeausfahren zur Seite → R_MIN/L_MIN anpassen
  (zieht es nach rechts: R_MIN erhöhen oder L_MIN senken).
- Ggf. Tempostufen/Einstellungen verfeinern; Encoder/AS5600 sind nicht verbaut (Kabel offen).

## Dateien
- Haupt-Sketch: `motor_receiver_web/motor_receiver_web.ino` (+ identische Sketchbook-Kopie in `~/Documents/Arduino/motor_receiver_web/`).
- Alte Versionen: `motor_receiver/` (ESP-NOW-Joystick), `joystick_sender.ino` (Sender), `motor_test/` im Sketchbook (Einzelmotortest).
- Board: DOIT ESP32 DevKit V1, Arduino Core 3.x-kompatibel (ledcAttach/ledcWrite-Pfad + 2.x-Fallback im Code).
- WLAN: SSID `ESP-Auto`, Passwort `fahrpw123`, IP 192.168.4.1.
