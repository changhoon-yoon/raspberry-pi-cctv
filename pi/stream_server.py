import subprocess
import threading
import time
from http.server import HTTPServer, BaseHTTPRequestHandler

# 공유 프레임 저장소
latest_frame = None
frame_lock = threading.Lock()

def capture_loop():
    """단일 ffmpeg 프로세스로 프레임을 캡처하여 공유"""
    global latest_frame
    while True:
        proc = subprocess.Popen([
            'ffmpeg', '-f', 'v4l2', '-input_format', 'mjpeg',
            '-video_size', '1280x720', '-framerate', '15',
            '-i', '/dev/video0',
            '-c:v', 'copy',
            '-f', 'image2pipe', '-vcodec', 'mjpeg', 'pipe:1'
        ], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)

        buf = b''
        try:
            while True:
                chunk = proc.stdout.read(4096)
                if not chunk:
                    break
                buf += chunk
                while True:
                    start = buf.find(b'\xff\xd8')
                    end = buf.find(b'\xff\xd9', start)
                    if start == -1 or end == -1:
                        break
                    frame = buf[start:end+2]
                    buf = buf[end+2:]
                    with frame_lock:
                        latest_frame = frame
        except Exception:
            pass
        finally:
            proc.kill()
            proc.wait()
        time.sleep(1)

class StreamHandler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == '/':
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.end_headers()
            self.wfile.write(b'''<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Stream</title></head>
<body style="margin:0;background:#000;display:flex;justify-content:center;align-items:center;height:100vh">
<img id="cam" style="max-width:100%;max-height:100vh;object-fit:contain">
<script>
const img = document.getElementById('cam');
function load() {
    img.src = '/snapshot?t=' + Date.now();
}
img.onload = function() { setTimeout(load, 33); };
img.onerror = function() { setTimeout(load, 1000); };
load();
</script>
</body></html>''')

        elif self.path.startswith('/snapshot'):
            with frame_lock:
                frame = latest_frame
            if frame:
                self.send_response(200)
                self.send_header('Content-Type', 'image/jpeg')
                self.send_header('Content-Length', str(len(frame)))
                self.send_header('Cache-Control', 'no-store')
                self.end_headers()
                self.wfile.write(frame)
            else:
                self.send_response(503)
                self.end_headers()

        elif self.path == '/stream':
            self.send_response(200)
            self.send_header('Content-Type', 'multipart/x-mixed-replace; boundary=frame')
            self.send_header('Cache-Control', 'no-cache')
            self.end_headers()
            last_frame = None
            try:
                while True:
                    with frame_lock:
                        frame = latest_frame
                    if frame is not None and frame is not last_frame:
                        self.wfile.write(b'--frame\r\n')
                        self.wfile.write(b'Content-Type: image/jpeg\r\n')
                        self.wfile.write(f'Content-Length: {len(frame)}\r\n\r\n'.encode())
                        self.wfile.write(frame)
                        self.wfile.write(b'\r\n')
                        last_frame = frame
                    else:
                        time.sleep(0.03)
            except Exception:
                pass

# 캡처 스레드 시작
t = threading.Thread(target=capture_loop, daemon=True)
t.start()

print("Waiting for first frame...")
while latest_frame is None:
    time.sleep(0.1)
print("Camera ready!")

HTTPServer(('0.0.0.0', 8080), StreamHandler).serve_forever()
