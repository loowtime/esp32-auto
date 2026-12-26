/**
 * ESP-Auto: ESP32 + L298N + HC-SR04, Steuerung per Webseiten-Tasten/WASD.
 * AP "ESP-Auto" (fahrpw123), Browser: http://192.168.4.1, WebSocket Port 81.
 * Quelle: motor_receiver_web.ino — funktionsidentisch, kompakter gefasst.
 */
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>

// ----- Pins (Kanal A = rechts, Kanal B = links) -----
constexpr int IN1 = 18, IN2 = 19, ENA = 23;   // rechts
constexpr int IN3 = 16, IN4 = 17, ENB = 22;   // links
constexpr int TRIG = 4, ECHO = 34, US_VCC = 13;

// ----- Kalibrierung (anpassen, wenn das Auto driftet) -----
constexpr int L_MIN = 60, L_MAX = 220, R_MIN = 75, R_MAX = 220;

// ----- Fahrverhalten -----
constexpr int RAMP_STEP = 2;        // % pro Tick
constexpr int TICK_MS = 20;         // 50 Hz
constexpr int TIMEOUT_MS = 1500;    // ohne Befehl -> Stopp

WebServer http(80);
WebSocketsServer ws(81);

// Fahrzustand: Ziel in %, tatsächlich in %, Befehl, Tempo vom Schieberegler
int target[2] = {0, 0}, current[2] = {0, 0};  // [0]=links, [1]=rechts
char cmd = 'X';
int speedPct = 70;
uint32_t lastCmdMs = 0;
int distCm = -1;  // -1 = keine Messung

// ---------- Motor ----------

// PWM-Wert an einen Enable-Pin (Core 2.x will einen Kanal statt Pin)
void pwmWrite(int pin, int duty) {
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcWrite(pin, duty);
#else
  ledcWrite(pin == ENA ? 0 : 1, duty);
#endif
}

// speed in -255..255, Vorzeichen = Richtung
void driveMotor(int pinA, int pinB, int pwmPin, int speed) {
  digitalWrite(pinA, speed > 0); digitalWrite(pinB, speed < 0);
  pwmWrite(pwmPin, min(abs(speed), 255));
}

// -100..100 % in PWM, pro Seite kalibriert
int toPwm(int i, int pct) {
  if (!pct) return 0;
  const int lo = i ? R_MIN : L_MIN, hi = i ? R_MAX : L_MAX;
  return (pct < 0 ? -1 : 1) * (lo + (hi - lo) * min(abs(pct), 100) / 100);
}

// Ziel sanft anfahren (Ramp), dann beide Motoren setzen
void rampMotors() {
  for (int i = 0; i < 2; i++) {
    current[i] += constrain(target[i] - current[i], -RAMP_STEP, RAMP_STEP);
    const int pinA = i ? IN1 : IN3, pinB = i ? IN2 : IN4, pwmPin = i ? ENA : ENB;
    driveMotor(pinA, pinB, pwmPin, toPwm(i, current[i]));
  }
}

// Befehlsbuchstabe -> Ziel-% beider Seiten
void setTargets() {
  switch (cmd) {
    case 'W': target[0] =  speedPct; target[1] =  speedPct; break;
    case 'S': target[0] = -speedPct; target[1] = -speedPct; break;
    case 'A': target[0] = -speedPct; target[1] =  speedPct; break;
    case 'D': target[0] =  speedPct; target[1] = -speedPct; break;
    default:  target[0] =  0;        target[1] =  0;        break;
  }
}

// ---------- Ultraschall ----------

int measureCm() {
  digitalWrite(TRIG, LOW);  delayMicroseconds(4);
  digitalWrite(TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  const unsigned long us = pulseIn(ECHO, HIGH, 25000);  // max ~4 m
  return us ? us / 58 : -1;
}

// ---------- Netzwerk ----------

const char PAGE[] PROGMEM = R"html(<!doctype html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>ESP-Auto</title><style>
body{font-family:sans-serif;background:#111;color:#eee;margin:0;display:flex;flex-direction:column;align-items:center;justify-content:center;height:100vh;user-select:none;-webkit-user-select:none}
#dot{position:fixed;top:10px;right:10px;width:12px;height:12px;border-radius:50%;background:#333}
#pad{display:grid;grid-template:repeat(3,70px)/repeat(3,70px);gap:6px}
button{font-size:28px;border-radius:10px;border:1px solid #555;background:#333;color:#eee;touch-action:none}
button:active{background:#0a7}
</style></head><body>
<div id=dot></div><h2>ESP-Auto</h2>
<div id=pad>
  <div></div><button data-k="W">&#9650;</button><div></div>
  <button data-k="A">&#9664;</button><button data-k="X">&#9632;</button><button data-k="D">&#9654;</button>
  <div></div><button data-k="S">&#9660;</button><div></div>
</div>
<p>Tempo: <span id=v>70</span>%<input id=speed type=range min=20 max=100 value=70 style="width:220px">
<p>Abstand: <span id=d>–</span> cm</p>
<p>Am PC: WASD halten</p>
<script>
const map={w:"W",a:"A",s:"S",d:"D"};
let cur=null,ws=null,hb=null;
const dot=document.getElementById("dot"),slider=document.getElementById("speed");
function send(cmd){if(ws&&ws.readyState==1)ws.send(cmd)}
slider.oninput=()=>{send("V"+slider.value);document.getElementById("v").textContent=slider.value};
function conn(){
  ws=new WebSocket("ws://"+location.hostname+":81");
  ws.onopen=()=>{dot.style.background="#0a7";clearInterval(hb);hb=setInterval(()=>cur&&send(cur),250);slider.oninput();cur&&send(cur)};
  ws.onclose=()=>{dot.style.background="#c00";clearInterval(hb);setTimeout(conn,1000)};
  ws.onmessage=e=>{if(e.data[0]=="D")document.getElementById("d").textContent=e.data.slice(1)};
}
conn();
const press=k=>{cur=k;send(k)}, release=()=>{if(cur){cur=null;send("0")}};
document.addEventListener("keydown",e=>{const k=map[e.key.toLowerCase()];k&&!e.repeat&&(e.preventDefault(),press(k))});
document.addEventListener("keyup",e=>map[e.key.toLowerCase()]&&release());
document.querySelectorAll("button[data-k]").forEach(b=>{
  b.addEventListener("pointerdown",e=>(e.preventDefault(),press(b.dataset.k)));
  ["pointerup","pointerleave","pointercancel"].forEach(ev=>b.addEventListener(ev,release));
});
window.addEventListener("blur",release);
</script></body></html>)html";

// WebSocket: "W/A/S/D/X/0" = Befehl, "V<n>" = Tempo in %
void onWs(uint8_t, WStype_t type, uint8_t* payload, size_t len) {
  if (type != WStype_TEXT || !len) return;
  if (payload[0] == 'V') speedPct = constrain(atoi((char*)payload + 1), 0, 100);
  else { cmd = toupper(payload[0]); lastCmdMs = millis(); }
}

void setup() {
  Serial.begin(115200);
  Serial.println("VERSION: AUTO-CLEAN-V1");
  for (const int p : {IN1, IN2, IN3, IN4, ENA, ENB}) pinMode(p, OUTPUT);
  pinMode(US_VCC, OUTPUT); digitalWrite(US_VCC, HIGH);
  pinMode(TRIG, OUTPUT);   digitalWrite(TRIG, LOW);
  pinMode(ECHO, INPUT);
#if ESP_ARDUINO_VERSION < ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcSetup(0, 20000, 8); ledcSetup(1, 20000, 8);
  ledcAttachPin(ENA, 0);  ledcAttachPin(ENB, 1);
#else
  ledcAttach(ENA, 20000, 8); ledcAttach(ENB, 20000, 8);
#endif
  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP-Auto", "fahrpw123");
  Serial.print("AP gestartet, IP: ");
  Serial.println(WiFi.softAPIP());
  http.on("/", []() { http.send_P(200, "text/html", PAGE); });
  http.onNotFound([]() { http.send(200, "text/plain", "Success"); });
  http.begin();
  ws.begin();
  ws.onEvent(onWs);
}

void loop() {
  ws.loop();
  http.handleClient();

  static uint32_t lastTickMs = 0, lastReportMs = 0;
  if (millis() - lastTickMs < TICK_MS) return;
  lastTickMs = millis();

  if (lastCmdMs && millis() - lastCmdMs > TIMEOUT_MS) cmd = 'X';  // Notfall-Stopp
  static uint8_t tick = 0;
  if (++tick >= 5) { tick = 0; distCm = measureCm(); }  // ~ alle 100 ms

  if (millis() - lastReportMs > 1000) {  // Abstand an Web-Client
    lastReportMs = millis();
    char msg[8]; snprintf(msg, sizeof(msg), "D%d", distCm);
    ws.broadcastTXT(msg);
  }

  setTargets();
  rampMotors();
}
