#pragma once

#include <cstdint>
#include <ctime>

/// @brief Configures WiFi station mode, hostname, and NTP time synchronization.
void initNetwork();

/// @brief Maintains the WiFi connection and triggers retries when disconnected.
/// @param now Current `millis()` value.
/// @return `true` on the transition from disconnected to connected.
bool maintainNetwork(uint32_t now);

/// @brief Returns the sanitized device hostname used for DHCP, mDNS, and OTA.
const char *getDeviceHostname();

/// @brief Checks whether the system clock is synchronized with NTP.
/// @param timestamp Receives the current epoch timestamp.
/// @return `true` if `timestamp >= EARLIEST_VALID_EPOCH`.
bool getValidTimestamp(time_t &timestamp);
