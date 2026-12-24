#include "network.hpp"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiGeneric.h>

#include "config.hpp"
#include "formatting.hpp"
#include "logging.hpp"

#if __has_include("secrets.hpp")
#include "secrets.hpp"
#else
#error "secrets.hpp file not found. Please create a `secrets.hpp` file with the necessary credentials."
#endif

static char deviceHostname[64];
static bool wasWifiConnected = false;
static uint32_t lastWifiAttemptMillis = 0;

void initNetwork()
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

bool maintainNetwork(uint32_t now)
{
  const bool connected = WiFi.status() == WL_CONNECTED;
  bool justConnected = false;

  if (connected && !wasWifiConnected)
  {
    justConnected = true;
    logPrintf("Connected to WiFi network '%s'", HOME_NETWORK_SSID);
    logPrintf("Signal strength (RSSI): %d dBm", WiFi.RSSI());
    const String ipAddress = WiFi.localIP().toString();
    logPrintf("My IP address: %s", ipAddress.c_str());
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

  return justConnected;
}

const char *getDeviceHostname()
{
  return deviceHostname;
}

bool getValidTimestamp(time_t &timestamp)
{
  timestamp = time(nullptr);
  return timestamp >= EARLIEST_VALID_EPOCH;
}
