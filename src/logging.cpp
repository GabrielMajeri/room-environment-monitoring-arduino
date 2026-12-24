#include "logging.hpp"

#include <Arduino.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "config.hpp"

static SemaphoreHandle_t logMutex = nullptr;
static char logRing[LOG_RING_CAPACITY][LOG_LINE_MAX_LENGTH];
static size_t logHead = 0;
static size_t logCount = 0;

void initLogging()
{
  logMutex = xSemaphoreCreateMutex();
  if (logMutex == nullptr)
  {
    puts("Warning: failed to create log mutex; web log locking disabled.");
  }
}

void logLine(const char *message)
{
  if (message == nullptr)
  {
    return;
  }

  char entry[LOG_LINE_MAX_LENGTH];
  const time_t nowEpoch = time(nullptr);
  int prefixLength = 0;
  if (nowEpoch >= EARLIEST_VALID_EPOCH)
  {
    struct tm localTm;
    localtime_r(&nowEpoch, &localTm);
    prefixLength = static_cast<int>(strftime(entry, sizeof(entry), "[%Y-%m-%d %H:%M:%S] ", &localTm));
  }
  else
  {
    const uint32_t nowMs = millis();
    prefixLength = snprintf(entry, sizeof(entry), "[+%lu.%03lus] ",
                            static_cast<unsigned long>(nowMs / 1000UL),
                            static_cast<unsigned long>(nowMs % 1000UL));
  }

  if (prefixLength < 0 || static_cast<size_t>(prefixLength) >= sizeof(entry))
  {
    prefixLength = 0;
  }

  snprintf(entry + prefixLength, sizeof(entry) - static_cast<size_t>(prefixLength), "%s", message);
  puts(entry);

  if (logMutex != nullptr && xSemaphoreTake(logMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    std::memcpy(logRing[logHead], entry, sizeof(entry));
    logHead = (logHead + 1) % LOG_RING_CAPACITY;
    if (logCount < LOG_RING_CAPACITY)
    {
      ++logCount;
    }
    xSemaphoreGive(logMutex);
  }
}

void logPrintf(const char *format, ...)
{
  char message[LOG_LINE_MAX_LENGTH];
  va_list args;
  va_start(args, format);
  vsnprintf(message, sizeof(message), format, args);
  va_end(args);

  // Strip a trailing newline if present so ring-buffer entries stay single-line.
  size_t length = std::strlen(message);
  while (length > 0 && (message[length - 1] == '\n' || message[length - 1] == '\r'))
  {
    message[--length] = '\0';
  }

  logLine(message);
}

size_t copyLogs(char *output, size_t outputSize)
{
  if (output == nullptr || outputSize == 0)
  {
    return 0;
  }

  size_t offset = 0;
  output[0] = '\0';

  if (logMutex != nullptr && xSemaphoreTake(logMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    const size_t start = (logHead + LOG_RING_CAPACITY - logCount) % LOG_RING_CAPACITY;
    for (size_t i = 0; i < logCount; ++i)
    {
      const char *line = logRing[(start + i) % LOG_RING_CAPACITY];
      const size_t lineLength = std::strlen(line);
      if (offset + lineLength + 2 > outputSize)
      {
        break;
      }
      std::memcpy(output + offset, line, lineLength);
      offset += lineLength;
      output[offset++] = '\n';
    }
    output[offset] = '\0';
    xSemaphoreGive(logMutex);
  }

  return offset;
}
