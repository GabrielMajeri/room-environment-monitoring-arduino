#include "metrics_client.hpp"

#include <Arduino.h>
#include <ArduinoHttpClient.h>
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

static WiFiClient wifiClient;
static HttpClient httpClient(wifiClient, VICTORIAMETRICS_HOST, VICTORIAMETRICS_PORT);
static char escapedRoomName[ROOM_TAG_BUFFER_SIZE];
static char lineBuffer[LINE_BUFFER_SIZE];

bool initMetricsClient()
{
  httpClient.setHttpResponseTimeout(HTTP_RESPONSE_TIMEOUT_MS);

  const bool valid = escapeInfluxTagValue(ROOM_NAME, escapedRoomName, sizeof(escapedRoomName));
  if (!valid)
  {
    logLine("ROOM_NAME is invalid or too long for an InfluxDB tag; uploads are disabled.");
  }
  return valid;
}

void sendMeasurement(const SensorReading &reading)
{
  if (WiFi.status() != WL_CONNECTED)
  {
    return;
  }

  time_t timestamp;
  if (!getValidTimestamp(timestamp))
  {
    logLine("System time is not synchronized; skipping this upload.");
    return;
  }

  const int lineLength = snprintf(
      lineBuffer, sizeof(lineBuffer),
      "environment,room=%s temperature=%f,pressure=%f,humidity=%f %lld",
      escapedRoomName,
      reading.temperature,
      reading.pressure,
      reading.humidity,
      static_cast<long long>(timestamp));
  if (lineLength < 0 || static_cast<size_t>(lineLength) >= sizeof(lineBuffer))
  {
    logLine("Measurement line is too long; skipping this upload.");
    return;
  }

  logLine("Making POST request to VictoriaMetrics server...");
  httpClient.beginRequest();
  httpClient.post("/api/v2/write");
  httpClient.sendHeader("Content-Type", "text/plain");
  httpClient.sendHeader("Content-Length", lineLength);
  httpClient.beginBody();
  httpClient.print(lineBuffer);
  httpClient.endRequest();

  const int statusCode = httpClient.responseStatusCode();
  const String response = httpClient.responseBody();
  recordTelemetryUpload(statusCode, millis());
  if (statusCode >= 200 && statusCode < 300)
  {
    logPrintf("VictoriaMetrics accepted the measurement (HTTP %d).", statusCode);
  }
  else
  {
    logPrintf("VictoriaMetrics upload failed (HTTP %d): %s", statusCode, response.c_str());
  }
}
