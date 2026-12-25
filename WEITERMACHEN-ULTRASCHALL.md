# ESP32-Auto — Stand & Weitermachen (Stand: 2026-12-17, ~11:35)

## Nächster Schritt (genau hier weitermachen)
1. **Das zweite Board (MAC f8:b3:b7:45:59:38)** per USB anstecken (der defekte Auto-Board d4:8a:fc:c7:21:78 ist hinüber — siehe unten).
2. Prüfen, dass NUR EIN Board dran ist:
   `grep -a "MAC:" /tmp/upX.log` — MAC muss bei jedem Versuch **dieselbe** sein (f8:b3…).
3. Flash komplett löschen, dann EINMAL sauber flashen:
   ```
   ~/Library/Arduino15/packages/esp32/tools/esptool_py/5.3.1/esptool --chip esp32 --port /dev/cu.usbserial-0001 --baud 115200 erase-flash
   /Applications/Arduino\ IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli upload -p /dev/cu.usbserial-0001 --fqbn esp32:esp32:esp32 ~/Documents/Arduino/motor_receiver_web
   ```
   Wiederholen bis „Hash of data verified". arduino-cli hat KEINEN erase_flash-Befehl.
4. Verifizieren, dass der Flash hält:
   ```
   ~/Library/Arduino15/packages/esp32/tools/esptool_py/5.3.1/esptool --chip esp32 --port /dev/cu.usbserial-0001 --baud 115200 read-flash 0x10000 4 /tmp/m.bin
   xxd /tmp/m.bin   → muss mit e9 (ESP-Image-Magic) beginnen, NICHT ffff
   ```
5. USB abziehen, Auto auf Batterie, „ESP-Auto" verbinden (Passwort `fahrpw123`), http://192.168.4.1 — Version zeigt beim Boot „VERSION: AUTO-GUT-V1".
6. Danach: Rückwärts-Drift-Fix (linkes Rad rückwärts stärker) — Code hierfür steht im Git-Verlauf
   (L_MIN_B=90/R_MIN_B=75-Lösung war schon gebaut, nur nicht dauerhaft drauf). TODO wenn gewünscht.

## Die funktionierende Version (= GitHub Commit `327ad58` auf main)
- WLAN „ESP-Auto" / Passwort `fahrpw123`, Webseite http://192.168.4.1
- WASD-Steuerung über WebSocket Port 81, Tempo-Schieberegler
- Abstandsmessung: Anzeige „Abstand: X cm" auf der Webseite (Frame `D<cm>`, 1×/s)
- Lief am 17.12. getestet: Sensor misst zuverlässig, Steuerung läuft

## Verkabelung HC-SR04 (wichtig!)
| Pin | ESP32 |
|---|---|
| VCC | **GPIO 13** (nicht 5V! Der 5V-Weg des grünen Adapterboards/der Kabel liefert nicht; Sensor zieht ~15 mA, Pin schafft das) |
| Trig | GPIO 4 |
| Echo | GPIO 34 (reiner Eingangs-Pin — **GPIO 34 kann NIEMALS senden**, Trig darf nie auf 34!) |
| GND | GND |

## Hardware-Erkenntnisse (heute hart bewiesen)
1. **MACs im Flash-Log vergleichen!** Es gab 3 Boards am selben Port-Namen (d4:8a…, f8:b3…, ec:e3…).
   Wenn zwei Boards gleichzeitig dran sind, flasht es im Chaos auf das falsche — IMMER nur ein Board dran.
2. **Board d4:8a:fc:c7:21:78 (das im Auto): Flash-Chip defekt.** Einmalig bewiesen: Upload
   „Hash of data verified", sofort danach liest 0x10000 → `ffff ffff`. Das Modul braucht Ersatz.
3. **Board f8:b3: Flash hält!** (`e9 06` gelesen), aber das Bild war durch halbfertige Schreibversuche
   beschädigt („invalid segment length") → Clean-Erase + ein sauberer Flash (Schritt oben).
4. **USB-Anschluss direkt an den Mac** (USB-C→USB), NICHT über den USB-Hub: Der Hub verursachte die
   Abbrüche mitten im Schreiben („serial noise", Ports verschwinden, Flash-Inhalte weg).
5. Serielle Ausgabe zuverlässig nur via pyserial (`s.dtr=False; s.rts=False`); cat/stty bleibt stumm.
   arduino-cli liegt in `/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli`.

## Offen
- [ ] Clean-Flash auf Board f8:b3 (Schritte oben) → WLAN/Steuerung/Abstand testen
- [ ] Rückwärts-Linkdrift-Fix (Motor-B) kalibrieren
- [ ] Buzzer (kommt später): Pin **GPIO 2** + GND, Code-Stelle im Sketch als Kommentar markiert.
      Plan: Piep-Intervall `map(5..60 cm → 80..600 ms)`; bei aktivem Buzzer digitalWrite HIGH/LOW,
      bei passivem tone(). Schwellen: ≤5 cm Dauerpiep, >60 cm aus.
- [ ] Joystick-Sender-Sketch zurück auf ein freies Board (im Repo/Archiv, alter Sender-Sketch existiert)
- [ ] Sensor-Tests-Sketch: `~/Documents/Arduino/ultra_test/ultra_test.ino` (flashen zum Debuggen)
