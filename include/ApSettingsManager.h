#ifndef AP_SETTINGS_MANAGER_H
#define AP_SETTINGS_MANAGER_H

#if defined(ESP8266)
    #include <ESP8266WiFi.h>
#elif defined(ESP32)
    #include <WiFi.h>
#else
    #error "Unsupported platform! Please use ESP8266 or ESP32."
#endif

#include <ArduinoJson.h>
#include <Preferences.h>
#include <ESPAsyncWebServer.h>
#include <DNSServer.h>

class ApSettingsManager {
public:
    AsyncWebServer server;

    ApSettingsManager();

    void begin(
        const String& apSsid = "ESP WiFI AP",
        const String& apPassword = "",
        unsigned long apTimeout = 180000,
        bool noApOnStart = false
    );

    void connectToWiFi();
    void startAccessPoint();
    void handle();

    void setLogJson(String& valuesJson);
    void setCustomParameters(String& paramsJson);

    String getWifiSsid();
    void setWifiSsid(const String& ssid);
    String getWifiPassword();
    void setWifiPassword(const String& pwd);

    String getParameter(const char* key, const String defaultValue = "");
    size_t setParameter(const char* key, const char* value);    

private:
    JsonDocument parameters;
    Preferences preferences;
    DNSServer dnsServer;    

    String wifiSsid;
    String wifiPassword;
    String apSsid;
    String apPassword;
    unsigned long apStartTime;
    unsigned long apTimeout;

    enum class WiFiState {
        IDLE,
        CONNECTING,
        CONNECTED,
        RETRY_WAIT,
        AP_MODE
    };

    WiFiState wifiState = WiFiState::IDLE;
    unsigned long wifiStateTime = 0;
    bool fallbackToApOnFailure = false;

    static constexpr unsigned long WIFI_CONNECT_TIMEOUT = 15000;
    static constexpr unsigned long WIFI_CHECK_INTERVAL = 30000;

    void handleConnectionSuccess();
    void handleConnectionFailure();

    String customValues;

    static void handleSettingsPage(AsyncWebServerRequest *request);
    static void handleNotFound(AsyncWebServerRequest *request);
    static void handleScan(AsyncWebServerRequest *request);
    void handleCustomValues(AsyncWebServerRequest *request);
    void handleParameters(AsyncWebServerRequest *request);
    void handleSave(AsyncWebServerRequest *request);
};

#endif
