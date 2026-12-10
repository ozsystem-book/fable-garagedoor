# FABLE GarageDoor

한국어 · [English](README.en.md)

**오즈시스템 IoT 시리즈 3 · 차고 문을 Apple 홈으로**

기존 차고 문 오프너를 ESP32-S3와 HomeSpan으로 제어합니다. 릴레이로 오프너에 명령을 보내고 위치와 모터 방향 센서를 읽어 열림·닫힘·이동 상태를 Apple 홈에 표시합니다.

**In English:** ESP32-S3 firmware that brings an existing garage door opener into Apple Home using relay outputs, position sensors and motor-direction inputs.

## 해설서와 소스

[공식 해설서 PDF](https://oz-sys.co.kr/books/FABLE_GarageDoor_%ED%95%B4%EC%84%A4%EC%84%9C.pdf)는 릴레이, 상태 머신, HomeKit 서비스와 설치 방법을 설명합니다. 이 저장소는 **HomeSpan 이관 작업본**입니다. 실제 보드의 핀 배치는 해설서의 예제와 다를 수 있으므로 설정 파일과 이관 기록을 대조하세요.

| 해설서의 주제 | 관련 소스 |
| --- | --- |
| 릴레이 제어와 차고 문 상태 | [door_control.cpp](FABLE_GarageDoor/door_control.cpp), [door_sense.cpp](FABLE_GarageDoor/door_sense.cpp) |
| Apple 홈의 차고 문 서비스 | [hap_garagedoor.h](FABLE_GarageDoor/hap_garagedoor.h), [메인 스케치](FABLE_GarageDoor/FABLE_GarageDoor.ino) |
| 보드 설정과 HomeSpan 이관 | [app_config.h](FABLE_GarageDoor/app_config.h), [이관 기록](FABLE_GarageDoor/CHANGELOG_HomeSpan_migration.txt) |
| Wi-Fi 설정과 웹 콘솔 | [wifi_portal.cpp](FABLE_GarageDoor/wifi_portal.cpp), [web_console.cpp](FABLE_GarageDoor/web_console.cpp) |

Arduino IDE에서 [FABLE_GarageDoor.ino](FABLE_GarageDoor/FABLE_GarageDoor.ino)를 엽니다. ESP32-S3 및 Arduino ESP32 Core 3.x 환경에 HomeSpan과 Adafruit NeoPixel을 준비하세요. 메일 모듈은 ESP Mail Client를 사용합니다.

이 작업본의 HomeKit 장애물 센서 값은 감지 안 함으로 고정되어 있습니다. 실제 장애물 감지와 안전 정지는 기존 오프너의 장치가 담당합니다.

펌웨어 라이선스는 [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/)입니다.
