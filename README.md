# Room environment monitoring system

## Summary

This repository contains the C++ source code for an IoT room environment monitoring system. I use it to continuously monitor the air **temperature**, **pressure** and **humidity** in my room.

## Components

- Espressif's [ESP32-S3](https://www.espressif.com/en/products/socs/esp32-s3/) development board, with WiFI support

- [PlatformIO](https://platformio.org/) for the build / configuration system

- [Arduino](https://www.arduino.cc/) for the core libraries
  - [Arduino WiFi library](https://docs.arduino.cc/libraries/wifi/)
  - [Arduino HTTP Client library](https://github.com/arduino-libraries/ArduinoHttpClient)
  - [Arduino Over-the-Air library](https://docs.arduino.cc/arduino-cloud/sketches-editor/upload-over-the-air/) for OTA code updates
  - [Arduino WebServer](https://github.com/espressif/arduino-esp32/blob/master/libraries/WebServer/src/WebServer.h)

- [Bosch BME280 humidity sensor](https://www.bosch-sensortec.com/en/products/environmental-sensors/humidity-sensors-bme280), which can also provide pressure and temperature readings
  (I've got the version from [itbrainpower.net](https://itbrainpower.net/sensors/BME280)), connected over [I2C](https://en.wikipedia.org/wiki/I2C)

- [Adafruit BME280 library](https://github.com/adafruit/Adafruit_BME280_Library)

- Collected measurements are stored in a [VictoriaMetrics](https://victoriametrics.com/) instance on my [Raspberry Pi 5](https://www.raspberrypi.com/products/raspberry-pi-5/)
