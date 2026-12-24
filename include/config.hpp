#pragma once

#include <cstdint>
#include <ctime>

constexpr std::uint8_t I2C_SDA_PIN = 21;
constexpr std::uint8_t I2C_SCL_PIN = 22;
constexpr std::uint32_t I2C_CLOCK_HZ = 50'000;
constexpr std::uint8_t SENSOR_I2C_ADDRESS = 0x76;
constexpr std::uint32_t SAMPLE_INTERVAL_MS = 1'000;
constexpr std::uint32_t UPLOAD_INTERVAL_MS = 1'000;
constexpr std::uint32_t WIFI_RETRY_INTERVAL_MS = 10'000;
constexpr std::uint32_t SENSOR_RETRY_INTERVAL_MS = 5'000;
constexpr std::uint32_t HTTP_RESPONSE_TIMEOUT_MS = 5'000;
constexpr std::time_t EARLIEST_VALID_EPOCH = 1767225600; // 2026-01-01

constexpr size_t ROOM_TAG_BUFFER_SIZE = 64;
constexpr size_t LINE_BUFFER_SIZE = 256;

constexpr std::uint16_t WEB_SERVER_PORT = 80;
constexpr size_t LOG_RING_CAPACITY = 40;
constexpr size_t LOG_LINE_MAX_LENGTH = 128;
constexpr std::uint32_t WEB_TASK_STACK_BYTES = 8192;
constexpr std::uint32_t WEB_TASK_POLL_DELAY_MS = 10;
