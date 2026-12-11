// ===== SENDER: ESP32 mit analogem Joystick =====
// Sendet die Stick-Position per ESP-NOW an den Motor-ESP32.
// ESP-NOW braucht kein WLAN-Router, Reichweite ~50-100 m Freifeld.

#include <esp_now.h>
#include <WiFi.h>

// ---------- Einstellungen ----------
uint8_t receiverMac[6] = { 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF }; // <-- MAC des EMPFÄNGERS eintragen!

const int PIN_X  = 34;  // Joystick VRX (nur Input-Pins verwenden, 34/35 sind input-only)
const int PIN_Y  = 35;  // Joystick VRY
const bool INVERT_X = false; // auf true drehen, wenn links/rechts vertauscht ist
const bool INVERT_Y = false; // auf true drehen, wenn vorwärts/rückwärts vertauscht ist
const int  DEADZONE = 8;     // Totzone in der Mitte (in %), damit das Auto bei 0 steht

// ---------- Datenpaket ----------
typedef struct {
  int16_t x; // -100 .. 100 (links..rechts)
  int16_t y; // -100 .. 100 (rückwärts..vorwärts)
} JoystickPacket;

JoystickPacket pkt;

void setup() {
  Serial.begin(115200);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  Serial.print("Meine MAC (für den Empfänger relevant, hier Sender): ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW Init fehlgeschlagen!");
    while (true) delay(1000);
  }
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, receiverMac, 6);
  peer.channel = 0;
  peer.encrypt = false;
  if (esp_now_add_peer(&peer) != ESP_OK) {
    Serial.println("Peer konnte nicht hinzugefügt werden - MAC prüfen!");
  }
}

void loop() {
  int rawX = analogRead(PIN_X); // 0..4095
  int rawY = analogRead(PIN_Y);
  if (INVERT_X) rawX = 4095 - rawX;
  if (INVERT_Y) rawY = 4095 - rawY;

  pkt.x = map(rawX, 0, 4095, -100, 100);
  pkt.y = map(rawY, 0, 4095, -100, 100);

  // Totzone: leichte Abweichungen in der Mitte auf 0 setzen
  if (abs(pkt.x) < DEADZONE) pkt.x = 0;
  if (abs(pkt.y) < DEADZONE) pkt.y = 0;

  esp_now_send(receiverMac, (uint8_t *)&pkt, sizeof(pkt));
  delay(50); // 20 Pakete pro Sekunde reichen völlig
}
