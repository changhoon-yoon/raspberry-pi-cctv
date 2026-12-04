# Raspberry Pi CCTV & Remote Control

Raspberry Pi의 USB HDMI 캡처보드로 CCTV PC 화면을 웹에서 확인하고, ESP32-S3의 USB HID로 마우스와 키보드를 제어하는 프로젝트입니다.

## 설계 개요

![직접 작성한 CCTV 원격 확인 및 제어 아키텍처](docs/architecture.png)

위 그림은 작성자가 그린 전체 시스템 아키텍처입니다. Raspberry Pi 5 4GB, HDMI 분배 및 캡처, FFmpeg 영상 전달, Python 웹서버, ESP32-S3 BLE HID, ngrok 역방향 터널과 systemd 자동 실행을 나타냅니다.

**그림과 공개 코드의 차이:** 현재 확보한 소스는 Node.js 웹서버와 ESP32-S3 USB HID 버전입니다. Python 서버, BLE HID 펌웨어, systemd 서비스 및 ngrok 배포 설정은 이 저장소에 포함되어 있지 않습니다. 아래 설명과 실행 방법은 저장소에 포함된 소스 기준입니다.

CCTV PC의 HDMI 출력을 외부에서 캡처하고, 제어 입력은 USB HID로 전달합니다. 대상 PC에 별도 화면 공유 프로그램을 설치하지 않고 영상 확인과 입력 제어를 분리하는 구조입니다.

```mermaid
flowchart LR
    PC[CCTV PC HDMI 출력] --> Capture[USB HDMI 캡처보드]
    Capture --> Pi[Raspberry Pi · FFmpeg]
    Pi --> Browser[웹 브라우저]
    Browser --> ESP[ESP32-S3 · Wi-Fi 서버]
    ESP -->|USB HID 마우스·키보드| PC
```

- **영상 경로:** FFmpeg의 `-c:v copy`로 캡처보드의 MJPEG를 재인코딩하지 않고 전달합니다.
- **최신 프레임 제공:** 통합 서버는 최신 JPEG 한 장을 보관하고 브라우저 요청에 응답합니다. 영상 녹화 기능은 포함하지 않습니다.
- **입력 경로:** ESP32-S3가 HTTP/WebSocket 요청을 USB HID 입력으로 변환합니다.
- **실험 구성:** 통합 중계 서버, 스트리밍 테스트, ESP32 프록시를 각각 실행할 수 있습니다. 각 구성의 연결 방식과 포트는 아래에 설명합니다.

## 구성

- `rpi-server/server.js`: FFmpeg로 MJPEG 프레임을 받아 최신 JPEG와 웹 UI 제공 (8080 포트).
- `rpi-server/stream-test.js`: 캡처보드 MJPEG 스트리밍 테스트 (8091 포트).
- `rpi-server/proxy.js`: ESP32 HTTP/WebSocket 서버를 하나의 포트로 연결하는 프록시 (8080 포트).
- `src/main.cpp`: ESP32-S3의 직접 Wi-Fi 서버 및 USB HID 마우스·키보드 펌웨어.

통합 서버의 WebSocket 중계는 ESP32가 접속하여 등록하는 방식입니다. 현재 포함된 펌웨어는 ESP32가 직접 서버로 동작하는 버전이므로, 제어에는 ESP32 웹 UI 또는 `proxy.js`를 사용합니다.

## Raspberry Pi 실행

Node.js와 npm, FFmpeg를 설치하고 USB 캡처보드를 연결합니다. 기본 영상 장치는 `/dev/video0`, 입력 형식은 MJPEG 1280×720입니다.

```sh
cd rpi-server
npm install
npm start
```

브라우저에서 `http://<라즈베리파이 IP>:8080/stream`으로 영상을 확인합니다. `/snapshot`은 최신 JPEG, `/all`은 영상과 제어 UI입니다.

스트리밍만 테스트하려면 `node stream-test.js`를 실행하고 8091 포트에 접속합니다.

## ESP32-S3 실행

PlatformIO를 사용합니다. `src/main.cpp`의 `YOUR_WIFI_SSID`, `YOUR_WIFI_PASSWORD`를 로컬 환경에 맞게 설정하고 업로드합니다. 실제 접속 정보는 Git에 커밋하지 마세요.

```sh
pio run -t upload
pio device monitor
```

시리얼 모니터에 표시되는 ESP32 주소로 접속합니다. USB HID 연결은 보드의 USB OTG 포트를 사용합니다.

프록시를 사용하려면 Raspberry Pi에서 아래처럼 실행합니다. `server.js`와 동일한 8080 포트를 사용하므로 두 서버를 동시에 실행하지 않습니다.

```sh
cd rpi-server
ESP32_IP=<ESP32 주소> node proxy.js
```

## 접근 및 검증 범위

현재 서버에는 로그인 기능이 없습니다. Tailscale 등 접근이 제한된 네트워크에서 사용하세요.

공개 소스에서는 Wi-Fi 접속 정보 및 개인 개발 환경 파일을 제외했습니다. JavaScript 구문 검사를 통과했으며, 이번 공개본에 대한 실제 Raspberry Pi 캡처보드 및 ESP32 하드웨어 동작 검증은 수행하지 않았습니다. 지연 시간과 처리량의 측정 결과는 포함하지 않습니다.
