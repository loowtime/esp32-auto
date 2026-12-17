// ===== EMPFÄNGER: ESP32 + L298N, Steuerung über eigene Webseite (WASD) =====
// Eigenes WLAN: SSID "ESP-Auto", im Browser http://192.168.4.1 öffnen.
// Befehle laufen über eine dauerhafte WebSocket-Verbindung (Port 81):
// keine HTTP-Anfragen mehr -> keine Staus/Verzögerungen.

#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>

// ---------- Pins (echte Verkabelung) ----------
const int IN1 = 18, IN2 = 19, ENA = 23; // Kanal A -> rechter Motor
const int IN3 = 16, IN4 = 17, ENB = 22; // Kanal B -> linker Motor

// ---------- Ultraschall (HC-SR04) ----------
const int TRIG = 4, ECHO = 34; // Echo am reinen Eingangs-Pin 34
const int US_VCC = 13;         // shortcut: Sensor-Strom kommt von GPIO 13, 5V-Pin vom Adapterboard liefert nicht
int dist = -1;                // cm, -1 = keine Messung

// ---------- Kalibrierung (HIER ANPASSEN, wenn Auto driftet) ----------
const int L_MIN = 60, L_MAX = 220;
const int R_MIN = 75, R_MAX = 220;

// ---------- Fahrverhalten ----------
int speedPct = 70;  // Tempo in % (auf der Webseite per Schieberegler einstellbar)
const int RAMP_STEP = 2;    // Geschwindigkeits-% pro Tick (größer = zackiger)
const int TICK      = 20;   // ms pro Regel-Tick (50 Hz)
const int TIMEOUT   = 1500; // ms ohne Befehl -> Stopp (Notfall)

WebServer server(80);
WebSocketsServer wsServer(81);

// ---------- Webseite ----------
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

// ---------- Motor-Hilfen ----------
void driveMotor(int pinA, int pinB, int pwmOut, int speed) {
  speed = constrain(speed, -255, 255);
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  const int ch = pwmOut; // 3.x: ledcWrite nimmt den Pin
#else
  const int ch = (pwmOut == ENA) ? 0 : 1; // 2.x: ledcWrite nimmt den Kanal
#endif
  if (speed > 0) {
    digitalWrite(pinA, HIGH); digitalWrite(pinB, LOW); ledcWrite(ch, speed);
  } else if (speed < 0) {
    digitalWrite(pinA, LOW); digitalWrite(pinB, HIGH); ledcWrite(ch, -speed);
  } else {
    digitalWrite(pinA, LOW); digitalWrite(pinB, LOW); ledcWrite(ch, 0);
  }
}

int speedToPwm(bool right, int speed) {
  const int mn = right ? R_MIN : L_MIN;
  const int mx = right ? R_MAX : L_MAX;
  int mag = constrain(abs(speed), 0, 100);
  if (mag == 0) return 0;
  int pwm = mn + (mx - mn) * mag / 100;
  return (speed < 0) ? -pwm : pwm;
}

// ---------- Regelung ----------
int targetL = 0, targetR = 0;
int curL = 0, curR = 0;
char cmd = 'X';
uint32_t lastCmd = 0;

// WebSocket: Text "W","A","S","D","X","0" setzen den Befehl
void onWs(uint8_t n, WStype_t type, uint8_t *payload, size_t len) {
  if (type == WStype_TEXT && len > 0) {
    if (payload[0] == 'V') { // "V<n>" = Tempo in % vom Schieberegler
      speedPct = constrain(atoi((char*)payload + 1), 0, 100);
      Serial.printf("Tempo: %d\n", speedPct);
    } else {
      cmd = toupper(payload[0]);
      lastCmd = millis();
      Serial.printf("WS: %c\n", cmd);
    }
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println("VERSION: AUTO-GUT-V1 (Ultraschall, Rueckdrift-VORHER)");
  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);
  pinMode(US_VCC, OUTPUT); digitalWrite(US_VCC, HIGH);
  pinMode(TRIG, OUTPUT); digitalWrite(TRIG, LOW);
  pinMode(ECHO, INPUT);

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  ledcAttach(ENA, 20000, 8);
  ledcAttach(ENB, 20000, 8);
#else
  ledcSetup(0, 20000, 8);
  ledcSetup(1, 20000, 8);
  ledcAttachPin(ENA, 0);
  ledcAttachPin(ENB, 1);
#endif

  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP-Auto", "fahrpw123");
  Serial.print("AP gestartet, IP: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.onNotFound([]() { server.send(200, "text/plain", "Success"); });
  server.begin();

  wsServer.begin();
  wsServer.onEvent(onWs);
}

void updateTargets() {
  switch (cmd) {
    case 'W': targetL =  speedPct; targetR =  speedPct; break;
    case 'S': targetL = -speedPct; targetR = -speedPct; break;
    case 'A': targetL = -speedPct; targetR =  speedPct; break; // A: links drehen auf der Stelle
    case 'D': targetL =  speedPct; targetR = -speedPct; break;
    default:  targetL = 0;       targetR = 0;       break;
  }
}

void ramp() {
  curL += constrain(targetL - curL, -RAMP_STEP, RAMP_STEP);
  curR += constrain(targetR - curR, -RAMP_STEP, RAMP_STEP);
  driveMotor(IN3, IN4, ENB, speedToPwm(false, curL)); // Kanal B = links
  driveMotor(IN1, IN2, ENA, speedToPwm(true,  curR)); // Kanal A = rechts
}

void loop() {
  wsServer.loop();
  server.handleClient();

  static uint32_t lastTick = 0;
  if (millis() - lastTick < TICK) return;
  lastTick = millis();

  if (lastCmd != 0 && millis() - lastCmd > TIMEOUT) cmd = 'X';

  // Ultraschall: alle 5 Ticks (~100 ms) messen, 1x pro Sekunde senden
  static uint8_t pingTick = 0;
  if (++pingTick >= 5) {
    pingTick = 0;
    digitalWrite(TRIG, LOW);  delayMicroseconds(4);
    digitalWrite(TRIG, HIGH); delayMicroseconds(10);
    digitalWrite(TRIG, LOW);
    unsigned long us = pulseIn(ECHO, HIGH, 25000); // max ~4 m
    dist = us ? (int)(us / 58) : -1;
    // Später hier: Buzzer-Logik (Piep wird schneller bei kleinerem Abstand)
  }
  static uint32_t lastSend = 0;
  if (millis() - lastSend > 1000) {
    lastSend = millis();
    char msg[8]; snprintf(msg, sizeof(msg), "D%d", dist);
    wsServer.broadcastTXT(msg);
  }

  updateTargets();
  ramp();
}
