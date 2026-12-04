/**
 * MJPEG 스트리밍 테스트 서버 (포트 8091)
 *
 * USB 캡처보드(/dev/video0)에서 MJPEG 프레임을 읽어
 * 브라우저에 실시간 스트리밍한다.
 *
 * 사용법:
 *   node stream-test.js
 *   브라우저에서 http://RPi의IP:8091 접속
 */

const http = require('http');
const { spawn } = require('child_process');

const PORT = 8091;
const BOUNDARY = 'frame';

// ffmpeg로 캡처보드에서 MJPEG 프레임 추출
function startCapture() {
  return spawn('ffmpeg', [
    '-f', 'v4l2',
    '-input_format', 'mjpeg',
    '-video_size', '1280x720',
    '-framerate', '30',
    '-i', '/dev/video0',
    '-c:v', 'copy',       // 재인코딩 없이 JPEG 그대로 출력
    '-f', 'image2pipe',   // JPEG 프레임을 파이프로 출력
    '-vcodec', 'mjpeg',
    'pipe:1'
  ], { stdio: ['ignore', 'pipe', 'ignore'] });
}

const server = http.createServer((req, res) => {
  if (req.url === '/stream') {
    // MJPEG 스트림 응답
    res.writeHead(200, {
      'Content-Type': `multipart/x-mixed-replace; boundary=${BOUNDARY}`,
      'Cache-Control': 'no-cache',
      'Connection': 'keep-alive',
    });

    const ffmpeg = startCapture();
    let buffer = Buffer.alloc(0);

    // JPEG 마커: FFD8(시작), FFD9(끝)
    ffmpeg.stdout.on('data', (chunk) => {
      buffer = Buffer.concat([buffer, chunk]);

      let start, end;
      while (true) {
        start = findMarker(buffer, 0xFF, 0xD8);
        end = findMarker(buffer, 0xFF, 0xD9, start);
        if (start === -1 || end === -1) break;

        const jpeg = buffer.slice(start, end + 2);
        buffer = buffer.slice(end + 2);

        res.write(`--${BOUNDARY}\r\n`);
        res.write('Content-Type: image/jpeg\r\n');
        res.write(`Content-Length: ${jpeg.length}\r\n\r\n`);
        res.write(jpeg);
        res.write('\r\n');
      }
    });

    req.on('close', () => {
      ffmpeg.kill('SIGTERM');
    });

  } else {
    // 기본 페이지 — img 태그로 스트림 표시
    res.writeHead(200, { 'Content-Type': 'text/html' });
    res.end(`
<!DOCTYPE html>
<html>
<head>
  <title>Capture Test</title>
  <style>
    body { margin: 0; background: #000; display: flex; align-items: center; justify-content: center; height: 100vh; }
    img { max-width: 100%; max-height: 100vh; }
  </style>
</head>
<body>
  <img src="/stream" alt="Capture Stream">
</body>
</html>
    `);
  }
});

function findMarker(buf, b1, b2, from = 0) {
  for (let i = from; i < buf.length - 1; i++) {
    if (buf[i] === b1 && buf[i + 1] === b2) return i;
  }
  return -1;
}

server.listen(PORT, '0.0.0.0', () => {
  console.log(`Stream test server: http://0.0.0.0:${PORT}`);
  console.log('Open in browser to view capture');
});
