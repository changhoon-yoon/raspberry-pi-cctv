/**
 * ESP32 리버스 프록시 서버
 *
 * ESP32의 HTTP(80) + WebSocket(81)을 하나의 포트(8080)로 합쳐서
 * ngrok 등 터널 서비스로 외부 노출 가능하게 한다.
 *
 * 사용법:
 *   node proxy.js
 *   ngrok http 8080
 */

const http = require('http');
const { WebSocketServer, WebSocket } = require('ws');

const ESP32_IP = process.env.ESP32_IP || 'esp32.local';
const ESP32_HTTP_PORT = 80;
const ESP32_WS_PORT = 81;
const PROXY_PORT = 8080;

// HTTP 프록시: 웹페이지 요청을 ESP32로 전달하되, WS 주소를 수정
const server = http.createServer((req, res) => {
  const options = {
    hostname: ESP32_IP,
    port: ESP32_HTTP_PORT,
    path: req.url,
    method: req.method,
    headers: req.headers,
  };

  const proxyReq = http.request(options, (proxyRes) => {
    let body = '';
    proxyRes.on('data', (chunk) => { body += chunk; });
    proxyRes.on('end', () => {
      // HTML 내의 WebSocket URL을 수정: ws://host:81 → 같은 origin
      const modified = body.replace(
        /ws = new WebSocket\(`ws:\/\/\$\{host\}:81`\)/,
        `ws = new WebSocket((location.protocol === 'https:' ? 'wss' : 'ws') + '://' + location.host)`
      );
      res.writeHead(proxyRes.statusCode, proxyRes.headers);
      res.end(modified);
    });
  });

  proxyReq.on('error', (err) => {
    console.error('[HTTP] ESP32 connection error:', err.message);
    res.writeHead(502);
    res.end('ESP32 not reachable');
  });

  proxyReq.end();
});

// WebSocket 프록시: 브라우저 ↔ ESP32 양방향 중계
const wss = new WebSocketServer({ server });

wss.on('connection', (clientWs, req) => {
  console.log('[WS] Browser connected');

  const esp32Ws = new WebSocket(`ws://${ESP32_IP}:${ESP32_WS_PORT}`);

  esp32Ws.on('open', () => {
    console.log('[WS] Connected to ESP32');
  });

  // 브라우저 → ESP32
  clientWs.on('message', (data) => {
    if (esp32Ws.readyState === WebSocket.OPEN) {
      esp32Ws.send(data.toString());
    }
  });

  // ESP32 → 브라우저
  esp32Ws.on('message', (data) => {
    if (clientWs.readyState === WebSocket.OPEN) {
      clientWs.send(data.toString());
    }
  });

  clientWs.on('close', () => {
    console.log('[WS] Browser disconnected');
    esp32Ws.close();
  });

  esp32Ws.on('close', () => {
    console.log('[WS] ESP32 disconnected');
    clientWs.close();
  });

  esp32Ws.on('error', (err) => {
    console.error('[WS] ESP32 error:', err.message);
    clientWs.close();
  });
});

server.listen(PROXY_PORT, '0.0.0.0', () => {
  console.log(`Proxy server: http://0.0.0.0:${PROXY_PORT}`);
  console.log(`Proxying to ESP32 at ${ESP32_IP} (HTTP:${ESP32_HTTP_PORT}, WS:${ESP32_WS_PORT})`);
  console.log('Run: ngrok http 8080');
});
