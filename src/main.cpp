#include <Adafruit_BME280.h>
#include <Arduino.h>
#include <ArduinoHttpClient.h>
#include <ArduinoOTA.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiGeneric.h>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "config.hpp"

#if __has_include("secrets.hpp")
#include "secrets.hpp"
#else
#error "secrets.hpp file not found. Please create a `secrets.hpp` file with the necessary credentials."
#endif

static Adafruit_BME280 bme280;
static WiFiClient wifiClient;
static HttpClient httpClient(wifiClient, VICTORIAMETRICS_HOST, VICTORIAMETRICS_PORT);
static WebServer webServer(WEB_SERVER_PORT);

static SemaphoreHandle_t stateMutex = nullptr;
static TaskHandle_t webServerTaskHandle = nullptr;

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

static TelemetrySnapshot telemetry;
static char logRing[LOG_RING_CAPACITY][LOG_LINE_MAX_LENGTH];
static size_t logHead = 0;
static size_t logCount = 0;
// Dedicated buffers for the single Core-0 HTTP task to avoid inflating its stack.
static char httpLogBuffer[LOG_RING_CAPACITY * LOG_LINE_MAX_LENGTH + 1];
static char httpJsonBuffer[640];

static char escapedRoomName[ROOM_TAG_BUFFER_SIZE];
static char lineBuffer[LINE_BUFFER_SIZE];
static char deviceHostname[64];

static bool i2cStarted = false;
static bool sensorReady = false;
static bool roomNameValid = false;
static bool wasWifiConnected = false;
static bool otaStarted = false;
static bool webServerStarted = false;
static uint32_t lastSensorAttemptMillis = 0;
static uint32_t lastWifiAttemptMillis = 0;
static uint32_t lastSampleMillis = 0;
static uint32_t lastUploadMillis = 0;

// Embedded null-terminated HTML from src/index.html via board_build.embed_txtfiles.
extern const char indexHtmlStart[] asm("_binary_src_index_html_start");

/// @brief Escapes a string for safe inclusion inside a JSON string literal.
static void escapeJsonString(const char *input, char *output, size_t outputSize)
{
  if (output == nullptr || outputSize == 0)
  {
    return;
  }

  size_t length = 0;
  auto appendChar = [&](char c)
  {
    if (length + 1 < outputSize)
    {
      output[length++] = c;
    }
  };

  for (const char *p = input; p != nullptr && *p != '\0'; ++p)
  {
    const unsigned char uc = static_cast<unsigned char>(*p);
    switch (uc)
    {
    case '"':
      appendChar('\\');
      appendChar('"');
      break;
    case '\\':
      appendChar('\\');
      appendChar('\\');
      break;
    case '\b':
      appendChar('\\');
      appendChar('b');
      break;
    case '\f':
      appendChar('\\');
      appendChar('f');
      break;
    case '\n':
      appendChar('\\');
      appendChar('n');
      break;
    case '\r':
      appendChar('\\');
      appendChar('r');
      break;
    case '\t':
      appendChar('\\');
      appendChar('t');
      break;
    default:
      if (uc >= 0x20)
      {
        appendChar(static_cast<char>(uc));
      }
      break;
    }
  }

  output[length] = '\0';
}

/// @brief Appends a timestamped line to the mutex-protected ring buffer and writes it to Serial.
static void logLine(const char *message)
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

  if (stateMutex != nullptr && xSemaphoreTake(stateMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    std::memcpy(logRing[logHead], entry, sizeof(entry));
    logHead = (logHead + 1) % LOG_RING_CAPACITY;
    if (logCount < LOG_RING_CAPACITY)
    {
      ++logCount;
    }
    xSemaphoreGive(stateMutex);
  }
}

/// @brief Formats a message and logs it to both Serial and the web log ring buffer.
static void logPrintf(const char *format, ...)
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

/// @brief Escapes a string for use as an InfluxDB line-protocol tag value.
/// @details Newline and carriage return characters are not allowed in tag values
/// and will cause the function to return `false`.
/// @param input The input string to escape.
/// @param output The output buffer where the escaped string will be stored.
/// @param outputSize The size of the output buffer.
/// @return `true` if the string was successfully escaped;
/// `false` if the input was invalid or the output buffer was too small.
static bool escapeInfluxTagValue(const char *input, char *output, size_t outputSize)
{
  if (input == nullptr || output == nullptr || outputSize == 0)
  {
    return false;
  }

  size_t outputLength = 0;
  for (const char *character = input; *character != '\0'; ++character)
  {
    if (*character == '\n' || *character == '\r')
    {
      return false;
    }

    const bool needsEscape =
        *character == ' ' || *character == ',' || *character == '=' || *character == '\\';
    const size_t requiredLength = needsEscape ? 2 : 1;
    if (outputLength + requiredLength >= outputSize)
    {
      return false;
    }

    if (needsEscape)
    {
      output[outputLength++] = '\\';
    }
    output[outputLength++] = *character;
  }

  output[outputLength] = '\0';
  return true;
}

/// @brief Initializes (or resets) the I2C bus and the BME280 sensor.
/// @return `true` if both the I2C bus and the BME280 sensor were successfully initialized; `false` otherwise.
static bool initI2C()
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

/// @brief Checks whether a BME280 reading is finite and within the sensor's rated operating range.
static bool isValidReading(float temperature, float pressure, float humidity)
{
  return isfinite(temperature) && isfinite(pressure) && isfinite(humidity) &&
         temperature >= -40.0F && temperature <= 85.0F &&
         pressure >= 30000.0F && pressure <= 110000.0F &&
         humidity >= 0.0F && humidity <= 100.0F;
}

/// @brief Builds a valid lowercase DNS/mDNS hostname from a prefix and room name.
static void buildHostname(const char *prefix, const char *roomName, char *output, size_t outputSize)
{
  if (output == nullptr || outputSize == 0)
  {
    return;
  }

  size_t length = 0;
  auto appendChar = [&](char c)
  {
    if (length + 1 < outputSize)
    {
      output[length++] = c;
    }
  };

  for (const char *p = prefix; p != nullptr && *p != '\0'; ++p)
  {
    appendChar(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
  }

  if (roomName != nullptr && *roomName != '\0')
  {
    if (length > 0 && output[length - 1] != '-')
    {
      appendChar('-');
    }

    for (const char *p = roomName; *p != '\0'; ++p)
    {
      const unsigned char uc = static_cast<unsigned char>(*p);
      if (std::isalnum(uc))
      {
        appendChar(static_cast<char>(std::tolower(uc)));
      }
      else if (length > 0 && output[length - 1] != '-')
      {
        appendChar('-');
      }
    }
  }

  while (length > 0 && output[length - 1] == '-')
  {
    --length;
  }

  output[length] = '\0';
}

/// @brief Updates the shared sensor-ready flag under the state mutex.
static void setSensorReadyState(bool ready)
{
  sensorReady = ready;
  if (stateMutex != nullptr && xSemaphoreTake(stateMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    telemetry.sensorReady = ready;
    xSemaphoreGive(stateMutex);
  }
}

/// @brief Updates the shared telemetry snapshot with the latest valid sample.
static void recordSample(float temperature, float pressure, float humidity, uint32_t sampleMillis)
{
  if (stateMutex != nullptr && xSemaphoreTake(stateMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    telemetry.hasSample = true;
    telemetry.temperature = temperature;
    telemetry.pressure = pressure;
    telemetry.humidity = humidity;
    telemetry.lastSampleMillis = sampleMillis;
    telemetry.sensorReady = true;
    xSemaphoreGive(stateMutex);
  }
}

/// @brief Updates the shared telemetry snapshot with the latest upload status.
static void recordUploadStatus(int statusCode, uint32_t attemptMillis)
{
  if (stateMutex != nullptr && xSemaphoreTake(stateMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    telemetry.hasUploadAttempt = true;
    telemetry.lastHttpStatus = statusCode;
    telemetry.lastUploadAttemptMillis = attemptMillis;
    xSemaphoreGive(stateMutex);
  }
}

/// @brief Serves the main HTML dashboard page.
static void handleRoot()
{
  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send_P(200, "text/html; charset=utf-8", indexHtmlStart);
}

/// @brief Serves a JSON snapshot of the latest readings and device health.
static void handleStatus()
{
  TelemetrySnapshot snapshot;
  if (stateMutex != nullptr && xSemaphoreTake(stateMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    snapshot = telemetry;
    xSemaphoreGive(stateMutex);
  }

  const uint32_t now = millis();
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  const int32_t rssi = wifiConnected ? WiFi.RSSI() : 0;
  const String ipAddress = wifiConnected ? WiFi.localIP().toString() : String("0.0.0.0");
  const bool ntpSynced = time(nullptr) >= EARLIEST_VALID_EPOCH;
  const uint32_t sampleAgeMs = snapshot.hasSample ? (now - snapshot.lastSampleMillis) : 0;
  const uint32_t uploadAgeMs = snapshot.hasUploadAttempt ? (now - snapshot.lastUploadAttemptMillis) : 0;

  char escapedRoomJson[ROOM_TAG_BUFFER_SIZE * 2];
  escapeJsonString(ROOM_NAME, escapedRoomJson, sizeof(escapedRoomJson));

  const int length = snprintf(
      httpJsonBuffer, sizeof(httpJsonBuffer),
      "{\"room\":\"%s\",\"hostname\":\"%s\",\"ip\":\"%s\",\"wifiConnected\":%s,"
      "\"rssi\":%ld,\"ntpSynced\":%s,\"sensorReady\":%s,\"uptimeMs\":%lu,\"freeHeap\":%lu,"
      "\"hasSample\":%s,\"temperature\":%.2f,\"pressureHpa\":%.2f,\"humidity\":%.2f,\"sampleAgeMs\":%lu,"
      "\"hasUploadAttempt\":%s,\"lastHttpStatus\":%d,\"uploadAgeMs\":%lu}",
      escapedRoomJson,
      deviceHostname,
      ipAddress.c_str(),
      wifiConnected ? "true" : "false",
      static_cast<long>(rssi),
      ntpSynced ? "true" : "false",
      snapshot.sensorReady ? "true" : "false",
      static_cast<unsigned long>(now),
      static_cast<unsigned long>(ESP.getFreeHeap()),
      snapshot.hasSample ? "true" : "false",
      snapshot.temperature,
      snapshot.pressure / 100.0F,
      snapshot.humidity,
      static_cast<unsigned long>(sampleAgeMs),
      snapshot.hasUploadAttempt ? "true" : "false",
      snapshot.lastHttpStatus,
      static_cast<unsigned long>(uploadAgeMs));

  webServer.sendHeader("Cache-Control", "no-store");
  if (length < 0 || static_cast<size_t>(length) >= sizeof(httpJsonBuffer))
  {
    webServer.send(500, "application/json", "{\"error\":\"status buffer overflow\"}");
    return;
  }
  webServer.send(200, "application/json", httpJsonBuffer);
}

/// @brief Serves the buffered log lines (oldest to newest) as plain text.
static void handleLogs()
{
  size_t offset = 0;
  httpLogBuffer[0] = '\0';

  if (stateMutex != nullptr && xSemaphoreTake(stateMutex, pdMS_TO_TICKS(50)) == pdTRUE)
  {
    const size_t start = (logHead + LOG_RING_CAPACITY - logCount) % LOG_RING_CAPACITY;
    for (size_t i = 0; i < logCount; ++i)
    {
      const char *line = logRing[(start + i) % LOG_RING_CAPACITY];
      const size_t lineLength = std::strlen(line);
      if (offset + lineLength + 2 > sizeof(httpLogBuffer))
      {
        break;
      }
      std::memcpy(httpLogBuffer + offset, line, lineLength);
      offset += lineLength;
      httpLogBuffer[offset++] = '\n';
    }
    httpLogBuffer[offset] = '\0';
    xSemaphoreGive(stateMutex);
  }

  webServer.sendHeader("Cache-Control", "no-store");
  webServer.send(200, "text/plain; charset=utf-8", httpLogBuffer);
}

/// @brief Background FreeRTOS task on Core 0 that services HTTP requests without blocking loop().
static void webServerTask(void * /*parameter*/)
{
  for (;;)
  {
    webServer.handleClient();
    vTaskDelay(pdMS_TO_TICKS(WEB_TASK_POLL_DELAY_MS));
  }
}

/// @brief Starts the HTTP status/log server and spawns its Core-0 FreeRTOS task.
static void initWebServer()
{
  webServer.on("/", HTTP_GET, handleRoot);
  webServer.on("/status", HTTP_GET, handleStatus);
  webServer.on("/logs", HTTP_GET, handleLogs);
  webServer.begin();

  const BaseType_t created = xTaskCreatePinnedToCore(
      webServerTask,
      "web_server",
      WEB_TASK_STACK_BYTES,
      nullptr,
      1,
      &webServerTaskHandle,
      0);
  if (created != pdPASS)
  {
    webServer.stop();
    logLine("Failed to create HTTP server task.");
    return;
  }

  webServerStarted = true;
  logPrintf("HTTP server ready at http://%s.local/", deviceHostname);
}

/// @brief Configures and starts the ArduinoOTA listener (called once WiFi connects).
static void initOTA()
{
  ArduinoOTA.setHostname(deviceHostname);
  ArduinoOTA.setPassword(OTA_PASSWORD);

  ArduinoOTA.onStart([]()
                     { logLine("OTA update started."); });
  ArduinoOTA.onEnd([]()
                   {
    putchar('\n');
    logLine("OTA update complete; rebooting..."); });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total)
                        {
    if (total > 0)
    {
      printf("OTA progress: %u%%\r", (progress * 100U) / total);
    } });
  ArduinoOTA.onError([](ota_error_t error)
                     {
    putchar('\n');
    const char *reason = "Unknown Error";
    switch (error)
    {
    case OTA_AUTH_ERROR:
      reason = "Auth Failed";
      break;
    case OTA_BEGIN_ERROR:
      reason = "Begin Failed";
      break;
    case OTA_CONNECT_ERROR:
      reason = "Connect Failed";
      break;
    case OTA_RECEIVE_ERROR:
      reason = "Receive Failed";
      break;
    case OTA_END_ERROR:
      reason = "End Failed";
      break;
    default:
      break;
    }
    logPrintf("OTA error [%u]: %s", static_cast<unsigned int>(error), reason); });

  ArduinoOTA.begin();
  otaStarted = true;
  logPrintf("OTA ready at %s.local", deviceHostname);
}

/// @brief Initializes the WiFi connection and sets up NTP time synchronization.
static void initWiFi()
{
  buildHostname("esp32-wroom-32", ROOM_NAME, deviceHostname, sizeof(deviceHostname));

  logLine("Setting up WiFi station...");
  WiFi.setHostname(deviceHostname);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(HOME_NETWORK_SSID, HOME_NETWORK_PASSWORD);
  lastWifiAttemptMillis = millis();

  logLine("Setting up NTP time synchronization...");
  configTime(0, 0, "pool.ntp.org", "time.nis.gov");
  setenv("TZ", "EET-2EEST,M3.5.0/3,M10.5.0/4", 1);
  tzset();
}

/// @brief Maintains the WiFi connection by checking the connection status and attempting to reconnect if necessary.
/// @param now The current time in milliseconds since the program started.
static void maintainWiFi(uint32_t now)
{
  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !wasWifiConnected)
  {
    logPrintf("Connected to WiFi network '%s'", HOME_NETWORK_SSID);
    logPrintf("Signal strength (RSSI): %d dBm", WiFi.RSSI());
    const String ipAddress = WiFi.localIP().toString();
    logPrintf("My IP address: %s", ipAddress.c_str());
    if (!otaStarted)
    {
      initOTA();
    }
    if (!webServerStarted)
    {
      initWebServer();
    }
  }
  else if (!connected && wasWifiConnected)
  {
    logLine("WiFi connection lost.");
  }
  wasWifiConnected = connected;

  if (!connected && now - lastWifiAttemptMillis >= WIFI_RETRY_INTERVAL_MS)
  {
    logLine("Retrying WiFi connection...");
    WiFi.reconnect();
    lastWifiAttemptMillis = now;
  }
}

/// @brief Checks if the system time is valid and synchronized with NTP.
/// @param timestamp A reference to a `time_t` variable where the current timestamp will be stored if valid.
/// @return `true` if the system time is valid and synchronized; `false` otherwise.
static bool getValidTimestamp(time_t &timestamp)
{
  timestamp = time(nullptr);
  return timestamp >= EARLIEST_VALID_EPOCH;
}

/// @brief  Sends a measurement to the VictoriaMetrics server using the InfluxDB line protocol.
/// @param temperature Current temperature in degrees Celsius
/// @param pressure Current pressure in Pascals
/// @param humidity Current relative humidity in percentage
static void sendMeasurement(float temperature, float pressure, float humidity)
{
  if (WiFi.status() != WL_CONNECTED)
  {
    return;
  }

  time_t timestamp;
  if (!getValidTimestamp(timestamp))
  {
    logLine("System time is not synchronized; skipping this upload.");
    return;
  }

  const int lineLength = snprintf(
      lineBuffer, sizeof(lineBuffer),
      "environment,room=%s temperature=%f,pressure=%f,humidity=%f %lld",
      escapedRoomName, temperature, pressure, humidity, static_cast<long long>(timestamp));
  if (lineLength < 0 || static_cast<size_t>(lineLength) >= sizeof(lineBuffer))
  {
    logLine("Measurement line is too long; skipping this upload.");
    return;
  }

  logLine("Making POST request to VictoriaMetrics server...");
  httpClient.beginRequest();
  httpClient.post("/api/v2/write");
  httpClient.sendHeader("Content-Type", "text/plain");
  httpClient.sendHeader("Content-Length", lineLength);
  httpClient.beginBody();
  httpClient.print(lineBuffer);
  httpClient.endRequest();

  const int statusCode = httpClient.responseStatusCode();
  const String response = httpClient.responseBody();
  recordUploadStatus(statusCode, millis());
  if (statusCode >= 200 && statusCode < 300)
  {
    logPrintf("VictoriaMetrics accepted the measurement (HTTP %d).", statusCode);
  }
  else
  {
    logPrintf("VictoriaMetrics upload failed (HTTP %d): %s", statusCode, response.c_str());
  }
}

void setup()
{
  Serial.begin(115200);
  stateMutex = xSemaphoreCreateMutex();
  if (stateMutex == nullptr)
  {
    puts("Warning: failed to create state mutex; web logs/status locking disabled.");
  }

  httpClient.setHttpResponseTimeout(HTTP_RESPONSE_TIMEOUT_MS);

  roomNameValid = escapeInfluxTagValue(ROOM_NAME, escapedRoomName, sizeof(escapedRoomName));
  if (!roomNameValid)
  {
    logLine("ROOM_NAME is invalid or too long for an InfluxDB tag; uploads are disabled.");
  }

  setSensorReadyState(initI2C());
  lastSensorAttemptMillis = millis();

  initWiFi();
  lastSampleMillis = millis();
  lastUploadMillis = lastSampleMillis - UPLOAD_INTERVAL_MS;
}

void loop()
{
  const uint32_t now = millis();
  // Ensure WiFi is still connected and attempt to reconnect if necessary
  maintainWiFi(now);

  // Handle OTA requests before any early returns so sensor faults can't block updates
  if (otaStarted)
  {
    ArduinoOTA.handle();
  }

  // Check if the sensor is ready; if not, attempt to initialize it again after a retry interval
  if (!sensorReady)
  {
    if (now - lastSensorAttemptMillis >= SENSOR_RETRY_INTERVAL_MS)
    {
      lastSensorAttemptMillis = now;
      setSensorReadyState(initI2C());
    }
    delay(10);
    return;
  }

  // Avoid reading the sensor too frequently
  if (now - lastSampleMillis < SAMPLE_INTERVAL_MS)
  {
    delay(10);
    return;
  }
  lastSampleMillis = now;

  // Read latest sensor data
  const float temperature = bme280.readTemperature();
  const float pressure = bme280.readPressure();
  const float humidity = bme280.readHumidity();
  if (!isValidReading(temperature, pressure, humidity))
  {
    logPrintf("Invalid BME280 reading (T=%f C, P=%f hPa, H=%f %%). Will retry initialization.",
              temperature, pressure / 100.0F, humidity);
    setSensorReadyState(false);
    lastSensorAttemptMillis = now;
    delay(10);
    return;
  }

  recordSample(temperature, pressure, humidity, now);
  logPrintf("Temperature: %.2f C, Pressure: %.2f hPa, Humidity: %.2f %%",
            temperature, pressure / 100.0F, humidity);

  // Send the measurement to the VictoriaMetrics server,
  // but only if enough time has passed since the last upload
  if (roomNameValid && now - lastUploadMillis >= UPLOAD_INTERVAL_MS)
  {
    lastUploadMillis = now;
    sendMeasurement(temperature, pressure, humidity);
  }

  delay(10);
}
