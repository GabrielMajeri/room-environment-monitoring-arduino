#include "web_server.hpp"

#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <cstdio>

#include "config.hpp"
#include "formatting.hpp"
#include "logging.hpp"
#include "network.hpp"
#include "telemetry.hpp"

#if __has_include("secrets.hpp")
#include "secrets.hpp"
#else
#error "secrets.hpp file not found. Please create a `secrets.hpp` file with the necessary credentials."
#endif

// Embedded null-terminated HTML from src/index.html via board_build.embed_txtfiles.
extern const char indexHtmlStart[] asm("_binary_src_index_html_start");

static WebServer webServer(WEB_SERVER_PORT);
static TaskHandle_t webServerTaskHandle = nullptr;
static bool webServerStarted = false;

// Dedicated buffers for the single Core-0 HTTP task to avoid inflating its stack.
static char httpLogBuffer[LOG_RING_CAPACITY * LOG_LINE_MAX_LENGTH + 1];
static char httpJsonBuffer[640];

static void handleRoot()
{
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send_P(200, "text/html; charset=utf-8", indexHtmlStart);
}

static void handleStatus()
{
  const TelemetrySnapshot snapshot = getTelemetrySnapshot();
  const uint32_t now = millis();
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  const int32_t rssi = wifiConnected ? WiFi.RSSI() : 0;
  const String ipAddress = wifiConnected ? WiFi.localIP().toString() : String("0.0.0.0");
  time_t currentEpoch = 0;
  const bool ntpSynced = getValidTimestamp(currentEpoch);
  const uint32_t sampleAgeMs = snapshot.hasSample ? (now - snapshot.lastSampleMillis) : 0;
  const uint32_t uploadAgeMs = snapshot.hasUploadAttempt ? (now - snapshot.lastUploadAttemptMillis) : 0;

  char escapedRoomJson[ROOM_TAG_BUFFER_SIZE * 2];
  escapeJsonString(ROOM_NAME, escapedRoomJson, sizeof(escapedRoomJson));

  const int length = snprintf(
      httpJsonBuffer, sizeof(httpJsonBuffer),
      "{\"room\":\"%s\",\"hostname\":\"%s\",\"ip\":\"%s\",\"wifiConnected\":%s,"
      "\"rssi\":%ld,\"ntpSynced\":%s,\"sensorReady\":%s,\"uptimeMs\":%lu,\"freeHeap\":%lu,"
      "\"hasSample\":%s,\"temperature\":%.2f,\"pressureHpa\":%.2f,\"humidity\":%.2f,\"sampleAgeMs\":%lu,"
      "\"hasUploadAttempt\":%s,\"lastHttpStatus\":%d,\"uploadAgeMs\":%lu}",
      escapedRoomJson,
      getDeviceHostname(),
      ipAddress.c_str(),
      wifiConnected ? "true" : "false",
      static_cast<long>(rssi),
      ntpSynced ? "true" : "false",
      snapshot.sensorReady ? "true" : "false",
      static_cast<unsigned long>(now),
      static_cast<unsigned long>(ESP.getFreeHeap()),
      snapshot.hasSample ? "true" : "false",
      snapshot.temperature,
      snapshot.pressure / 100.0F,
      snapshot.humidity,
      static_cast<unsigned long>(sampleAgeMs),
      snapshot.hasUploadAttempt ? "true" : "false",
      snapshot.lastHttpStatus,
      static_cast<unsigned long>(uploadAgeMs));

  webServer.sendHeader("Cache-Control", "no-store");
  if (length < 0 || static_cast<size_t>(length) >= sizeof(httpJsonBuffer))
  {
    webServer.send(500, "application/json", "{\"error\":\"status buffer overflow\"}");
    return;
  }
  webServer.send(200, "application/json", httpJsonBuffer);
}

static void handleLogs()
{
  copyLogs(httpLogBuffer, sizeof(httpLogBuffer));
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send(200, "text/plain; charset=utf-8", httpLogBuffer);
}

static void webServerTask(void * /*parameter*/)
{
  for (;;)
  {
    webServer.handleClient();
    vTaskDelay(pdMS_TO_TICKS(WEB_TASK_POLL_DELAY_MS));
  }
}

void initWebServer()
{
  if (webServerStarted)
  {
    return;
  }

  webServer.on("/", HTTP_GET, handleRoot);
  webServer.on("/status", HTTP_GET, handleStatus);
  webServer.on("/logs", HTTP_GET, handleLogs);
  webServer.begin();

  const BaseType_t created = xTaskCreatePinnedToCore(
      webServerTask,
      "web_server",
      WEB_TASK_STACK_BYTES,
      nullptr,
      1,
      &webServerTaskHandle,
      0);
  if (created != pdPASS)
  {
    webServer.stop();
    logLine("Failed to create HTTP server task.");
    return;
  }

  webServerStarted = true;
  logPrintf("HTTP server ready at http://%s.local/", getDeviceHostname());
}
