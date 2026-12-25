/**
 * ESP-Auto — Receiver mit Web-Steuerung (Clean Version)
 *
 * Hardware: ESP32 + L298N (zwei Motoren, Tank-Steering) + HC-SR04
 * Netzwerk: Eigener AccessPoint "ESP-Auto" (PW: fahrpw123)
 * Bedienung: http://192.168.4.1 — WASD-Tasten, Buttons oder Schieberegler
 * Befehle:   WebSocket auf Port 81 ("W/A/S/D/X/0" = Richtung, "V<n>" = Tempo)
 * Quelle:    motor_receiver_web.ino, funktionsidentisch
 */

#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>

// ============================================================
// Konfiguration
// ============================================================

// Verkabelung — Kanal A = rechter Motor, Kanal B = linker Motor
constexpr int PIN_IN1 = 18, PIN_IN2 = 19, PIN_ENA = 23;   // rechts
constexpr int PIN_IN3 = 16, PIN_IN4 = 17, PIN_ENB = 22;   // links

// Ultraschall HC-SR04
constexpr int PIN_TRIG  = 4;
constexpr int PIN_ECHO  = 34;   // reiner Eingangs-Pin
constexpr int PIN_US_VCC = 13;  // Sensor-Strom von GPIO 13 (5V-Pin vom Adapterboard liefert nicht)

// WLAN (AccessPoint)
const char* AP_SSID = "ESP-Auto";
const char* AP_PASS = "fahrpw123";

// Fahrverhalten
constexpr int PWM_FREQ_HZ = 20000;
constexpr int PWM_RES_BITS = 8;

// Motor-Kalibrierung (anpassen, wenn das Auto driftet)
constexpr int LEFT_MIN = 60,  LEFT_MAX = 220;
constexpr int RIGHT_MIN = 75, RIGHT_MAX = 220;

// Regelung
constexpr int RAMP_STEP = 2;          // Geschwindigkeits-% pro Tick
constexpr int TICK_MS = 20;           // 50 Hz
constexpr int CMD_TIMEOUT_MS = 1500;  // ohne Befehl -> Stopp
constexpr int PING_EVERY_TICKS = 5;   // Abstandsmessung ~100 ms
constexpr int REPORT_EVERY_MS = 1000; // Abstand an Web-Client

// ============================================================
// Zustand
// ============================================================

WebServer httpServer(80);
WebSocketsServer wsServer(81);

struct DriveState {
  int targetLeft = 0, targetRight = 0;   // -100..100 %
  int currentLeft = 0, currentRight = 0;
  char command = 'X';                    // W/A/S/D/X
  uint32_t lastCommandMs = 0;
  int speedPct = 70;                     // vom Schieberegler
  int distanceCm = -1;                   // -1 = keine Messung
} drive;

// ============================================================
// Motor
// ============================================================

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void pwmWrite(int pin, int duty) { ledcWrite(pin, duty); }
#else
// Core 2.x: ledcWrite nimmt den Kanal, nicht den Pin.
// shortcut: Kanal 0/1 fest mit ENA/ENB verdrahtet, gilt bis Umbau auf freie Kanäle
int channelFor(int pin) { return (pin == PIN_ENA) ? 0 : 1; }
void pwmWrite(int pin, int duty) { ledcWrite(channelFor(pin), duty); }
#endif

void setupPwm() {
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttach(PIN_ENA, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcAttach(PIN_ENB, PWM_FREQ_HZ, PWM_RES_BITS);
#else
  ledcSetup(0, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcSetup(1, PWM_FREQ_HZ, PWM_RES_BITS);
  ledcAttachPin(PIN_ENA, 0);
  ledcAttachPin(PIN_ENB, 1);
#endif
}

// speed in -255..255, Vorzeichen = Richtung
void driveMotor(int pinA, int pinB, int pwmPin, int speed) {
  speed = constrain(speed, -255, 255);
  if (speed > 0) {
    digitalWrite(pinA, HIGH); digitalWrite(pinB, LOW);
  } else if (speed < 0) {
    digitalWrite(pinA, LOW); digitalWrite(pinB, HIGH);
    speed = -speed;
  } else {
    digitalWrite(pinA, LOW); digitalWrite(pinB, LOW);
  }
  pwmWrite(pwmPin, speed);
}

// -100..100 % in -255..255 PWM, pro Seite kalibriert
int speedToPwm(bool right, int speedPct) {
  if (speedPct == 0) return 0;
  const int lo = right ? RIGHT_MIN : LEFT_MIN;
  const int hi = right ? RIGHT_MAX : LEFT_MAX;
  const int mag = constrain(abs(speedPct), 0, 100);
  const int pwm = lo + (hi - lo) * mag / 100;
  return (speedPct < 0) ? -pwm : pwm;
}

void rampMotors() {
  drive.currentLeft  += constrain(drive.targetLeft  - drive.currentLeft,  -RAMP_STEP, RAMP_STEP);
  drive.currentRight += constrain(drive.targetRight - drive.currentRight, -RAMP_STEP, RAMP_STEP);
  driveMotor(PIN_IN3, PIN_IN4, PIN_ENB, speedToPwm(false, drive.currentLeft));   // links
  driveMotor(PIN_IN1, PIN_IN2, PIN_ENA, speedToPwm(true,  drive.currentRight)); // rechts
}

// Befehlsbuchstabe -> Zielgeschwindigkeiten beider Seiten
void updateTargets() {
  const int s = drive.speedPct;
  switch (drive.command) {
    case 'W': drive.targetLeft =  s; drive.targetRight =  s; break; // vor
    case 'S': drive.targetLeft = -s; drive.targetRight = -s; break; // zurück
    case 'A': drive.targetLeft = -s; drive.targetRight =  s; break; // Drehung links
    case 'D': drive.targetLeft =  s; drive.targetRight = -s; break; // Drehung rechts
    default:  drive.targetLeft =  0; drive.targetRight =  0; break; // Stopp
  }
}

// ============================================================
// Ultraschall
// ============================================================

void setupUltrasonic() {
  pinMode(PIN_US_VCC, OUTPUT); digitalWrite(PIN_US_VCC, HIGH);
  pinMode(PIN_TRIG, OUTPUT);   digitalWrite(PIN_TRIG, LOW);
  pinMode(PIN_ECHO, INPUT);
}

int measureDistanceCm() {
  digitalWrite(PIN_TRIG, LOW);  delayMicroseconds(4);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);
  const unsigned long us = pulseIn(PIN_ECHO, HIGH, 25000); // max ~4 m
  return us ? (int)(us / 58) : -1;
}

// ============================================================
// Netzwerk
// ============================================================

const char PAGE[] PROGMEM = R"html(<!doctype html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>ESP-Auto</title><style>
body{font-family:sans-serif;background:#111;color:#eee;margin:0;display:flex;flex-direction:column;align-items:center;justify-content:center;height:100vh;user-select:none;-webkit-user-select:none}
#dot{position:fixed;top:10px;right:10px;width:12px;height:12px;border-radius:50%;background:#333}
#pad{display:grid;grid-template:repeat(3,70px)/repeat(3,70px);gap:6px}
button{font-size:28px;border-radius:10px;border:1px solid #555;background:#333;color:#eee;touch-action:none}
button:active{background:#0a7}
</style></head><body>
<div id=dot></div>
<h2>ESP-Auto</h2>
<div id=pad>
  <div></div><button data-k="W">&#9650;</button><div></div>
  <button data-k="A">&#9664;</button><button data-k="X">&#9632;</button><button data-k="D">&#9654;</button>
  <div></div><button data-k="S">&#9660;</button><div></div>
</div>
<p>Tempo: <span id=v>70</span>%<input id=speed type=range min=20 max=100 value=70 style="width:220px">
<p>Abstand: <span id=d>–</span> cm</p>
<p>Am PC: WASD halten</p>
<script>
const keymap={w:"W",a:"A",s:"S",d:"D"};
let cur=null,ws=null,hb=null;
const dot=document.getElementById("dot");
const speed=document.getElementById("speed"),v=document.getElementById("v");
function sendSpeed(){if(ws&&ws.readyState==1)ws.send("V"+speed.value);v.textContent=speed.value}
speed.addEventListener("input",sendSpeed);
function conn(){
  ws=new WebSocket("ws://"+location.hostname+":81");
  ws.onopen=()=>{dot.style.background="#0a7";clearInterval(hb);hb=setInterval(()=>{if(cur)ws.send(cur)},250);sendSpeed();if(cur)ws.send(cur)};
  ws.onclose=()=>{dot.style.background="#c00";clearInterval(hb);setTimeout(conn,1000)};
  ws.onmessage=e=>{if(e.data[0]=="D")document.getElementById("d").textContent=e.data.slice(1)};
}
conn();
function press(k){cur=k;if(ws&&ws.readyState==1)ws.send(k)}
function release(){if(cur){cur=null;if(ws&&ws.readyState==1)ws.send("0")}}
document.addEventListener("keydown",e=>{const k=keymap[e.key.toLowerCase()];if(k&&!e.repeat){e.preventDefault();press(k)}});
document.addEventListener("keyup",e=>{if(keymap[e.key.toLowerCase()])release()});
document.querySelectorAll("button[data-k]").forEach(b=>{
  const k=b.dataset.k;
  b.addEventListener("pointerdown",e=>{e.preventDefault();press(k)});
  ["pointerup","pointerleave","pointercancel"].forEach(ev=>b.addEventListener(ev,release));
});
window.addEventListener("blur",release);
</script></body></html>)html";

// WebSocket: "W/A/S/D/X/0" = Befehl, "V<n>" = Tempo in %
void onWebSocket(uint8_t, WStype_t type, uint8_t* payload, size_t len) {
  if (type != WStype_TEXT || len == 0) return;
  if (payload[0] == 'V') {
    drive.speedPct = constrain(atoi((char*)payload + 1), 0, 100);
    Serial.printf("Tempo: %d\n", drive.speedPct);
  } else {
    drive.command = toupper(payload[0]);
    drive.lastCommandMs = millis();
    Serial.printf("WS: %c\n", drive.command);
  }
}

void setupNetwork() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.print("AP gestartet, IP: ");
  Serial.println(WiFi.softAPIP());

  httpServer.on("/", []() { httpServer.send_P(200, "text/html", PAGE); });
  httpServer.onNotFound([]() { httpServer.send(200, "text/plain", "Success"); });
  httpServer.begin();

  wsServer.begin();
  wsServer.onEvent(onWebSocket);
}

void broadcastDistance() {
  static uint32_t lastReportMs = 0;
  if (millis() - lastReportMs < REPORT_EVERY_MS) return;
  lastReportMs = millis();
  char msg[8];
  snprintf(msg, sizeof(msg), "D%d", drive.distanceCm);
  wsServer.broadcastTXT(msg);
}

// ============================================================
// Setup / Loop
// ============================================================

void setup() {
  Serial.begin(115200);
  Serial.println("VERSION: AUTO-CLEAN-V1");

  pinMode(PIN_IN1, OUTPUT); pinMode(PIN_IN2, OUTPUT);
  pinMode(PIN_IN3, OUTPUT); pinMode(PIN_IN4, OUTPUT);

  setupPwm();
  setupUltrasonic();
  setupNetwork();
}

void loop() {
  wsServer.loop();
  httpServer.handleClient();

  static uint32_t lastTickMs = 0;
  if (millis() - lastTickMs < TICK_MS) return;
  lastTickMs = millis();

  // Notfall-Stopp: keine Befehle mehr
  if (drive.lastCommandMs != 0 && millis() - drive.lastCommandMs > CMD_TIMEOUT_MS) {
    drive.command = 'X';
  }

  static uint8_t pingCounter = 0;
  if (++pingCounter >= PING_EVERY_TICKS) {
    pingCounter = 0;
    drive.distanceCm = measureDistanceCm();
    // Später hier: Buzzer-Logik (Piep wird schneller bei kleinerem Abstand)
  }

  broadcastDistance();
  updateTargets();
  rampMotors();
}
