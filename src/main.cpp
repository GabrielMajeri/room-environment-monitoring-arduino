#include <Arduino.h>

#include "config.hpp"
#include "logging.hpp"
#include "metrics_client.hpp"
#include "network.hpp"
#include "ota.hpp"
#include "sensor.hpp"
#include "telemetry.hpp"
#include "web_server.hpp"

static bool sensorReady = false;
static bool uploadsEnabled = false;
static uint32_t lastSensorAttemptMillis = 0;
static uint32_t lastSampleMillis = 0;
static uint32_t lastUploadMillis = 0;

static void updateSensorReady(bool ready)
{
  sensorReady = ready;
  setTelemetrySensorReady(ready);
}

void setup()
{
  Serial.begin(115200);
  initLogging();
  initTelemetry();

  uploadsEnabled = initMetricsClient();

  updateSensorReady(initSensor());
  lastSensorAttemptMillis = millis();

  initNetwork();
  lastSampleMillis = millis();
  lastUploadMillis = lastSampleMillis - UPLOAD_INTERVAL_MS;
}

void loop()
{
  const uint32_t now = millis();

  // Maintain WiFi and start OTA / web server once connected (both are idempotent).
  if (maintainNetwork(now))
  {
    initOTA(getDeviceHostname());
    initWebServer();
  }

  // Handle OTA requests before any early returns so sensor faults can't block updates.
  handleOTA();

  if (!sensorReady)
  {
    if (now - lastSensorAttemptMillis >= SENSOR_RETRY_INTERVAL_MS)
    {
      lastSensorAttemptMillis = now;
      updateSensorReady(initSensor());
    }
    delay(10);
    return;
  }

  if (now - lastSampleMillis < SAMPLE_INTERVAL_MS)
  {
    delay(10);
    return;
  }
  lastSampleMillis = now;

  SensorReading reading;
  if (!readSensor(reading))
  {
    logPrintf("Invalid BME280 reading (T=%f C, P=%f hPa, H=%f %%). Will retry initialization.",
              reading.temperature, reading.pressure / 100.0F, reading.humidity);
    updateSensorReady(false);
    lastSensorAttemptMillis = now;
    delay(10);
    return;
  }

  recordTelemetrySample(reading.temperature, reading.pressure, reading.humidity, now);
  logPrintf("Temperature: %.2f C, Pressure: %.2f hPa, Humidity: %.2f %%",
            reading.temperature, reading.pressure / 100.0F, reading.humidity);

  if (uploadsEnabled && now - lastUploadMillis >= UPLOAD_INTERVAL_MS)
  {
    lastUploadMillis = now;
    sendMeasurement(reading);
  }

  delay(10);
}
