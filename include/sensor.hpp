#pragma once

struct SensorReading
{
  float temperature = 0.0F;
  float pressure = 0.0F;
  float humidity = 0.0F;
};

/// @brief Initializes (or resets) the I2C bus and the BME280 sensor.
/// @return `true` if both the I2C bus and the BME280 sensor were initialized; `false` otherwise.
bool initSensor();

/// @brief Reads temperature, pressure, and humidity from the BME280 sensor and validates their range.
/// @return `true` if all values are finite and within the BME280's rated operating range.
bool readSensor(SensorReading &reading);
