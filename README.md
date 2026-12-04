# CCTV 원격 모니터링 및 제어

CCTV PC의 HDMI 화면을 라즈베리파이로 받아 브라우저에서 확인하고, ESP32-S3로 마우스와 키보드 입력을 보내는 프로젝트다. PC에 원격 제어 프로그램을 설치하지 않고 외부 장치로 화면과 입력을 연결한다.

## 시스템 구성

![CCTV 원격 모니터링 및 제어 구성도](docs/architecture.png)

HDMI 출력을 분배해 기존 모니터는 그대로 사용하고, 다른 출력은 USB 캡처보드를 거쳐 라즈베리파이로 전달한다. 현장 공유기는 포트포워딩을 사용할 수 없는 조건이라 구성도에서는 ngrok의 아웃바운드 터널로 외부 접속을 연결했다.

영상은 캡처보드의 MJPEG를 FFmpeg에서 재인코딩 없이 가져온다. 화면 서버(`pi/stream_server.py`, `rpi-server/server.js`)는 최신 JPEG 한 장을 메모리에 보관하고 브라우저 요청에 응답한다. 녹화보다는 현재 화면 확인을 위한 구조다.

구성도는 현장 설치본(Raspberry Pi 4, Python 서버, BLE HID) 기준이다. 라즈베리파이의 Python 화면 서버와 systemd·ngrok 설정은 현장 SD 카드에서 꺼내 `pi/`에 넣었다. ESP32는 **USB HID 방식의 소스**만 들어 있고, 현장에서 쓴 BLE 버전 소스는 포함되어 있지 않다.

## 소스 구성

| 파일 | 내용 |
| --- | --- |
| `pi/stream_server.py` | 현장 설치본 화면 서버. FFmpeg 출력에서 JPEG 프레임 분리, `/`·`/snapshot`·`/stream` 제공 · 8080 포트 |
| `pi/systemd/stream.service` | 부팅 시 `stream_server.py` 자동 실행, 종료되면 5초 뒤 재시작 |
| `pi/systemd/ngrok.service` | 부팅 시 ngrok 터널 자동 실행 (고정 도메인은 `YOUR_NGROK_DOMAIN`으로 비움) |
| `rpi-server/server.js` | 화면 캡처, JPEG 제공, WebSocket 중계 · 8080 포트 |
| `rpi-server/stream-test.js` | MJPEG 스트리밍 테스트 · 8091 포트 |
| `rpi-server/proxy.js` | ESP32의 HTTP와 WebSocket을 8080 포트로 연결 |
| `src/main.cpp` | ESP32-S3 Wi-Fi 서버 및 USB HID 마우스·키보드 |
| `platformio.ini` | ESP32-S3 빌드 설정 |

`server.js`의 제어 중계는 ESP32가 서버에 접속하는 방식이다. 현재 `main.cpp`는 ESP32 자체가 서버로 동작하므로, 입력 제어는 ESP32 웹 페이지에 직접 접속하거나 `proxy.js`를 통해 사용한다.

## 실행

### 라즈베리파이 (현장 설치본, Python)

Python 3와 FFmpeg만 필요하다(외부 패키지 없음). 서비스 파일은 사용자 `rpi4`, 경로 `/home/rpi4` 기준이므로 환경에 맞게 바꾼다.

```sh
cp pi/stream_server.py /home/rpi4/
sudo cp pi/systemd/stream.service /etc/systemd/system/
sudo systemctl enable --now stream.service
```

`ngrok.service`는 ngrok authtoken을 등록하고 `YOUR_NGROK_DOMAIN`을 본인 고정 도메인으로 바꾼 뒤 같은 방법으로 등록한다. 이 서버에는 인증이 없으므로 아래 참고 사항을 먼저 확인한다.

### 라즈베리파이 (Node.js 버전)

Node.js, npm, FFmpeg가 필요하다. USB 캡처보드는 `/dev/video0`, 입력은 MJPEG 1280×720으로 설정되어 있다.

```sh
cd rpi-server
npm install
npm start
```

`http://<라즈베리파이 IP>:8080/stream`에서 화면을 볼 수 있다. `/snapshot`은 최신 JPEG를 반환하고, `/all`은 영상과 제어 UI를 함께 표시한다.

영상만 테스트할 때는 `node stream-test.js`를 실행하고 8091 포트로 접속한다.

### ESP32-S3

`src/main.cpp`의 `YOUR_WIFI_SSID`, `YOUR_WIFI_PASSWORD`를 변경한 뒤 PlatformIO로 빌드한다. 실제 Wi-Fi 정보가 들어간 파일은 커밋하지 않는다.

```sh
pio run -t upload
pio device monitor
```

USB HID는 보드의 USB OTG 포트를 PC에 연결한다. 웹 페이지 주소는 시리얼 모니터에서 확인할 수 있다.

라즈베리파이를 통해 ESP32에 접속하려면 다음과 같이 프록시를 실행한다.

```sh
cd rpi-server
ESP32_IP=192.168.0.100 node proxy.js
```

IP는 실제 ESP32 주소로 바꾼다. `proxy.js`, `server.js`, `stream_server.py`는 모두 8080 포트를 사용하므로 동시에 실행할 수 없다.

## 참고

서버에 로그인 기능은 구현되어 있지 않다. 외부 접속에는 Tailscale이나 별도 인증을 적용한 터널이 필요하다. 이 저장소의 실행 확인 범위는 JavaScript·Python 구문 검사까지이며, 하드웨어 재검증과 지연 시간 측정은 남아 있다.
