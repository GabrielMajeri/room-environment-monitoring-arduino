#pragma once

#include "sensor.hpp"

/// @brief Initializes the VictoriaMetrics HTTP client and escapes the configured room tag.
/// @return `true` if the room name is valid for InfluxDB line protocol; `false` otherwise (uploads disabled).
bool initMetricsClient();

/// @brief Sends a measurement to VictoriaMetrics using the InfluxDB line protocol.
void sendMeasurement(const SensorReading &reading);
