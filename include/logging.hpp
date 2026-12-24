#pragma once

#include <cstddef>

/// @brief Initializes the mutex backing the in-memory log ring buffer.
void initLogging();

/// @brief Appends a timestamped line to the ring buffer and writes it to Serial.
void logLine(const char *message);

/// @brief Formats a message and logs it to both Serial and the ring buffer.
void logPrintf(const char *format, ...);

/// @brief Copies all buffered log lines (oldest to newest) into `output`, separated by newlines.
/// @return Number of bytes written, excluding the trailing null terminator.
size_t copyLogs(char *output, size_t outputSize);
