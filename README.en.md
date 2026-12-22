# FABLE GarageDoor

[한국어](README.md) · English

**OZSYSTEM IoT Guide Series, Book 3 — Bring Your Garage Door into Apple Home**

FABLE GarageDoor uses an ESP32-S3 and HomeSpan to control an existing garage door opener. It sends relay commands and reads door-position and motor-direction inputs so Apple Home can report whether the door is open, closed or moving.

## Companion guide and source code

The companion guide, *Build a Garage Door Controller with ESP32* (DIY Smart Home with ESP32, Book 3), is available now as an e-book. Buy it on [Apple Books](https://books.apple.com/us/book/id6848898513) or [Amazon Kindle](https://www.amazon.com/dp/B0HX7JY7MB); a Google Play Books edition is coming soon. The guide covers relay control, the door state machine, HomeKit and installation. This repository contains the HomeSpan migration build. Check the configuration and migration notes for the pin assignments used by this build.

| Guide topic | Where to look in the firmware |
| --- | --- |
| Relay outputs and door state | [door_control.cpp](FABLE_GarageDoor/door_control.cpp), [door_sense.cpp](FABLE_GarageDoor/door_sense.cpp) |
| Garage door service in Apple Home | [hap_garagedoor.h](FABLE_GarageDoor/hap_garagedoor.h), [main sketch](FABLE_GarageDoor/FABLE_GarageDoor.ino) |
| Board configuration and HomeSpan migration | [app_config.h](FABLE_GarageDoor/app_config.h), [migration notes (Korean)](FABLE_GarageDoor/CHANGELOG_HomeSpan_migration.txt) |
| Wi-Fi setup and web console | [wifi_portal.cpp](FABLE_GarageDoor/wifi_portal.cpp), [web_console.cpp](FABLE_GarageDoor/web_console.cpp) |

## Getting started

1. Open [FABLE_GarageDoor.ino](FABLE_GarageDoor/FABLE_GarageDoor.ino) in Arduino IDE.
2. Use an ESP32-S3 with Arduino ESP32 Core 3.x, HomeSpan and Adafruit NeoPixel. The mail module uses ESP Mail Client.
3. Match the board and sensor wiring to the pin configuration and migration notes before testing the inputs and relay outputs.

In this build, HomeKit’s obstruction status is fixed at **not detected**. Obstruction detection and safe stopping depend on the existing opener’s hardware.

## License

The firmware is licensed under [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/).
