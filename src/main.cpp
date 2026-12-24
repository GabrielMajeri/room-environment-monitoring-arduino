#include <Adafruit_BME280.h>
#include <Arduino.h>
#include <ArduinoHttpClient.h>
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <WiFiGeneric.h>
#include <cctype>

#include "config.hpp"

#if __has_include("secrets.hpp")
#include "secrets.hpp"
#else
#error "secrets.hpp file not found. Please create a `secrets.hpp` file with the necessary credentials."
#endif

static Adafruit_BME280 bme280;
static WiFiClient wifiClient;
static HttpClient httpClient(wifiClient, VICTORIAMETRICS_HOST, VICTORIAMETRICS_PORT);

static char escapedRoomName[ROOM_TAG_BUFFER_SIZE];
static char lineBuffer[LINE_BUFFER_SIZE];
static char deviceHostname[64];

static bool i2cStarted = false;
static bool sensorReady = false;
static bool roomNameValid = false;
static bool wasWifiConnected = false;
static bool otaStarted = false;
static uint32_t lastSensorAttemptMillis = 0;
static uint32_t lastWifiAttemptMillis = 0;
static uint32_t lastSampleMillis = 0;
static uint32_t lastUploadMillis = 0;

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
    puts("Resetting I2C bus...");
    Wire.end();
    i2cStarted = false;
    delay(10);
  }

  puts("Initializing I2C bus...");
  i2cStarted = Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_CLOCK_HZ);
  if (!i2cStarted)
  {
    puts("Failed to initialize I2C bus.");
    return false;
  }
  puts("I2C bus initialized.");

  if (!bme280.begin(SENSOR_I2C_ADDRESS, &Wire))
  {
    puts("Failed to initialize BME280 sensor!");
    return false;
  }

  puts("BME280 sensor initialized.");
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

/// @brief Configures and starts the ArduinoOTA listener (called once WiFi connects).
static void initOTA()
{
  ArduinoOTA.setHostname(deviceHostname);
  ArduinoOTA.setPassword(OTA_PASSWORD);

  ArduinoOTA.onStart([]()
                     { puts("OTA update started."); });
  ArduinoOTA.onEnd([]()
                   { puts("\nOTA update complete; rebooting..."); });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total)
                        {
    if (total > 0)
    {
      printf("OTA progress: %u%%\r", (progress * 100U) / total);
    } });
  ArduinoOTA.onError([](ota_error_t error)
                     {
    printf("\nOTA error [%u]: ", static_cast<unsigned int>(error));
    switch (error)
    {
    case OTA_AUTH_ERROR:
      puts("Auth Failed");
      break;
    case OTA_BEGIN_ERROR:
      puts("Begin Failed");
      break;
    case OTA_CONNECT_ERROR:
      puts("Connect Failed");
      break;
    case OTA_RECEIVE_ERROR:
      puts("Receive Failed");
      break;
    case OTA_END_ERROR:
      puts("End Failed");
      break;
    default:
      puts("Unknown Error");
      break;
    } });

  ArduinoOTA.begin();
  otaStarted = true;
  printf("OTA ready at %s.local\n", deviceHostname);
}

/// @brief Initializes the WiFi connection and sets up NTP time synchronization.
static void initWiFi()
{
  buildHostname("esp32-wroom-32", ROOM_NAME, deviceHostname, sizeof(deviceHostname));

  puts("Setting up WiFi station...");
  WiFi.setHostname(deviceHostname);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(HOME_NETWORK_SSID, HOME_NETWORK_PASSWORD);
  lastWifiAttemptMillis = millis();

  puts("Setting up NTP time synchronization...");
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
    printf("Connected to WiFi network '%s'\n", HOME_NETWORK_SSID);
    printf("Signal strength (RSSI): %d dBm\n", WiFi.RSSI());
    const String ipAddress = WiFi.localIP().toString();
    printf("My IP address: %s\n", ipAddress.c_str());
    if (!otaStarted)
    {
      initOTA();
    }
  }
  else if (!connected && wasWifiConnected)
  {
    puts("WiFi connection lost.");
  }
  wasWifiConnected = connected;

  if (!connected && now - lastWifiAttemptMillis >= WIFI_RETRY_INTERVAL_MS)
  {
    puts("Retrying WiFi connection...");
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
    puts("System time is not synchronized; skipping this upload.");
    return;
  }

  const int lineLength = snprintf(
      lineBuffer, sizeof(lineBuffer),
      "environment,room=%s temperature=%f,pressure=%f,humidity=%f %lld",
      escapedRoomName, temperature, pressure, humidity, static_cast<long long>(timestamp));
  if (lineLength < 0 || static_cast<size_t>(lineLength) >= sizeof(lineBuffer))
  {
    puts("Measurement line is too long; skipping this upload.");
    return;
  }

  puts("Making POST request to VictoriaMetrics server...");
  httpClient.beginRequest();
  httpClient.post("/api/v2/write");
  httpClient.sendHeader("Content-Type", "text/plain");
  httpClient.sendHeader("Content-Length", lineLength);
  httpClient.beginBody();
  httpClient.print(lineBuffer);
  httpClient.endRequest();

  const int statusCode = httpClient.responseStatusCode();
  const String response = httpClient.responseBody();
  if (statusCode >= 200 && statusCode < 300)
  {
    printf("VictoriaMetrics accepted the measurement (HTTP %d).\n", statusCode);
  }
  else
  {
    printf("VictoriaMetrics upload failed (HTTP %d): %s\n", statusCode, response.c_str());
  }
}

void setup()
{
  Serial.begin(115200);

  httpClient.setHttpResponseTimeout(HTTP_RESPONSE_TIMEOUT_MS);

  roomNameValid = escapeInfluxTagValue(ROOM_NAME, escapedRoomName, sizeof(escapedRoomName));
  if (!roomNameValid)
  {
    puts("ROOM_NAME is invalid or too long for an InfluxDB tag; uploads are disabled.");
  }

  sensorReady = initI2C();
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
      sensorReady = initI2C();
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
    printf("Invalid BME280 reading (T=%f C, P=%f hPa, H=%f %%). Will retry initialization.\n",
           temperature, pressure / 100.0F, humidity);
    sensorReady = false;
    lastSensorAttemptMillis = now;
    delay(10);
    return;
  }

  printf("Temperature: %f C\n", temperature);
  printf("Pressure: %f hPa\n", pressure / 100.0F);
  printf("Relative humidity: %f %%\n", humidity);

  // Send the measurement to the VictoriaMetrics server,
  // but only if enough time has passed since the last upload
  if (roomNameValid && now - lastUploadMillis >= UPLOAD_INTERVAL_MS)
  {
    lastUploadMillis = now;
    sendMeasurement(temperature, pressure, humidity);
  }

  delay(10);
}
