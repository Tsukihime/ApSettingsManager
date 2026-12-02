#include "ApSettingsManager.h"
#include "index_html_gz.h"

ApSettingsManager::ApSettingsManager(): server(80) {}

void ApSettingsManager::begin(const String& apSsid, const String& apPassword, unsigned long apTimeout,
    bool noApOnStart) {
    this->apSsid = apSsid;
    this->apPassword = apPassword;
    this->apTimeout = apTimeout;
    customValues = "{}";

    preferences.begin("__ap_settings");

    wifiSsid = preferences.getString("wifiSsid", "");
    wifiPassword = preferences.getString("wifiPassword", "");

    parameters["header"] = apSsid;
    parameters["wifiSsid"] = wifiSsid;
    parameters["wifiPassword"] = wifiPassword;
    parameters["sections"].to<JsonArray>();

    WiFi.hostname(apSsid);

    fallbackToApOnFailure = !noApOnStart;
    connectToWiFi();

    server.onNotFound(handleNotFound);
    server.on("/settings", HTTP_GET, handleSettingsPage);
    server.on("/scan", HTTP_GET, handleScan);
    server.on("/cvalues", HTTP_GET, [this](AsyncWebServerRequest *request) { this->handleCustomValues(request); });
    server.on("/parameters", HTTP_GET, [this](AsyncWebServerRequest *request) { this->handleParameters(request); });
    server.on("/save", HTTP_POST, [this](AsyncWebServerRequest *request) { this->handleSave(request); });
    server.begin();
}

void ApSettingsManager::connectToWiFi() {
    if (wifiState == WiFiState::CONNECTING) {
        return;
    }

    if (wifiState == WiFiState::AP_MODE) {
        dnsServer.stop();
    }

    Serial.println("Connecting to Wi-Fi: " + wifiSsid);
    wifiState = WiFiState::CONNECTING;
    wifiStateTime = millis();

    bool wifiStopped = false;
    if (wifiSsid.length() != 0) {
        if (WiFi.getMode() != WIFI_OFF) {
            Serial.println("Restarting Wi-Fi before connecting");
        }
        wifiStopped = WiFi.mode(WIFI_OFF);
        if (!wifiStopped) {
            Serial.println("Failed to switch Wi-Fi off");
        }
    }

    if (!WiFi.mode(WIFI_STA)) {
        handleConnectionFailure();
        return;
    }

    // The state machine owns retries; do not run a competing auto-reconnect.
    WiFi.setAutoReconnect(false);
    if (!wifiStopped) {
        WiFi.disconnect(false, false);
    }

    // No saved network: there is no reason to wait for a connection timeout.
    if (wifiSsid.length() == 0) {
        handleConnectionFailure();
        return;
    }

    WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
    wifiStateTime = millis();
}

void ApSettingsManager::handleConnectionSuccess() {
    Serial.println("Connected! IP: " + WiFi.localIP().toString());
    fallbackToApOnFailure = false;
    wifiState = WiFiState::CONNECTED;
}

void ApSettingsManager::handleConnectionFailure() {
    Serial.printf("Failed to connect to Wi-Fi (status %d)\n", static_cast<int>(WiFi.status()));

    const bool startAp = fallbackToApOnFailure;
    fallbackToApOnFailure = false;

    if (startAp) {
        startAccessPoint();
    } else {
        wifiState = WiFiState::RETRY_WAIT;
        wifiStateTime = millis();
    }
}

void ApSettingsManager::startAccessPoint() {
    Serial.println("Starting access point");
    fallbackToApOnFailure = false;

    if (wifiState == WiFiState::AP_MODE) {
        dnsServer.stop();
    }

    WiFi.disconnect(false, false);
    if (!WiFi.mode(WIFI_AP) || !WiFi.softAP(apSsid.c_str(), apPassword.c_str())) {
        Serial.println("Failed to start access point");
        wifiState = WiFiState::RETRY_WAIT;
        wifiStateTime = millis();
        return;
    }

    Serial.println("Access point: " + apSsid + ", IP: " + WiFi.softAPIP().toString());
    dnsServer.start(53, "*", WiFi.softAPIP());
    apStartTime = millis();
    wifiState = WiFiState::AP_MODE;
}

void ApSettingsManager::handle() {
    const unsigned long now = millis();

    switch (wifiState) {
        case WiFiState::IDLE:
            break;

        case WiFiState::CONNECTING:
            if (WiFi.status() == WL_CONNECTED) {
                handleConnectionSuccess();
            } else if (now - wifiStateTime >= WIFI_CONNECT_TIMEOUT) {
                handleConnectionFailure();
            }
            break;

        case WiFiState::CONNECTED:
            if (WiFi.status() != WL_CONNECTED) {
                Serial.println("Wi-Fi connection lost, waiting to reconnect...");
                wifiState = WiFiState::RETRY_WAIT;
                wifiStateTime = now;
            }
            break;

        case WiFiState::RETRY_WAIT:
            if (WiFi.status() == WL_CONNECTED) {
                handleConnectionSuccess();
            } else if (now - wifiStateTime >= WIFI_CHECK_INTERVAL) {
                connectToWiFi();
            }
            break;

        case WiFiState::AP_MODE:
            dnsServer.processNextRequest();
            if (apTimeout > 0 && WiFi.softAPgetStationNum() == 0 &&
                now - apStartTime >= apTimeout) {
                Serial.println("Nobody connected to the access point for the timeout period, rebooting...");
                ESP.restart();
            }
            break;
    }
}

void ApSettingsManager::handleSettingsPage(AsyncWebServerRequest *request) {
    AsyncWebServerResponse *response = request->beginResponse(200, "text/html", index_html_gz_data, index_html_gz_len, nullptr);
    response->addHeader("Content-Encoding", "gzip");
    request->send(response);
}

void ApSettingsManager::handleNotFound(AsyncWebServerRequest *request) {
    Serial.print("Intercepting request: " + request->url());
    
    AsyncWebServerResponse *response = request->beginResponse(302, "text/plain", "");
    if (request->url() == "/") {
        Serial.println(" -> Redirecting to /settings");
        response->addHeader("Location", "/settings");
    } else {
        Serial.println(" -> Redirecting to root");
        response->addHeader("Location", "/");
    }
    response->addHeader("Connection", "close");
    request->send(response);
}

void ApSettingsManager::handleScan(AsyncWebServerRequest *request) {
    int n = WiFi.scanComplete();
    if (n >= 0) {
        Serial.printf("Scan complete, found %d networks\n", n);
        String json = "[";
        for (int i = 0; i < n; ++i) {
            json += "{\"ssid\":\"" + WiFi.SSID(i) + "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
            if (i < n - 1) json += ",";
        }
        json += "]";
        request->send(200, "application/json", json);
        WiFi.scanDelete();
        return;
    }
    if (n == -1) {
        Serial.println("Scan in progress, returning wait state");
    } else {
        Serial.println("No scan in progress, starting new scan");
        WiFi.scanNetworks(true, true);
    }
    String json = R"({"state": "wait"})";
    request->send(200, "application/json", json);
}

void ApSettingsManager::handleCustomValues(AsyncWebServerRequest *request) {
    request->send(200, "application/json", customValues);
}

void ApSettingsManager::handleParameters(AsyncWebServerRequest *request) {
    String json;
    serializeJson(parameters, json);
    request->send(200, "application/json", json);
}

void ApSettingsManager::handleSave(AsyncWebServerRequest *request) {
    if (request->hasParam("wifiSsid", true)) {
        preferences.putString("wifiSsid", request->getParam("wifiSsid", true)->value());
    }
    if (request->hasParam("wifiPassword", true)) {
        preferences.putString("wifiPassword", request->getParam("wifiPassword", true)->value());
    }

    for (JsonObject section : parameters["sections"].as<JsonArray>()) {
        for (JsonObject row : section["rows"].as<JsonArray>()) {
            String paramName = row["name"].as<String>();
            if (request->hasParam(paramName.c_str(), true)) {
                String paramValue = request->getParam(paramName.c_str(), true)->value();
                preferences.putString(paramName.c_str(), paramValue);
            }
        }
    }

    request->send(200, "text/plain", "Settings saved! Rebooting...");
    request->onDisconnect([]() {
        Serial.println("Settings saved! Rebooting...");
        ESP.restart();
    });
}

void ApSettingsManager::setLogJson(String& valuesJson) {
    customValues = valuesJson;
}

void ApSettingsManager::setCustomParameters(String& paramsJson) {
    JsonDocument inputDoc;
    DeserializationError error = deserializeJson(inputDoc, paramsJson);

    if (error) {
        Serial.print("json deserialization error: ");
        Serial.println(error.c_str());
        return;
    }

    parameters["sections"] = inputDoc.as<JsonArray>();

    for (JsonObject section : parameters["sections"].as<JsonArray>()) {
        for (JsonObject row : section["rows"].as<JsonArray>()) {
            String paramName = row["name"].as<String>();
            if (preferences.isKey(paramName.c_str())) {
                row["value"] = preferences.getString(paramName.c_str(), "");
            } else {
                preferences.putString(paramName.c_str(), row["value"].as<String>());
            }
        }
    }
}

String ApSettingsManager::getWifiSsid() {
    return wifiSsid;
}

void ApSettingsManager::setWifiSsid(const String& ssid) {
    wifiSsid = ssid;
    preferences.putString("wifiSsid", ssid);
}

String ApSettingsManager::getWifiPassword() {
    return wifiPassword;
}

void ApSettingsManager::setWifiPassword(const String& pwd) {
    wifiPassword = pwd;
    preferences.putString("wifiPassword", pwd);
}

String ApSettingsManager::getParameter(const char* key, const String defaultValue) {
    return preferences.getString(key, defaultValue);
}

size_t ApSettingsManager::setParameter(const char* key, const char* value) {
    return preferences.putString(key, value);
}
