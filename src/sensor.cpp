#include "sensor.hpp"

#include <Adafruit_BME280.h>
#include <Arduino.h>
#include <cmath>

#include "config.hpp"
#include "logging.hpp"

static Adafruit_BME280 bme280;
static bool i2cStarted = false;

static bool isValidReading(const SensorReading &reading)
{
  return std::isfinite(reading.temperature) &&
         std::isfinite(reading.pressure) &&
         std::isfinite(reading.humidity) &&
         reading.temperature >= -40.0F && reading.temperature <= 85.0F &&
         reading.pressure >= 30000.0F && reading.pressure <= 110000.0F &&
         reading.humidity >= 0.0F && reading.humidity <= 100.0F;
}

bool initSensor()
{
  if (i2cStarted)
  {
    logLine("Resetting I2C bus...");
    Wire.end();
    i2cStarted = false;
    delay(10);
  }

  logLine("Initializing I2C bus...");
  i2cStarted = Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_CLOCK_HZ);
  if (!i2cStarted)
  {
    logLine("Failed to initialize I2C bus.");
    return false;
  }
  logLine("I2C bus initialized.");

  if (!bme280.begin(SENSOR_I2C_ADDRESS, &Wire))
  {
    logLine("Failed to initialize BME280 sensor!");
    return false;
  }

  logLine("BME280 sensor initialized.");
  return true;
}

bool readSensor(SensorReading &reading)
{
  reading.temperature = bme280.readTemperature();
  reading.pressure = bme280.readPressure();
  reading.humidity = bme280.readHumidity();
  return isValidReading(reading);
}
