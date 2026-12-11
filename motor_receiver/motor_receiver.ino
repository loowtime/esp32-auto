// ===== EMPFÄNGER: ESP32 mit L298N-Motortreiber =====
// Empfängt Joystick-Werte per ESP-NOW und steuert zwei Motoren (Tanklenkung).

#include <esp_now.h>
#include <WiFi.h>

// ---------- Pins (an deine Verkabelung anpassen) ----------
const int IN1 = 26; // Motor A Richtung
const int IN2 = 27; // Motor A Richtung
const int ENA = 25; // Motor A Tempo (PWM)
const int IN3 = 32; // Motor B Richtung
const int IN4 = 33; // Motor B Richtung
const int ENB = 14; // Motor B Tempo (PWM)

const int MAX_PWM = 220;   // Maximalgeschwindigkeit 0..255 (erhöhen, wenn zu langsam)
const int MIN_PWM = 60;    // ab hier fängt der Motor an, sich zu drehen (Anlaufmoment)

// ---------- Datenpaket (muss EXAKT dem Sender entsprechen) ----------
typedef struct {
  int16_t x; // -100 .. 100
  int16_t y; // -100 .. 100
} JoystickPacket;

volatile bool newData = false;
JoystickPacket rx;

// Callback-Signatur je nach Arduino-ESP32-Core-Version (2.x vs. 3.x)
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onDataRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
  if (len == sizeof(JoystickPacket)) {
    memcpy((void *)&rx, data, sizeof(JoystickPacket));
    newData = true;
  }
}

// Motor-Helper: -255..255 -> Richtung + PWM
// pwmPin = ENA/ENB bei Core 3.x; PWM-Kanal (0/1) bei Core 2.x
void driveMotor(int pinA, int pinB, int pwmOut, int speed) {
  speed = constrain(speed, -255, 255);
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  const int chA = pwmOut; // 3.x: ledcWrite nimmt den Pin
#else
  const int chA = (pwmOut == ENA) ? 0 : 1; // 2.x: ledcWrite nimmt den Kanal
#endif
  if (speed > 0) {
    digitalWrite(pinA, HIGH);
    digitalWrite(pinB, LOW);
    ledcWrite(chA, speed);
  } else if (speed < 0) {
    digitalWrite(pinA, LOW);
    digitalWrite(pinB, HIGH);
    ledcWrite(chA, -speed);
  } else {
    digitalWrite(pinA, LOW);
    digitalWrite(pinB, LOW);
    ledcWrite(chA, 0);
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);

  // PWM-Kanäle: 20 kHz, 8 Bit (API unterscheidet sich je Core-Version)
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttach(ENA, 20000, 8);
  ledcAttach(ENB, 20000, 8);
#else
  ledcSetup(0, 20000, 8);
  ledcSetup(1, 20000, 8);
  ledcAttachPin(ENA, 0);
  ledcAttachPin(ENB, 1);
#endif

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  Serial.print("Meine MAC (diese in den SENDER eintragen): ");
  Serial.println(WiFi.macAddress()); // <-- z. B. 24:0A:C4:12:34:56

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW Init fehlgeschlagen!");
    while (true) delay(1000);
  }
  esp_now_register_recv_cb(onDataRecv);
}

void loop() {
  static uint32_t lastPacket = 0;

  if (newData) {
    newData = false;
    lastPacket = millis();

    // y = vor/zurück, x = lenken (Tanklenkung: Motoren gegensinnig)
    int base = map(rx.y, -100, 100, -MAX_PWM, MAX_PWM);
    int turn = map(rx.x, -100, 100, -MAX_PWM / 2, MAX_PWM / 2);

    int left  = base + turn;
    int right = base - turn;

    // Anlaufmoment: kleine Werte unter MIN_PWM auf 0 klemmen
    if (left  >  0 && left  < MIN_PWM) left  = MIN_PWM;
    if (left  <  0 && left  > -MIN_PWM) left = -MIN_PWM;
    if (right >  0 && right < MIN_PWM) right = MIN_PWM;
    if (right <  0 && right > -MIN_PWM) right = -MIN_PWM;

    // Links- und Rechtsmotor gegenüber; wenn dein Auto rückwärts fährt,
    // obwohl es vorwärts soll: hier Vorzeichen von left und right tauschen.
    driveMotor(IN1, IN2, ENA,  left);
    driveMotor(IN3, IN4, ENB,  right);
  }

  // Sicherheits-Stopp: kein Signal mehr -> Motoren aus
  if (millis() - lastPacket > 500 && lastPacket != 0) {
    driveMotor(IN1, IN2, ENA, 0);
    driveMotor(IN3, IN4, ENB, 0);
    lastPacket = 0;
  }
}
