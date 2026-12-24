#include "telemetry.hpp"

#include <Arduino.h>

static SemaphoreHandle_t telemetryMutex = nullptr;
static TelemetrySnapshot telemetry;

void initTelemetry()
{
  telemetryMutex = xSemaphoreCreateMutex();
  if (telemetryMutex == nullptr)
  {
    puts("Warning: failed to create telemetry mutex; web status locking disabled.");
  }
}

void setTelemetrySensorReady(bool ready)
{
  if (telemetryMutex != nullptr && xSemaphoreTake(telemetryMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    telemetry.sensorReady = ready;
    xSemaphoreGive(telemetryMutex);
  }
}

void recordTelemetrySample(float temperature, float pressure, float humidity, uint32_t sampleMillis)
{
  if (telemetryMutex != nullptr && xSemaphoreTake(telemetryMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    telemetry.hasSample = true;
    telemetry.temperature = temperature;
    telemetry.pressure = pressure;
    telemetry.humidity = humidity;
    telemetry.lastSampleMillis = sampleMillis;
    telemetry.sensorReady = true;
    xSemaphoreGive(telemetryMutex);
  }
}

void recordTelemetryUpload(int statusCode, uint32_t attemptMillis)
{
  if (telemetryMutex != nullptr && xSemaphoreTake(telemetryMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    telemetry.hasUploadAttempt = true;
    telemetry.lastHttpStatus = statusCode;
    telemetry.lastUploadAttemptMillis = attemptMillis;
    xSemaphoreGive(telemetryMutex);
  }
}

TelemetrySnapshot getTelemetrySnapshot()
{
  TelemetrySnapshot snapshot;
  if (telemetryMutex != nullptr && xSemaphoreTake(telemetryMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    snapshot = telemetry;
    xSemaphoreGive(telemetryMutex);
  }
  return snapshot;
}
