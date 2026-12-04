/**
 * ESP32-S3 USB HID Mouse + Keyboard (Direct Wi-Fi Server 버전)
 *
 * ESP32가 직접 웹서버 + WebSocket 서버를 실행하여
 * 브라우저에서 바로 접속, 마우스와 키보드를 제어한다.
 * 라즈베리파이 중계 없이 1홉으로 동작.
 *
 * 명령 프로토콜 (텍스트):
 *   M,dx,dy    - 마우스 이동
 *   C,L        - 좌클릭
 *   C,R        - 우클릭
 *   S,amount   - 스크롤
 *   P,L        - 좌버튼 누르기 (드래그 시작)
 *   R,L        - 좌버튼 떼기 (드래그 종료)
 *   K,key      - 키 입력 (예: K,a  K,Enter  K,Backspace)
 *   KD,key     - 키 누르기 (조합키용)
 *   KU,key     - 키 떼기 (조합키용)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include "USB.h"
#include "USBHIDMouse.h"
#include "USBHIDKeyboard.h"

// ============================================================
// Wi-Fi 설정 — 본인 환경에 맞게 수정
// ============================================================
const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// ============================================================
// 전역 객체
// ============================================================
USBHIDMouse Mouse;
USBHIDKeyboard Keyboard;
WebServer httpServer(80);
WebSocketsServer wsServer(81);

// ============================================================
// 웹페이지 HTML (ESP32 플래시에 내장)
// ============================================================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="ko">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
<title>Remote Mouse</title>
<style>
  * { margin: 0; padding: 0; box-sizing: border-box; }
  html, body { height: 100%; overflow: hidden; font-family: sans-serif; background: #1a1a2e; color: #eee; }

  #status {
    text-align: center;
    padding: 8px;
    font-size: 14px;
    background: #16213e;
  }
  #status.connected { color: #0f0; }
  #status.disconnected { color: #f44; }

  #buttons {
    display: flex;
    height: 60px;
    gap: 4px;
    padding: 4px;
  }
  #buttons button {
    flex: 1;
    font-size: 16px;
    font-weight: bold;
    border: none;
    border-radius: 8px;
    color: #fff;
    cursor: pointer;
    -webkit-tap-highlight-color: transparent;
  }
  #btn-left { background: #0f3460; }
  #btn-right { background: #533483; }
  #btn-left:active { background: #1a5276; }
  #btn-right:active { background: #6c3d99; }

  #touchpad {
    flex: 1;
    background: #16213e;
    border: 2px solid #0f3460;
    border-radius: 12px;
    margin: 4px;
    display: flex;
    align-items: center;
    justify-content: center;
    touch-action: none;
    user-select: none;
    -webkit-user-select: none;
  }
  #touchpad span {
    color: #555;
    font-size: 18px;
    pointer-events: none;
  }

  #scroll-area {
    width: 50px;
    background: #0a0a1a;
    border-left: 2px solid #0f3460;
    display: flex;
    align-items: center;
    justify-content: center;
    touch-action: none;
    user-select: none;
  }
  #scroll-area span {
    color: #555;
    font-size: 12px;
    writing-mode: vertical-rl;
    pointer-events: none;
  }

  #main {
    display: flex;
    flex: 1;
    height: calc(100% - 68px - 60px - 50px);
  }

  #keyboard-bar {
    display: flex;
    height: 50px;
    padding: 4px;
  }
  #keyboard-bar button {
    flex: 1;
    font-size: 16px;
    font-weight: bold;
    border: none;
    border-radius: 8px;
    color: #fff;
    background: #1a5276;
    cursor: pointer;
    -webkit-tap-highlight-color: transparent;
  }
  #keyboard-bar button:active { background: #2471a3; }
  #keyboard-bar button.active { background: #2ecc71; }

  #hidden-input {
    position: absolute;
    left: -9999px;
    opacity: 0;
  }
</style>
</head>
<body>

<div id="status" class="disconnected">Connecting...</div>

<div id="main">
  <div id="touchpad"><span>Touchpad</span></div>
  <div id="scroll-area"><span>SCROLL</span></div>
</div>

<div id="buttons">
  <button id="btn-left">Left Click</button>
  <button id="btn-right">Right Click</button>
</div>

<div id="keyboard-bar">
  <button id="btn-keyboard">Keyboard</button>
</div>

<input id="hidden-input" type="text" autocomplete="off" autocorrect="off" autocapitalize="off" spellcheck="false">

<script>
// ---- WebSocket ----
let ws;
const statusEl = document.getElementById('status');

function connect() {
  // WebSocket은 포트 81로 접속 (HTTP는 80, WS는 81)
  const host = location.hostname;
  ws = new WebSocket(`ws://${host}:81`);
  ws.onopen = () => {
    statusEl.textContent = 'Connected';
    statusEl.className = 'connected';
  };
  ws.onclose = () => {
    statusEl.textContent = 'Disconnected - reconnecting...';
    statusEl.className = 'disconnected';
    setTimeout(connect, 2000);
  };
}
connect();

function send(msg) {
  if (ws && ws.readyState === WebSocket.OPEN) ws.send(msg);
}

// ---- Touchpad (mouse move) ----
const touchpad = document.getElementById('touchpad');
let tracking = false;
let lastX = 0, lastY = 0;
let twoFingerStart = false;

// 더블탭 → 좌클릭
let lastTapTime = 0;
let totalMoveDist = 0;
const DOUBLE_TAP_MS = 300;
const TAP_MOVE_THRESHOLD = 10;

// 쓰로틀링: dx/dy를 누적하고 16ms(~60fps)마다 전송
let accumDx = 0, accumDy = 0;
let sendTimer = null;
const SEND_INTERVAL = 16;

function flushMove() {
  if (accumDx !== 0 || accumDy !== 0) {
    send(`M,${accumDx},${accumDy}`);
    accumDx = 0;
    accumDy = 0;
  }
  sendTimer = null;
}

touchpad.addEventListener('touchstart', (e) => {
  e.preventDefault();
  if (e.touches.length === 2) {
    twoFingerStart = true;
    return;
  }
  twoFingerStart = false;
  tracking = true;
  totalMoveDist = 0;
  lastX = e.touches[0].clientX;
  lastY = e.touches[0].clientY;
});

touchpad.addEventListener('touchmove', (e) => {
  e.preventDefault();
  if (!tracking || e.touches.length !== 1) return;
  twoFingerStart = false;
  const x = e.touches[0].clientX;
  const y = e.touches[0].clientY;
  const ddx = Math.round(x - lastX);
  const ddy = Math.round(y - lastY);
  accumDx += ddx;
  accumDy += ddy;
  totalMoveDist += Math.abs(ddx) + Math.abs(ddy);
  lastX = x;
  lastY = y;
  if (!sendTimer) {
    sendTimer = setTimeout(flushMove, SEND_INTERVAL);
  }
});

touchpad.addEventListener('touchend', (e) => {
  e.preventDefault();
  if (sendTimer) { clearTimeout(sendTimer); sendTimer = null; }
  flushMove();
  statusEl.textContent = `end: fingers=${e.touches.length} move=${totalMoveDist} 2f=${twoFingerStart}`;
  if (twoFingerStart && e.touches.length === 0) {
    send('C,R');
    twoFingerStart = false;
  } else if (e.touches.length === 0 && totalMoveDist <= TAP_MOVE_THRESHOLD) {
    const now = Date.now();
    const gap = now - lastTapTime;
    if (lastTapTime > 0 && gap < DOUBLE_TAP_MS) {
      send('C,L');
      statusEl.textContent = `Click! (${gap}ms, ${totalMoveDist}px)`;
      lastTapTime = 0;
    } else {
      lastTapTime = now;
      statusEl.textContent = `Tap 1 (move:${totalMoveDist}px)`;
    }
  }
  tracking = false;
});

// ---- 마우스 이벤트 (PC 브라우저용) ----
let mouseTracking = false;
let mouseMoveDist = 0;
let mouseLastTapTime = 0;

touchpad.addEventListener('mousedown', (e) => {
  if (e.button === 2) {
    send('C,R');
    return;
  }
  mouseTracking = true;
  mouseMoveDist = 0;
  lastX = e.clientX;
  lastY = e.clientY;
});

touchpad.addEventListener('mousemove', (e) => {
  if (!mouseTracking) return;
  const dx = Math.round(e.clientX - lastX);
  const dy = Math.round(e.clientY - lastY);
  mouseMoveDist += Math.abs(dx) + Math.abs(dy);
  if (dx !== 0 || dy !== 0) {
    send(`M,${dx},${dy}`);
    lastX = e.clientX;
    lastY = e.clientY;
  }
});

touchpad.addEventListener('mouseup', (e) => {
  mouseTracking = false;
  if (mouseMoveDist <= TAP_MOVE_THRESHOLD) {
    const now = Date.now();
    const gap = now - mouseLastTapTime;
    if (mouseLastTapTime > 0 && gap < DOUBLE_TAP_MS) {
      send('C,L');
      mouseLastTapTime = 0;
    } else {
      mouseLastTapTime = now;
    }
  }
});

touchpad.addEventListener('contextmenu', (e) => e.preventDefault());

// PC 스크롤: 마우스 휠
touchpad.addEventListener('wheel', (e) => {
  e.preventDefault();
  send(`S,${e.deltaY > 0 ? -1 : 1}`);
}, { passive: false });

// ---- Scroll area ----
const scrollArea = document.getElementById('scroll-area');
let scrollLastY = 0;

scrollArea.addEventListener('touchstart', (e) => {
  e.preventDefault();
  scrollLastY = e.touches[0].clientY;
});

scrollArea.addEventListener('touchmove', (e) => {
  e.preventDefault();
  const y = e.touches[0].clientY;
  const dy = Math.round(scrollLastY - y);
  if (Math.abs(dy) >= 5) {
    send(`S,${dy > 0 ? 1 : -1}`);
    scrollLastY = y;
  }
});

// ---- Buttons ----
document.getElementById('btn-left').addEventListener('click', () => send('C,L'));
document.getElementById('btn-right').addEventListener('click', () => send('C,R'));

// ---- Keyboard ----
const hiddenInput = document.getElementById('hidden-input');
const kbBtn = document.getElementById('btn-keyboard');
let kbActive = false;

kbBtn.addEventListener('click', () => {
  if (kbActive) {
    hiddenInput.blur();
    kbActive = false;
    kbBtn.classList.remove('active');
    kbBtn.textContent = 'Keyboard';
  } else {
    hiddenInput.focus();
    kbActive = true;
    kbBtn.classList.add('active');
    kbBtn.textContent = 'Keyboard ON';
  }
});

hiddenInput.addEventListener('blur', () => {
  kbActive = false;
  kbBtn.classList.remove('active');
  kbBtn.textContent = 'Keyboard';
});

// 키 입력 감지 (스마트폰 + PC 공통)
const MODIFIER_KEYS = ['Control', 'Shift', 'Alt', 'Meta'];

document.addEventListener('keydown', (e) => {
  if (!kbActive && !e.target.matches('#touchpad, body, html')) return;
  e.preventDefault();
  if (MODIFIER_KEYS.includes(e.key)) {
    send(`KD,${e.key}`);
  } else {
    const key = e.key.length === 1 ? e.key.toLowerCase() : e.key;
    send(`K,${key}`);
  }
});

document.addEventListener('keyup', (e) => {
  if (!kbActive && !e.target.matches('#touchpad, body, html')) return;
  e.preventDefault();
  if (MODIFIER_KEYS.includes(e.key)) {
    send(`KU,${e.key}`);
  }
});

// 스마트폰: beforeinput으로 Enter/Delete 등 특수키 감지
hiddenInput.addEventListener('beforeinput', (e) => {
  if (e.inputType === 'insertLineBreak' || e.inputType === 'insertParagraph') {
    e.preventDefault();
    send('K,Enter');
    return;
  }
  if (e.inputType === 'deleteContentBackward') {
    e.preventDefault();
    send('K,Backspace');
    return;
  }
  if (e.inputType === 'deleteContentForward') {
    e.preventDefault();
    send('K,Delete');
    return;
  }
});

// 스마트폰: input 이벤트로 텍스트 입력 감지 (keydown이 안 되는 경우 대비)
hiddenInput.addEventListener('input', (e) => {
  const data = e.data;
  if (data) {
    for (const ch of data) {
      send(`K,${ch}`);
    }
  }
  hiddenInput.value = '';
});
</script>

</body>
</html>
)rawliteral";

// ============================================================
// 마우스 동작 함수
// ============================================================

void moveMouse(int dx, int dy) {
  dx = constrain(dx, -127, 127);
  dy = constrain(dy, -127, 127);
  Mouse.move((int8_t)dx, (int8_t)dy, 0);
}

void clickLeft()   { Mouse.click(MOUSE_LEFT); }
void clickRight()  { Mouse.click(MOUSE_RIGHT); }
void scroll(int amount) {
  amount = constrain(amount, -127, 127);
  Mouse.move(0, 0, (int8_t)amount);
}
void pressLeft()   { Mouse.press(MOUSE_LEFT); }
void releaseLeft() { Mouse.release(MOUSE_LEFT); }

// ============================================================
// 키보드: 브라우저 key 이름 → USB HID 키코드 변환
// ============================================================

// 특수키: Arduino 키코드 매핑 (press/release 용)
// press()는 0x80~0x87을 modifier, 0x88+를 non-printing key로 처리
uint8_t mapArduinoKey(const char* key) {
  if (strcmp(key, "Enter") == 0)       return KEY_RETURN;     // 0xB0
  if (strcmp(key, "Backspace") == 0)   return KEY_BACKSPACE;  // 0xB2
  if (strcmp(key, "Tab") == 0)         return KEY_TAB;        // 0xB3
  if (strcmp(key, "Escape") == 0)      return KEY_ESC;        // 0xB1
  if (strcmp(key, "Delete") == 0)      return KEY_DELETE;     // 0xD4
  if (strcmp(key, "CapsLock") == 0)    return KEY_CAPS_LOCK;  // 0xC1
  if (strcmp(key, "Insert") == 0)      return KEY_INSERT;     // 0xD1
  if (strcmp(key, "Home") == 0)        return KEY_HOME;       // 0xD2
  if (strcmp(key, "End") == 0)         return KEY_END;        // 0xD5
  if (strcmp(key, "PageUp") == 0)      return KEY_PAGE_UP;    // 0xD3
  if (strcmp(key, "PageDown") == 0)    return KEY_PAGE_DOWN;  // 0xD6
  if (strcmp(key, "ArrowUp") == 0)     return KEY_UP_ARROW;   // 0xDA
  if (strcmp(key, "ArrowDown") == 0)   return KEY_DOWN_ARROW; // 0xD9
  if (strcmp(key, "ArrowLeft") == 0)   return KEY_LEFT_ARROW; // 0xD8
  if (strcmp(key, "ArrowRight") == 0)  return KEY_RIGHT_ARROW;// 0xD7
  if (strcmp(key, "F1") == 0)          return KEY_F1;
  if (strcmp(key, "F2") == 0)          return KEY_F2;
  if (strcmp(key, "F3") == 0)          return KEY_F3;
  if (strcmp(key, "F4") == 0)          return KEY_F4;
  if (strcmp(key, "F5") == 0)          return KEY_F5;
  if (strcmp(key, "F6") == 0)          return KEY_F6;
  if (strcmp(key, "F7") == 0)          return KEY_F7;
  if (strcmp(key, "F8") == 0)          return KEY_F8;
  if (strcmp(key, "F9") == 0)          return KEY_F9;
  if (strcmp(key, "F10") == 0)         return KEY_F10;
  if (strcmp(key, "F11") == 0)         return KEY_F11;
  if (strcmp(key, "F12") == 0)         return KEY_F12;
  // 모디파이어
  if (strcmp(key, "Control") == 0)     return KEY_LEFT_CTRL;  // 0x80
  if (strcmp(key, "Shift") == 0)       return KEY_LEFT_SHIFT; // 0x81
  if (strcmp(key, "Alt") == 0)         return KEY_LEFT_ALT;   // 0x82
  if (strcmp(key, "Meta") == 0)        return KEY_LEFT_GUI;   // 0x83
  return 0;
}

void pressKey(const char* key) {
  uint8_t k = mapArduinoKey(key);
  if (k) { Keyboard.press(k); return; }
  if (strlen(key) == 1) { Keyboard.press(key[0]); }
}

void releaseKey(const char* key) {
  uint8_t k = mapArduinoKey(key);
  if (k) { Keyboard.release(k); return; }
  if (strlen(key) == 1) { Keyboard.release(key[0]); }
}

void typeKey(const char* key) {
  uint8_t k = mapArduinoKey(key);
  if (k) { Keyboard.press(k); delay(50); Keyboard.release(k); return; }
  if (strlen(key) == 1) { Keyboard.press(key[0]); delay(50); Keyboard.release(key[0]); }
}

// ============================================================
// 명령 파싱
// ============================================================

void handleMessage(const char* msg) {
  char type = msg[0];

  if (type == 'M' && msg[1] == ',') {
    int dx = 0, dy = 0;
    sscanf(msg + 2, "%d,%d", &dx, &dy);
    moveMouse(dx, dy);
  }
  else if (type == 'C' && msg[1] == ',') {
    if (msg[2] == 'L') clickLeft();
    else if (msg[2] == 'R') clickRight();
  }
  else if (type == 'S' && msg[1] == ',') {
    int amount = atoi(msg + 2);
    scroll(amount);
  }
  else if (type == 'P' && msg[1] == ',') {
    if (msg[2] == 'L') pressLeft();
  }
  else if (type == 'R' && msg[1] == ',') {
    if (msg[2] == 'L') releaseLeft();
  }
  else if (type == 'K' && msg[1] == ',') {
    // K,key — 키 입력 (press + release)
    typeKey(msg + 2);
  }
  else if (type == 'K' && msg[1] == 'D' && msg[2] == ',') {
    // KD,key — 키 누르기 (조합키용)
    pressKey(msg + 3);
  }
  else if (type == 'K' && msg[1] == 'U' && msg[2] == ',') {
    // KU,key — 키 떼기 (조합키용)
    releaseKey(msg + 3);
  }
}

// ============================================================
// WebSocket 이벤트 핸들러 (서버 모드)
// ============================================================

void wsEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_DISCONNECTED:
      Serial.printf("[WS] Client #%u disconnected\n", num);
      break;
    case WStype_CONNECTED:
      Serial.printf("[WS] Client #%u connected\n", num);
      break;
    case WStype_TEXT: {
      static unsigned long lastMsg = 0;
      unsigned long now = micros();
      unsigned long gap = now - lastMsg;
      if (payload[0] == 'M') {
        Serial.printf("[T] gap=%luus msg=%s\n", gap, (const char*)payload);
      }
      lastMsg = now;
      handleMessage((const char*)payload);
      break;
    }
    default:
      break;
  }
}

// ============================================================
// Arduino 진입점
// ============================================================

void setup() {
  // USB HID 마우스 + 키보드 초기화
  Mouse.begin();
  Keyboard.begin();
  USB.begin();

  // 시리얼 초기화 (디버그용)
  Serial.begin(115200);
  unsigned long start = millis();
  while (!Serial && millis() - start < 3000) {
    delay(10);
  }
  delay(500);

  Serial.println("=== ESP32-S3 USB HID Mouse (Direct Server) ===");

  // Wi-Fi 접속
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Wi-Fi connecting");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.printf("\nWi-Fi connected! IP: %s\n", WiFi.localIP().toString().c_str());

  // HTTP 웹서버 시작 (포트 80) — 웹페이지 서빙
  httpServer.on("/", []() {
    httpServer.send_P(200, "text/html", INDEX_HTML);
  });
  httpServer.begin();
  Serial.println("HTTP server started on port 80");

  // WebSocket 서버 시작 (포트 81)
  wsServer.begin();
  wsServer.onEvent(wsEvent);
  Serial.println("WebSocket server started on port 81");

  Serial.printf("Open http://%s in your browser\n", WiFi.localIP().toString().c_str());
}

void loop() {
  httpServer.handleClient();
  wsServer.loop();
}
