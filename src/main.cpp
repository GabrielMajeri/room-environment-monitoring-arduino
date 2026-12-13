#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h>
#include <Arduino.h>
#include <ArduinoHttpClient.h>
#include <WiFi.h>
#include <WiFiGeneric.h>

void initWiFi();
void initI2C();

void setup()
{
  // Initialize WiFi connection
  initWiFi();

  // Initialize I2C bus
  initI2C();
}

#if __has_include("secrets.hpp")
#include "secrets.hpp"
#else
#error "secrets.hpp file not found. Please create a secrets.hpp file with the necessary credentials."
#endif

#define STRINGIFY(x) #x

// By default, connects over I2C
Adafruit_BME280 bme280;
WiFiClient wifiClient;
HttpClient httpClient = HttpClient(wifiClient, INFLUXDB_HOST, INFLUXDB_PORT);

void initWiFi()
{
  // Initialize hostname
  puts("Updating device hostname...");
  WiFi.setHostname("ESP32-S3 @ " ROOM_NAME);

  // Set WiFi to station (client) mode
  puts("Switching to WiFi station mode...");
  WiFi.mode(WIFI_STA);

  // Connect to the known network
  auto status = WiFi.begin(HOME_NETWORK_SSID, HOME_NETWORK_PASSWORD);

  while (status != WL_CONNECTED)
  {
    puts("Waiting 1 second for WiFi to be set up...");

    // Wait several seconds for connection to be set up
    delay(1000);

    if (WiFi.status() == WL_CONNECTED)
    {
      break;
    }
  }

  // TODO: more robust handling; try reconnecting during runtime in case WiFi connection drops

  printf("Successfully connected to WiFi network '%s'\n", HOME_NETWORK_SSID);
  printf("Signal strength (RSSI): %d dBm\n", WiFi.RSSI());

  const auto ip_address = WiFi.localIP().toString();
  printf("My IP address: %s\n", ip_address.c_str());

  puts("Setting up NTP time synchronization...");
  configTime(0, 0, "pool.ntp.org", "time.nis.gov");

  setenv("TZ", "EET-2EEST,M3.5.0/3,M10.5.0/4", 1);
  tzset();

  puts("Synchronizing time with NTP server...");

  // Wait until a valid time is received from the NTP server
  // 1767218400 is the Unix time for Jan 1, 2026
  auto startTimeMillis = millis();
  time_t now = 0;
  while (time(&now) < 1767218400)
  {
    delay(500);
    if (millis() - startTimeMillis > 10000)
    {
      puts("Failed to synchronize time with NTP server!");
      break;
    }
  }
}

void initI2C()
{
  // Initialize I2C bus
  puts("Initializing I2C bus...");
  Wire.begin(1, 2, 100000); // SDA pin = 1, SCL pin = 2, frequency = 100kHz
  puts("I2C bus initialized successfully.");

  auto status = bme280.begin(0x76, &Wire);
  if (!status)
  {
    puts("Failed to initialize BME280 sensor!");
  }
}

// Function that gets current epoch time
unsigned long getTime()
{
  time_t now;
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo))
  {
    return 0;
  }
  time(&now);
  return now;
}

static char lineBuffer[256];

void loop()
{
  // Connect to the BME280 sensor at I2C address 0x76
  // and read temperature, pressure, and humidity values
  float temperature = bme280.readTemperature();
  float pressure = bme280.readPressure();
  float humidity = bme280.readHumidity();

  if (isnan(temperature) || isnan(pressure) || isnan(humidity))
  {
    puts("Failed to read from BME280 sensor!");
    puts("Skipping this iteration of the loop and waiting for 3 seconds before retrying...");
    delay(3000);
    return;
  }

  printf("Temperature: %f C\n", temperature);
  printf("Pressure: %f hPa\n", pressure / 100.0F);
  printf("Relative humidity: %f %%\n", humidity);

  if (WiFi.status() == WL_CONNECTED)
  {
    printf("Still connected to WiFi!\n");

    printf("Connected to WiFi network '%s'\n", HOME_NETWORK_SSID);
    printf("Signal strength (RSSI): %d dBm\n", WiFi.RSSI());
    const auto ip_address = WiFi.localIP().toString();
    printf("My IP address: %s\n", ip_address.c_str());

    puts("Making POST request to InfluxDB server...");

    snprintf(lineBuffer, sizeof(lineBuffer), "environment,room=bedroom temperature=%f,pressure=%f,humidity=%f %lu", temperature, pressure, humidity, getTime());
    String postData = String(lineBuffer);

    httpClient.beginRequest();
    httpClient.post("/api/v3/write_lp?db=" INFLUXDB_DATABASE_NAME);
    httpClient.sendHeader("Content-Type", "application/x-www-form-urlencoded");
    httpClient.sendHeader("Content-Length", postData.length());
    httpClient.sendHeader("Authorization", "Bearer " INFLUXDB_AUTH_TOKEN);
    httpClient.beginBody();
    httpClient.print(postData);
    httpClient.endRequest();

    // Read the status code and body of the response
    int statusCode = httpClient.responseStatusCode();
    String response = httpClient.responseBody();

    printf("Status code: %d\n", statusCode);
    printf("Response: %s\n", response.c_str());
  }

  // Wait for 1 second before taking the next reading
  delay(1000);
}
