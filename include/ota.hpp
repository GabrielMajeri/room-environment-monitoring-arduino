#pragma once

/// @brief Configures and starts ArduinoOTA using the given hostname (safe to call repeatedly).
void initOTA(const char *hostname);

/// @brief Processes pending OTA requests if OTA has been started.
void handleOTA();
