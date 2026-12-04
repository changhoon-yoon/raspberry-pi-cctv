/**
 * 통합 서버: 마우스/키보드 + 스트리밍
 *
 * 라우팅:
 *   /          → 마우스/키보드 UI
 *   /stream    → 스트리밍 페이지
 *   /snapshot  → JPEG 프레임 (캡처보드)
 *   /all       → 마우스 + 스트리밍 통합 페이지
 *   WebSocket  → ESP32 마우스/키보드 명령 전달
 */

const express = require('express');
const http = require('http');
const { WebSocketServer, WebSocket } = require('ws');
const { spawn } = require('child_process');
const path = require('path');

const PORT = 8080;
const app = express();
const server = http.createServer(app);

// ============================================================
// 캡처보드 스트리밍 (FFmpeg → JPEG 프레임)
// ============================================================
let latestFrame = null;
let captureRunning = false;

function startCapture() {
  if (captureRunning) return;
  captureRunning = true;

  const ffmpeg = spawn('ffmpeg', [
    '-f', 'v4l2', '-input_format', 'mjpeg',
    '-video_size', '1280x720', '-framerate', '15',
    '-i', '/dev/video0',
    '-c:v', 'copy',
    '-f', 'image2pipe', '-vcodec', 'mjpeg', 'pipe:1'
  ], { stdio: ['ignore', 'pipe', 'ignore'] });

  let buffer = Buffer.alloc(0);

  ffmpeg.stdout.on('data', (chunk) => {
    buffer = Buffer.concat([buffer, chunk]);
    while (true) {
      const start = findMarker(buffer, 0xFF, 0xD8);
      const end = findMarker(buffer, 0xFF, 0xD9, start);
      if (start === -1 || end === -1) break;
      latestFrame = buffer.slice(start, end + 2);
      buffer = buffer.slice(end + 2);
    }
  });

  ffmpeg.on('close', () => {
    captureRunning = false;
    console.log('[Capture] FFmpeg stopped, restarting in 1s...');
    setTimeout(startCapture, 1000);
  });

  console.log('[Capture] FFmpeg started');
}

function findMarker(buf, b1, b2, from = 0) {
  for (let i = from; i < buf.length - 1; i++) {
    if (buf[i] === b1 && buf[i + 1] === b2) return i;
  }
  return -1;
}

// 캡처 시작
startCapture();

// ============================================================
// HTTP 라우팅
// ============================================================

// 정적 파일 서빙 (마우스/키보드 UI)
app.use(express.static(path.join(__dirname, 'public')));

// JPEG 스냅샷
app.get('/snapshot', (req, res) => {
  if (latestFrame) {
    res.writeHead(200, {
      'Content-Type': 'image/jpeg',
      'Content-Length': latestFrame.length,
      'Cache-Control': 'no-store',
    });
    res.end(latestFrame);
  } else {
    res.status(503).end('No frame');
  }
});

// 스트리밍 전용 페이지
app.get('/stream', (req, res) => {
  res.send(`<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Stream</title>
<meta name="viewport" content="width=device-width, initial-scale=1.0">
</head>
<body style="margin:0;background:#000;display:flex;justify-content:center;align-items:center;height:100vh">
<img id="cam" style="max-width:100%;max-height:100vh;object-fit:contain">
<script>
const img = document.getElementById('cam');
function load() { img.src = '/snapshot?t=' + Date.now(); }
img.onload = function() { setTimeout(load, 66); };
img.onerror = function() { setTimeout(load, 1000); };
load();
</script>
</body></html>`);
});

// 통합 페이지 (마우스 + 스트리밍)
app.get('/all', (req, res) => {
  res.send(`<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Remote Control + Stream</title>
<meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
<style>
  * { margin:0; padding:0; box-sizing:border-box; }
  body { height:100vh; display:flex; flex-direction:column; background:#1a1a2e; color:#eee; font-family:sans-serif; overflow:hidden; }
  #stream-view { flex:1; background:#000; display:flex; align-items:center; justify-content:center; min-height:0; }
  #stream-view img { max-width:100%; max-height:100%; object-fit:contain; }
  #controls { height:45vh; display:flex; flex-direction:column; }
  #status { text-align:center; padding:4px; font-size:12px; background:#16213e; }
  #status.connected { color:#0f0; }
  #status.disconnected { color:#f44; }
  #main { display:flex; flex:1; }
  #touchpad { flex:1; background:#16213e; border:2px solid #0f3460; border-radius:8px; margin:2px; display:flex; align-items:center; justify-content:center; touch-action:none; user-select:none; }
  #touchpad span { color:#555; font-size:14px; pointer-events:none; }
  #scroll-area { width:40px; background:#0a0a1a; border-left:2px solid #0f3460; touch-action:none; user-select:none; display:flex; align-items:center; justify-content:center; }
  #scroll-area span { color:#555; font-size:10px; writing-mode:vertical-rl; pointer-events:none; }
  #buttons { display:flex; height:44px; gap:2px; padding:2px; }
  #buttons button { flex:1; font-size:14px; font-weight:bold; border:none; border-radius:6px; color:#fff; cursor:pointer; }
  #btn-left { background:#0f3460; }
  #btn-right { background:#533483; }
  #keyboard-bar { display:flex; height:38px; padding:2px; }
  #keyboard-bar button { flex:1; font-size:14px; font-weight:bold; border:none; border-radius:6px; color:#fff; background:#1a5276; cursor:pointer; }
  #keyboard-bar button.active { background:#2ecc71; }
  #hidden-input { position:absolute; left:-9999px; opacity:0; }
</style>
</head>
<body>
<div id="stream-view"><img id="cam"></div>
<div id="controls">
  <div id="status" class="disconnected">Connecting...</div>
  <div id="main">
    <div id="touchpad"><span>Touchpad</span></div>
    <div id="scroll-area"><span>SCROLL</span></div>
  </div>
  <div id="buttons">
    <button id="btn-left">Left</button>
    <button id="btn-right">Right</button>
  </div>
  <div id="keyboard-bar"><button id="btn-keyboard">Keyboard</button></div>
</div>
<input id="hidden-input" type="text" autocomplete="off" autocorrect="off" autocapitalize="off" spellcheck="false">
<script>
// Stream
const cam = document.getElementById('cam');
function loadFrame() { cam.src = '/snapshot?t=' + Date.now(); }
cam.onload = function() { setTimeout(loadFrame, 66); };
cam.onerror = function() { setTimeout(loadFrame, 1000); };
loadFrame();

// WebSocket
let ws;
const statusEl = document.getElementById('status');
function connect() {
  const proto = location.protocol === 'https:' ? 'wss' : 'ws';
  ws = new WebSocket(proto + '://' + location.host);
  ws.onopen = () => { statusEl.textContent='Connected'; statusEl.className='connected'; };
  ws.onclose = () => { statusEl.textContent='Disconnected'; statusEl.className='disconnected'; setTimeout(connect,2000); };
}
connect();
function send(msg) { if(ws&&ws.readyState===WebSocket.OPEN) ws.send(msg); }

// Touchpad
const touchpad = document.getElementById('touchpad');
let tracking=false, lastX=0, lastY=0, twoFingerStart=false;
let lastTapTime=0, totalMoveDist=0;
const DOUBLE_TAP_MS=300, TAP_MOVE_THRESHOLD=10;
let accumDx=0, accumDy=0, sendTimer=null;
function flushMove() { if(accumDx||accumDy){send('M,'+accumDx+','+accumDy);accumDx=0;accumDy=0;} sendTimer=null; }
touchpad.addEventListener('touchstart',(e)=>{e.preventDefault();if(e.touches.length===2){twoFingerStart=true;return;}twoFingerStart=false;tracking=true;totalMoveDist=0;lastX=e.touches[0].clientX;lastY=e.touches[0].clientY;});
touchpad.addEventListener('touchmove',(e)=>{e.preventDefault();if(!tracking||e.touches.length!==1)return;twoFingerStart=false;const x=e.touches[0].clientX,y=e.touches[0].clientY;const dx=Math.round(x-lastX),dy=Math.round(y-lastY);accumDx+=dx;accumDy+=dy;totalMoveDist+=Math.abs(dx)+Math.abs(dy);lastX=x;lastY=y;if(!sendTimer)sendTimer=setTimeout(flushMove,16);});
touchpad.addEventListener('touchend',(e)=>{e.preventDefault();if(sendTimer){clearTimeout(sendTimer);sendTimer=null;}flushMove();if(twoFingerStart&&e.touches.length===0){send('C,R');twoFingerStart=false;}else if(e.touches.length===0&&totalMoveDist<=TAP_MOVE_THRESHOLD){const now=Date.now(),gap=now-lastTapTime;if(lastTapTime>0&&gap<DOUBLE_TAP_MS){send('C,L');lastTapTime=0;}else{lastTapTime=now;}}tracking=false;});

// Mouse events (PC)
let mouseTracking=false,mouseMoveDist=0,mouseLastTapTime=0;
touchpad.addEventListener('mousedown',(e)=>{if(e.button===2){send('C,R');return;}mouseTracking=true;mouseMoveDist=0;lastX=e.clientX;lastY=e.clientY;});
touchpad.addEventListener('mousemove',(e)=>{if(!mouseTracking)return;const dx=Math.round(e.clientX-lastX),dy=Math.round(e.clientY-lastY);mouseMoveDist+=Math.abs(dx)+Math.abs(dy);if(dx||dy){send('M,'+dx+','+dy);lastX=e.clientX;lastY=e.clientY;}});
touchpad.addEventListener('mouseup',(e)=>{mouseTracking=false;if(mouseMoveDist<=TAP_MOVE_THRESHOLD){const now=Date.now(),gap=now-mouseLastTapTime;if(mouseLastTapTime>0&&gap<DOUBLE_TAP_MS){send('C,L');mouseLastTapTime=0;}else{mouseLastTapTime=now;}}});
touchpad.addEventListener('contextmenu',(e)=>e.preventDefault());
touchpad.addEventListener('wheel',(e)=>{e.preventDefault();send('S,'+(e.deltaY>0?-1:1));},{passive:false});

// Scroll area
const scrollArea=document.getElementById('scroll-area');let scrollLastY=0;
scrollArea.addEventListener('touchstart',(e)=>{e.preventDefault();scrollLastY=e.touches[0].clientY;});
scrollArea.addEventListener('touchmove',(e)=>{e.preventDefault();const y=e.touches[0].clientY,dy=Math.round(scrollLastY-y);if(Math.abs(dy)>=5){send('S,'+(dy>0?1:-1));scrollLastY=y;}});

// Buttons
document.getElementById('btn-left').addEventListener('click',()=>send('C,L'));
document.getElementById('btn-right').addEventListener('click',()=>send('C,R'));

// Keyboard
const hiddenInput=document.getElementById('hidden-input'),kbBtn=document.getElementById('btn-keyboard');
let kbActive=false;
kbBtn.addEventListener('click',()=>{if(kbActive){hiddenInput.blur();kbActive=false;kbBtn.classList.remove('active');kbBtn.textContent='Keyboard';}else{hiddenInput.focus();kbActive=true;kbBtn.classList.add('active');kbBtn.textContent='Keyboard ON';}});
hiddenInput.addEventListener('blur',()=>{kbActive=false;kbBtn.classList.remove('active');kbBtn.textContent='Keyboard';});
const MODIFIER_KEYS=['Control','Shift','Alt','Meta'];
document.addEventListener('keydown',(e)=>{if(!kbActive&&!e.target.matches('#touchpad,body,html'))return;e.preventDefault();if(MODIFIER_KEYS.includes(e.key)){send('KD,'+e.key);}else{send('K,'+(e.key.length===1?e.key.toLowerCase():e.key));}});
document.addEventListener('keyup',(e)=>{if(!kbActive&&!e.target.matches('#touchpad,body,html'))return;e.preventDefault();if(MODIFIER_KEYS.includes(e.key))send('KU,'+e.key);});
hiddenInput.addEventListener('beforeinput',(e)=>{if(e.inputType==='insertLineBreak'||e.inputType==='insertParagraph'){e.preventDefault();send('K,Enter');return;}if(e.inputType==='deleteContentBackward'){e.preventDefault();send('K,Backspace');return;}if(e.inputType==='deleteContentForward'){e.preventDefault();send('K,Delete');return;}});
hiddenInput.addEventListener('input',(e)=>{if(e.data){for(const ch of e.data)send('K,'+ch);}hiddenInput.value='';});
</script>
</body></html>`);
});

// ============================================================
// WebSocket 서버 (브라우저 ↔ ESP32 중계)
// ============================================================
const wss = new WebSocketServer({
  server,
  perMessageDeflate: false,
});

let espClient = null;
const browsers = new Set();

wss.on('connection', (ws, req) => {
  req.socket.setNoDelay(true);
  const ip = req.socket.remoteAddress;
  console.log(`[WS] New connection from ${ip}`);

  ws.on('message', (data) => {
    const msg = data.toString();
    if (msg === 'ESP32') {
      espClient = ws;
      console.log('[WS] ESP32 registered');
      return;
    }
    if (espClient && espClient.readyState === WebSocket.OPEN) {
      espClient.send(msg);
    }
  });

  ws.on('close', () => {
    if (ws === espClient) {
      espClient = null;
      console.log('[WS] ESP32 disconnected');
    } else {
      browsers.delete(ws);
      console.log('[WS] Browser disconnected');
    }
  });

  browsers.add(ws);
});

// ============================================================
// 서버 시작
// ============================================================
server.listen(PORT, '0.0.0.0', () => {
  console.log(`Server running on http://0.0.0.0:${PORT}`);
  console.log('  /       → Mouse/Keyboard UI');
  console.log('  /stream → Stream only');
  console.log('  /all    → Mouse + Stream');
});
