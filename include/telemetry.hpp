#pragma once

#include <cstdint>

struct TelemetrySnapshot
{
  bool hasSample = false;
  float temperature = 0.0F;
  float pressure = 0.0F;
  float humidity = 0.0F;
  uint32_t lastSampleMillis = 0;
  bool sensorReady = false;
  bool hasUploadAttempt = false;
  int lastHttpStatus = 0;
  uint32_t lastUploadAttemptMillis = 0;
};

/// @brief Initializes the mutex protecting the shared telemetry snapshot.
void initTelemetry();

/// @brief Updates the sensor-ready flag in the shared telemetry snapshot.
void setTelemetrySensorReady(bool ready);

/// @brief Records the latest valid BME280 reading.
void recordTelemetrySample(float temperature, float pressure, float humidity, uint32_t sampleMillis);

/// @brief Records the HTTP status code of the latest VictoriaMetrics upload attempt.
void recordTelemetryUpload(int statusCode, uint32_t attemptMillis);

/// @brief Returns a thread-safe copy of the latest telemetry snapshot.
TelemetrySnapshot getTelemetrySnapshot();
