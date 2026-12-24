#include "ota.hpp"

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <cstdio>

#include "logging.hpp"

#if __has_include("secrets.hpp")
#include "secrets.hpp"
#else
#error "secrets.hpp file not found. Please create a `secrets.hpp` file with the necessary credentials."
#endif

static bool otaStarted = false;

void initOTA(const char *hostname)
{
  if (otaStarted)
  {
    return;
  }

  ArduinoOTA.setHostname(hostname);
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
  logPrintf("OTA ready at %s.local", hostname);
}

void handleOTA()
{
  if (otaStarted)
  {
    ArduinoOTA.handle();
  }
}
