#include "WiFi.h"

void setup() {
  Serial.begin(115200);
  delay(1000);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(); // sauberer Start, keine alte Verbindung

  Serial.println();
  Serial.println("=== MAC-Adresse dieses Boards ===");
}

void loop() {
  String mac = WiFi.macAddress(); // z.B. "24:0A:C4:12:34:56"

  Serial.print("MAC: ");
  Serial.println(mac);

  Serial.print("Formatiert: {");
  int index = 0;
  for (int i = 0; i < 6; i++) {
    Serial.print("0x");
    Serial.print(mac.substring(index, index + 2));
    if (i < 5) Serial.print(", ");
    index += 3;
  }
  Serial.println("}");

  delay(2000); // alle 2 Sekunden erneut ausgeben
}
