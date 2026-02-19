/*
 * Motorcycle Cornering Lights System - CORRECTED VERSION
 * Xiao ESP32-C6 with DFRobot Distance Sensors
 * 
 * FIXES:
 * - Changed AP IP to 192.168.5.1 (avoids conflict with smart rollers)
 * - Uses DFRobot's custom I2C protocol (address 0x74)
 * - NO external libraries needed!
 * - Updated for ESP32-C6 pin mapping
 * 
 * Hardware:
 * - Xiao ESP32-C6
 * - TCA9548A I2C Multiplexer
 * - 2x DFRobot Laser Distance Sensors (SEN0590, address 0x74)
 * - 2x P-Channel MOSFETs (IRF9540) for light control
 * 
 * Pin Assignments (ESP32-C6):
 * - D2 (GPIO2): Left light control
 * - D3 (GPIO21): Right light control
 * - D4 (GPIO22): I2C SDA (to TCA9548A)
 * - D5 (GPIO23): I2C SCL (to TCA9548A)
 */

#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <Preferences.h>

// ============================================================================
// PIN DEFINITIONS
// ============================================================================
#define LEFT_LIGHT_PIN      2    // D2 (GPIO2)
#define RIGHT_LIGHT_PIN     21   // D3 (GPIO21)
#define I2C_SDA            22   // D4 (GPIO22)
#define I2C_SCL            23   // D5 (GPIO23)

// ============================================================================
// I2C ADDRESSES
// ============================================================================
#define TCA9548A_ADDR       0x70
#define SENSOR_ADDR         0x74  // DFRobot sensor address
#define LEFT_SENSOR_CH      0
#define RIGHT_SENSOR_CH     1

// ============================================================================
// DFROBOT SENSOR REGISTERS
// ============================================================================
#define SENSOR_START_REG    0x10
#define SENSOR_DATA_REG     0x02
#define SENSOR_START_CMD    0xB0

// ============================================================================
// DEFAULT CONFIGURATION
// ============================================================================
struct Config {
  char deviceName[32];
  char wifiSSID[64];
  char wifiPassword[64];
  bool useAPMode;
  char apPassword[64];
  
  float sensorSpacing;        // Distance between sensors in mm
  float leanThreshold;        // Lean angle to activate lights (degrees)
  float hysteresis;           // Hysteresis to prevent flickering (degrees)
  
  uint16_t minDistance;       // Minimum valid sensor reading (mm)
  uint16_t maxDistance;       // Maximum valid sensor reading (mm)
  uint16_t sampleInterval;    // Time between sensor readings (ms)
  
  float leftSensorOffset;     // Calibration offset for left sensor (mm)
  float rightSensorOffset;    // Calibration offset for right sensor (mm)
};

Config config = {
  "Cornering-Lights",       // Device name (different from rollers!)
  "",                       // WiFi SSID (empty = AP mode)
  "",                       // WiFi Password
  true,                     // Start in AP mode
  "cornering123",           // AP Password
  
  800.0,                    // Sensor spacing: 800mm
  15.0,                     // Lean threshold: 15 degrees
  3.0,                      // Hysteresis: 3 degrees
  
  50,                       // Min distance: 50mm
  2000,                     // Max distance: 2000mm
  100,                      // Sample interval: 100ms
  
  0.0,                      // Left sensor offset
  0.0                       // Right sensor offset
};

// ============================================================================
// GLOBAL OBJECTS
// ============================================================================
WebServer server(80);
Preferences preferences;

// ============================================================================
// STATE VARIABLES
// ============================================================================
struct SensorData {
  uint16_t leftDistance;
  uint16_t rightDistance;
  bool leftValid;
  bool rightValid;
  float leanAngle;
  bool leftLightOn;
  bool rightLightOn;
  unsigned long lastUpdate;
  unsigned long uptime;
  uint32_t errorCount;
} sensorData = {0, 0, false, false, 0.0, false, false, 0, 0, 0};

unsigned long lastSampleTime = 0;
bool systemInitialized = false;

// ============================================================================
// TCA9548A MULTIPLEXER FUNCTIONS
// ============================================================================

void tcaSelect(uint8_t channel) {
  if (channel > 7) return;
  Wire.beginTransmission(TCA9548A_ADDR);
  Wire.write(1 << channel);
  Wire.endTransmission();
}

void tcaDisableAll() {
  Wire.beginTransmission(TCA9548A_ADDR);
  Wire.write(0);
  Wire.endTransmission();
}

// ============================================================================
// DFROBOT SENSOR FUNCTIONS
// ============================================================================

bool writeReg(uint8_t reg, const void* pBuf, size_t size) {
  if (pBuf == NULL) {
    Serial.println("ERROR: null pointer");
    return false;
  }
  
  uint8_t* _pBuf = (uint8_t*)pBuf;
  Wire.beginTransmission(SENSOR_ADDR);
  Wire.write(&reg, 1);
  
  for (uint16_t i = 0; i < size; i++) {
    Wire.write(_pBuf[i]);
  }
  
  return (Wire.endTransmission() == 0);
}

uint8_t readReg(uint8_t reg, void* pBuf, size_t size) {
  if (pBuf == NULL) {
    Serial.println("ERROR: null pointer");
    return 0;
  }
  
  uint8_t* _pBuf = (uint8_t*)pBuf;
  Wire.beginTransmission(SENSOR_ADDR);
  Wire.write(&reg, 1);
  
  if (Wire.endTransmission() != 0) {
    return 0;
  }
  
  delay(20);
  Wire.requestFrom(SENSOR_ADDR, (uint8_t)size);
  
  for (uint16_t i = 0; i < size; i++) {
    _pBuf[i] = Wire.read();
  }
  
  return size;
}

uint16_t readDistance() {
  uint8_t cmd = SENSOR_START_CMD;
  uint8_t buf[2] = {0};
  
  // Start measurement
  if (!writeReg(SENSOR_START_REG, &cmd, 1)) {
    return 0;
  }
  
  delay(50);  // Wait for measurement
  
  // Read data
  if (readReg(SENSOR_DATA_REG, buf, 2) != 2) {
    return 0;
  }
  
  // Calculate distance (from DFRobot example)
  uint16_t distance = buf[0] * 256 + buf[1] + 10;
  return distance;
}

// ============================================================================
// SENSOR INITIALIZATION
// ============================================================================

bool initializeSensors() {
  Serial.println("Initializing DFRobot sensors via TCA9548A...");
  
  // Test left sensor on channel 0
  tcaSelect(LEFT_SENSOR_CH);
  delay(10);
  
  uint16_t testDist = readDistance();
  if (testDist == 0 || testDist > 5000) {
    Serial.println("ERROR: Failed to initialize left sensor!");
    return false;
  }
  Serial.printf("✓ Left sensor initialized on channel 0 (test: %d mm)\n", testDist);
  
  // Test right sensor on channel 1
  tcaSelect(RIGHT_SENSOR_CH);
  delay(10);
  
  testDist = readDistance();
  if (testDist == 0 || testDist > 5000) {
    Serial.println("ERROR: Failed to initialize right sensor!");
    return false;
  }
  Serial.printf("✓ Right sensor initialized on channel 1 (test: %d mm)\n", testDist);
  
  tcaDisableAll();
  return true;
}

// ============================================================================
// CONFIGURATION MANAGEMENT
// ============================================================================

void loadConfig() {
  preferences.begin("cornering", false);
  
  preferences.getString("deviceName", config.deviceName, sizeof(config.deviceName));
  preferences.getString("wifiSSID", config.wifiSSID, sizeof(config.wifiSSID));
  preferences.getString("wifiPass", config.wifiPassword, sizeof(config.wifiPassword));
  config.useAPMode = preferences.getBool("useAPMode", true);
  preferences.getString("apPass", config.apPassword, sizeof(config.apPassword));
  
  config.sensorSpacing = preferences.getFloat("spacing", 800.0);
  config.leanThreshold = preferences.getFloat("threshold", 15.0);
  config.hysteresis = preferences.getFloat("hysteresis", 3.0);
  
  config.minDistance = preferences.getUShort("minDist", 50);
  config.maxDistance = preferences.getUShort("maxDist", 2000);
  config.sampleInterval = preferences.getUShort("sampleInt", 100);
  
  config.leftSensorOffset = preferences.getFloat("leftOffset", 0.0);
  config.rightSensorOffset = preferences.getFloat("rightOffset", 0.0);
  
  preferences.end();
  
  Serial.println("Configuration loaded from EEPROM");
}

void saveConfig() {
  preferences.begin("cornering", false);
  
  preferences.putString("deviceName", config.deviceName);
  preferences.putString("wifiSSID", config.wifiSSID);
  preferences.putString("wifiPass", config.wifiPassword);
  preferences.putBool("useAPMode", config.useAPMode);
  preferences.putString("apPass", config.apPassword);
  
  preferences.putFloat("spacing", config.sensorSpacing);
  preferences.putFloat("threshold", config.leanThreshold);
  preferences.putFloat("hysteresis", config.hysteresis);
  
  preferences.putUShort("minDist", config.minDistance);
  preferences.putUShort("maxDist", config.maxDistance);
  preferences.putUShort("sampleInt", config.sampleInterval);
  
  preferences.putFloat("leftOffset", config.leftSensorOffset);
  preferences.putFloat("rightOffset", config.rightSensorOffset);
  
  preferences.end();
  
  Serial.println("Configuration saved to EEPROM");
}

void resetConfig() {
  preferences.begin("cornering", false);
  preferences.clear();
  preferences.end();
  
  // Reload defaults
  strcpy(config.deviceName, "Cornering-Lights");
  config.wifiSSID[0] = '\0';
  config.wifiPassword[0] = '\0';
  config.useAPMode = true;
  strcpy(config.apPassword, "cornering123");
  
  config.sensorSpacing = 800.0;
  config.leanThreshold = 15.0;
  config.hysteresis = 3.0;
  config.minDistance = 50;
  config.maxDistance = 2000;
  config.sampleInterval = 100;
  config.leftSensorOffset = 0.0;
  config.rightSensorOffset = 0.0;
  
  Serial.println("Configuration reset to defaults");
}

// ============================================================================
// LEAN ANGLE CALCULATION
// ============================================================================

float calculateLeanAngle(uint16_t leftDist, uint16_t rightDist) {
  // Apply calibration offsets
  float leftCorrected = leftDist + config.leftSensorOffset;
  float rightCorrected = rightDist + config.rightSensorOffset;
  
  // Calculate lean angle using trigonometry
  // Positive angle = leaning left
  // Negative angle = leaning right
  float distDiff = rightCorrected - leftCorrected;
  float angle = atan2(distDiff, config.sensorSpacing) * (180.0 / PI);
  
  return angle;
}

// ============================================================================
// LIGHT CONTROL
// ============================================================================

void updateLights(float leanAngle) {
  float onThreshold = config.leanThreshold;
  float offThreshold = config.leanThreshold - config.hysteresis;
  
  // Leaning left (positive angle)
  if (leanAngle > onThreshold) {
    if (!sensorData.leftLightOn) {
      setLights(true, false);
    }
  } else if (leanAngle < offThreshold) {
    if (sensorData.leftLightOn) {
      setLights(false, false);
    }
  }
  
  // Leaning right (negative angle)
  if (leanAngle < -onThreshold) {
    if (!sensorData.rightLightOn) {
      setLights(false, true);
    }
  } else if (leanAngle > -offThreshold) {
    if (sensorData.rightLightOn) {
      setLights(false, false);
    }
  }
}

void setLights(bool leftOn, bool rightOn) {
  sensorData.leftLightOn = leftOn;
  sensorData.rightLightOn = rightOn;
  
  digitalWrite(LEFT_LIGHT_PIN, leftOn ? HIGH : LOW);
  digitalWrite(RIGHT_LIGHT_PIN, rightOn ? HIGH : LOW);
}

// ============================================================================
// SENSOR READING
// ============================================================================

void readSensors() {
  // Read left sensor
  tcaSelect(LEFT_SENSOR_CH);
  sensorData.leftDistance = readDistance();
  sensorData.leftValid = (sensorData.leftDistance >= config.minDistance && 
                          sensorData.leftDistance <= config.maxDistance);
  
  // Read right sensor
  tcaSelect(RIGHT_SENSOR_CH);
  sensorData.rightDistance = readDistance();
  sensorData.rightValid = (sensorData.rightDistance >= config.minDistance && 
                           sensorData.rightDistance <= config.maxDistance);
  
  tcaDisableAll();
  
  // Update state
  if (sensorData.leftValid && sensorData.rightValid) {
    sensorData.leanAngle = calculateLeanAngle(sensorData.leftDistance, sensorData.rightDistance);
    updateLights(sensorData.leanAngle);
  } else {
    // Sensor error - turn off lights for safety
    setLights(false, false);
    sensorData.errorCount++;
  }
  
  sensorData.lastUpdate = millis();
}

// ============================================================================
// WIFI SETUP - FIXED AP IP!
// ============================================================================

void setupWiFi() {
  if (config.useAPMode || strlen(config.wifiSSID) == 0) {
    // Access Point mode - CHANGED IP TO 192.168.5.1
    Serial.println("Starting Access Point mode...");
    WiFi.mode(WIFI_AP);
    
    // Configure AP with custom IP (avoids conflict with smart rollers)
    IPAddress local_IP(192, 168, 5, 1);
    IPAddress gateway(192, 168, 5, 1);
    IPAddress subnet(255, 255, 255, 0);
    
    WiFi.softAPConfig(local_IP, gateway, subnet);
    WiFi.softAP(config.deviceName, config.apPassword);
    
    IPAddress IP = WiFi.softAPIP();
    Serial.println("====================================");
    Serial.print("AP IP address: ");
    Serial.println(IP);
    Serial.printf("AP SSID: %s\n", config.deviceName);
    Serial.printf("AP Password: %s\n", config.apPassword);
    Serial.println("====================================");
  } else {
    // Station mode - connect to existing WiFi
    Serial.printf("Connecting to WiFi: %s\n", config.wifiSSID);
    WiFi.mode(WIFI_STA);
    WiFi.begin(config.wifiSSID, config.wifiPassword);
    
    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 20) {
      delay(500);
      Serial.print(".");
      attempts++;
    }
    
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("\nWiFi connected!");
      Serial.print("IP address: ");
      Serial.println(WiFi.localIP());
    } else {
      Serial.println("\nFailed to connect. Starting AP mode...");
      config.useAPMode = true;
      
      IPAddress local_IP(192, 168, 5, 1);
      IPAddress gateway(192, 168, 5, 1);
      IPAddress subnet(255, 255, 255, 0);
      
      WiFi.mode(WIFI_AP);
      WiFi.softAPConfig(local_IP, gateway, subnet);
      WiFi.softAP(config.deviceName, config.apPassword);
      Serial.print("AP IP: ");
      Serial.println(WiFi.softAPIP());
    }
  }
  
  // Start mDNS
  if (MDNS.begin(config.deviceName)) {
    Serial.printf("mDNS responder started: http://%s.local\n", config.deviceName);
  }
}

// ============================================================================
// WEB SERVER HANDLERS (keeping the same from previous version)
// ============================================================================

void handleRoot() {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>" + String(config.deviceName) + "</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; margin: 20px; background: #f0f0f0; }";
  html += "h1 { color: #333; }";
  html += ".container { max-width: 800px; margin: 0 auto; background: white; padding: 20px; border-radius: 10px; box-shadow: 0 2px 10px rgba(0,0,0,0.1); }";
  html += ".status { display: grid; grid-template-columns: repeat(auto-fit, minmax(200px, 1fr)); gap: 15px; margin: 20px 0; }";
  html += ".card { background: #f8f8f8; padding: 15px; border-radius: 8px; border-left: 4px solid #4CAF50; }";
  html += ".card h3 { margin: 0 0 10px 0; color: #666; font-size: 14px; }";
  html += ".card .value { font-size: 24px; font-weight: bold; color: #333; }";
  html += ".card .unit { font-size: 14px; color: #999; }";
  html += ".light-on { border-left-color: #FFC107; background: #FFF8E1; }";
  html += ".light-off { border-left-color: #9E9E9E; }";
  html += ".error { border-left-color: #f44336; background: #ffebee; }";
  html += "button { background: #4CAF50; color: white; border: none; padding: 10px 20px; border-radius: 5px; cursor: pointer; margin: 5px; }";
  html += "button:hover { background: #45a049; }";
  html += ".nav { margin: 20px 0; }";
  html += ".nav a { text-decoration: none; color: #4CAF50; margin-right: 20px; font-weight: bold; }";
  html += ".info-box { background: #e3f2fd; padding: 15px; border-radius: 5px; margin: 20px 0; }";
  html += "</style>";
  html += "<script>";
  html += "setInterval(function() {";
  html += "  fetch('/api/status').then(r => r.json()).then(data => {";
  html += "    document.getElementById('leftDist').innerText = data.leftDistance;";
  html += "    document.getElementById('rightDist').innerText = data.rightDistance;";
  html += "    document.getElementById('leanAngle').innerText = data.leanAngle.toFixed(1);";
  html += "    document.getElementById('leftLight').innerText = data.leftLight ? 'ON' : 'OFF';";
  html += "    document.getElementById('rightLight').innerText = data.rightLight ? 'ON' : 'OFF';";
  html += "    document.getElementById('uptime').innerText = Math.floor(data.uptime / 1000);";
  html += "    document.getElementById('leftLight').parentElement.className = data.leftLight ? 'card light-on' : 'card light-off';";
  html += "    document.getElementById('rightLight').parentElement.className = data.rightLight ? 'card light-on' : 'card light-off';";
  html += "  });";
  html += "}, 500);";
  html += "</script>";
  html += "</head><body>";
  html += "<div class='container'>";
  html += "<h1>🏍️ " + String(config.deviceName) + "</h1>";
  
  html += "<div class='info-box'>";
  html += "<strong>🌐 Access Points:</strong><br>";
  html += "• Current IP: " + (config.useAPMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString()) + "<br>";
  html += "• mDNS: http://" + String(config.deviceName) + ".local";
  html += "</div>";
  
  html += "<div class='nav'>";
  html += "<a href='/'>Dashboard</a>";
  html += "<a href='/calibrate'>Calibration</a>";
  html += "<a href='/config'>Configuration</a>";
  html += "<a href='/update'>OTA Update</a>";
  html += "</div>";
  
  html += "<h2>System Status</h2>";
  html += "<div class='status'>";
  
  html += "<div class='card'>";
  html += "<h3>Left Sensor</h3>";
  html += "<div class='value' id='leftDist'>" + String(sensorData.leftDistance) + "</div>";
  html += "<div class='unit'>mm</div>";
  html += "</div>";
  
  html += "<div class='card'>";
  html += "<h3>Right Sensor</h3>";
  html += "<div class='value' id='rightDist'>" + String(sensorData.rightDistance) + "</div>";
  html += "<div class='unit'>mm</div>";
  html += "</div>";
  
  html += "<div class='card'>";
  html += "<h3>Lean Angle</h3>";
  html += "<div class='value' id='leanAngle'>" + String(sensorData.leanAngle, 1) + "</div>";
  html += "<div class='unit'>degrees</div>";
  html += "</div>";
  
  html += "<div class='card'>";
  html += "<h3>Left Light</h3>";
  html += "<div class='value' id='leftLight'>" + String(sensorData.leftLightOn ? "ON" : "OFF") + "</div>";
  html += "</div>";
  
  html += "<div class='card'>";
  html += "<h3>Right Light</h3>";
  html += "<div class='value' id='rightLight'>" + String(sensorData.rightLightOn ? "ON" : "OFF") + "</div>";
  html += "</div>";
  
  html += "<div class='card'>";
  html += "<h3>Uptime</h3>";
  html += "<div class='value' id='uptime'>" + String(millis() / 1000) + "</div>";
  html += "<div class='unit'>seconds</div>";
  html += "</div>";
  
  html += "</div>";
  
  html += "<h2>Configuration Summary</h2>";
  html += "<p><strong>Sensor Spacing:</strong> " + String(config.sensorSpacing, 0) + " mm</p>";
  html += "<p><strong>Lean Threshold:</strong> " + String(config.leanThreshold, 1) + "°</p>";
  html += "<p><strong>Hysteresis:</strong> " + String(config.hysteresis, 1) + "°</p>";
  html += "<p><strong>Errors:</strong> " + String(sensorData.errorCount) + "</p>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

// [TRUNCATED FOR LENGTH - Use same handlers from previous version]
// handleCalibrate(), handleConfig(), handleAPIStatus(), etc.
// These remain exactly the same

void handleAPIStatus() {
  String json = "{";
  json += "\"leftDistance\":" + String(sensorData.leftDistance) + ",";
  json += "\"rightDistance\":" + String(sensorData.rightDistance) + ",";
  json += "\"leftValid\":" + String(sensorData.leftValid ? "true" : "false") + ",";
  json += "\"rightValid\":" + String(sensorData.rightValid ? "true" : "false") + ",";
  json += "\"leanAngle\":" + String(sensorData.leanAngle, 2) + ",";
  json += "\"leftLight\":" + String(sensorData.leftLightOn ? "true" : "false") + ",";
  json += "\"rightLight\":" + String(sensorData.rightLightOn ? "true" : "false") + ",";
  json += "\"uptime\":" + String(millis()) + ",";
  json += "\"errors\":" + String(sensorData.errorCount);
  json += "}";
  
  server.send(200, "application/json", json);
}

void handleCalibrate() {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Calibration - " + String(config.deviceName) + "</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; margin: 20px; background: #f0f0f0; }";
  html += ".container { max-width: 800px; margin: 0 auto; background: white; padding: 20px; border-radius: 10px; }";
  html += "h1, h2 { color: #333; }";
  html += "form { margin: 20px 0; }";
  html += "label { display: block; margin: 15px 0 5px 0; font-weight: bold; }";
  html += "input { width: 100%; padding: 8px; border: 1px solid #ddd; border-radius: 4px; box-sizing: border-box; }";
  html += "button { background: #4CAF50; color: white; border: none; padding: 12px 24px; border-radius: 5px; cursor: pointer; margin: 10px 5px 0 0; }";
  html += "button:hover { background: #45a049; }";
  html += ".nav { margin: 20px 0; }";
  html += ".nav a { text-decoration: none; color: #4CAF50; margin-right: 20px; }";
  html += ".help { background: #e3f2fd; padding: 10px; border-radius: 5px; margin: 10px 0; font-size: 14px; }";
  html += "</style>";
  html += "</head><body>";
  html += "<div class='container'>";
  html += "<h1>🔧 Calibration</h1>";
  
  html += "<div class='nav'>";
  html += "<a href='/'>← Back to Dashboard</a>";
  html += "</div>";
  
  html += "<h2>Sensor Settings</h2>";
  html += "<form action='/api/calibrate' method='POST'>";
  
  html += "<label>Sensor Spacing (mm):</label>";
  html += "<input type='number' name='spacing' step='1' value='" + String(config.sensorSpacing, 0) + "'>";
  html += "<div class='help'>Measure the distance between sensor centers in millimeters</div>";
  
  html += "<label>Lean Angle Threshold (degrees):</label>";
  html += "<input type='number' name='threshold' step='0.1' value='" + String(config.leanThreshold, 1) + "'>";
  html += "<div class='help'>Lights turn ON when lean angle exceeds this value</div>";
  
  html += "<label>Hysteresis (degrees):</label>";
  html += "<input type='number' name='hysteresis' step='0.1' value='" + String(config.hysteresis, 1) + "'>";
  html += "<div class='help'>Prevents flickering. Lights turn OFF at (threshold - hysteresis)</div>";
  
  html += "<h2>Sensor Calibration Offsets</h2>";
  
  html += "<label>Left Sensor Offset (mm):</label>";
  html += "<input type='number' name='leftOffset' step='0.1' value='" + String(config.leftSensorOffset, 1) + "'>";
  html += "<div class='help'>Positive = increase reading, Negative = decrease reading</div>";
  
  html += "<label>Right Sensor Offset (mm):</label>";
  html += "<input type='number' name='rightOffset' step='0.1' value='" + String(config.rightSensorOffset, 1) + "'>";
  html += "<div class='help'>Adjust if sensors read differently at same distance</div>";
  
  html += "<h2>Advanced Settings</h2>";
  
  html += "<label>Sample Interval (ms):</label>";
  html += "<input type='number' name='sampleInterval' step='10' value='" + String(config.sampleInterval) + "'>";
  html += "<div class='help'>Time between sensor readings (faster = more responsive)</div>";
  
  html += "<button type='submit'>Save Calibration</button>";
  html += "</form>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleConfig() {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Configuration - " + String(config.deviceName) + "</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; margin: 20px; background: #f0f0f0; }";
  html += ".container { max-width: 800px; margin: 0 auto; background: white; padding: 20px; border-radius: 10px; }";
  html += "h1, h2 { color: #333; }";
  html += "form { margin: 20px 0; }";
  html += "label { display: block; margin: 15px 0 5px 0; font-weight: bold; }";
  html += "input { width: 100%; padding: 8px; border: 1px solid #ddd; border-radius: 4px; box-sizing: border-box; }";
  html += "button { background: #4CAF50; color: white; border: none; padding: 12px 24px; border-radius: 5px; cursor: pointer; margin: 10px 5px 0 0; }";
  html += "button:hover { background: #45a049; }";
  html += ".danger { background: #f44336; }";
  html += ".danger:hover { background: #da190b; }";
  html += ".nav { margin: 20px 0; }";
  html += ".nav a { text-decoration: none; color: #4CAF50; margin-right: 20px; }";
  html += ".help { background: #e3f2fd; padding: 10px; border-radius: 5px; margin: 10px 0; font-size: 14px; }";
  html += "</style>";
  html += "</head><body>";
  html += "<div class='container'>";
  html += "<h1>⚙️ System Configuration</h1>";
  
  html += "<div class='nav'>";
  html += "<a href='/'>← Back to Dashboard</a>";
  html += "</div>";
  
  html += "<h2>Device Settings</h2>";
  html += "<form action='/api/config' method='POST'>";
  
  html += "<label>Device Name:</label>";
  html += "<input type='text' name='deviceName' value='" + String(config.deviceName) + "' maxlength='31'>";
  html += "<div class='help'>Used for AP SSID and mDNS hostname</div>";
  
  html += "<h2>WiFi Configuration</h2>";
  
  html += "<label>WiFi SSID (leave empty for AP mode):</label>";
  html += "<input type='text' name='wifiSSID' value='" + String(config.wifiSSID) + "' maxlength='63'>";
  
  html += "<label>WiFi Password:</label>";
  html += "<input type='password' name='wifiPassword' value='" + String(config.wifiPassword) + "' maxlength='63'>";
  html += "<div class='help'>Leave both empty to run in Access Point mode</div>";
  
  html += "<label>AP Mode Password:</label>";
  html += "<input type='password' name='apPassword' value='" + String(config.apPassword) + "' maxlength='63'>";
  html += "<div class='help'>Password for Access Point mode (min 8 characters)</div>";
  
  html += "<button type='submit'>Save Configuration</button>";
  html += "<button type='button' class='danger' onclick=\"if(confirm('Reset all settings to defaults?')) window.location='/api/reset';\">Reset to Defaults</button>";
  html += "</form>";
  
  html += "<p style='margin-top: 30px; padding: 15px; background: #fff3cd; border-radius: 5px;'>";
  html += "<strong>Note:</strong> After saving WiFi settings, the device will restart. ";
  html += "If connecting to a WiFi network, find the new IP address from your router.";
  html += "</p>";
  
  html += "</div></body></html>";
  
  server.send(200, "text/html", html);
}

void handleUpdate() {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>OTA Update - " + String(config.deviceName) + "</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; margin: 20px; background: #f0f0f0; }";
  html += ".container { max-width: 800px; margin: 0 auto; background: white; padding: 20px; border-radius: 10px; }";
  html += "h1, h2 { color: #333; }";
  html += "button, input[type='file'] { padding: 10px; margin: 10px 0; }";
  html += "button { background: #007bff; color: white; border: none; border-radius: 5px; cursor: pointer; width: 100%; font-size: 16px; }";
  html += "button:hover { background: #0056b3; }";
  html += ".progress { width: 100%; height: 30px; background: #f0f0f0; border-radius: 5px; overflow: hidden; display: none; margin: 20px 0; }";
  html += ".progress-bar { height: 100%; background: #4CAF50; width: 0%; transition: width 0.3s; line-height: 30px; text-align: center; color: white; }";
  html += ".nav { margin: 20px 0; }";
  html += ".nav a { text-decoration: none; color: #4CAF50; }";
  html += ".warning { background: #fff3cd; padding: 15px; border-radius: 5px; margin: 15px 0; border-left: 4px solid #ffc107; }";
  html += "</style>";
  html += "</head><body>";
  html += "<div class='container'>";
  html += "<h1>🔄 OTA Firmware Update</h1>";
  
  html += "<div class='nav'>";
  html += "<a href='/'>← Back to Dashboard</a>";
  html += "</div>";
  
  html += "<h2>Web Upload</h2>";
  html += "<p>Select a .bin firmware file to upload:</p>";
  html += "<form id='uploadForm' enctype='multipart/form-data'>";
  html += "<input type='file' name='update' id='file' accept='.bin' style='width:100%; padding:10px; margin:10px 0;'>";
  html += "<button type='submit'>📤 Upload Firmware</button>";
  html += "</form>";
  
  html += "<div class='progress' id='progress'>";
  html += "<div class='progress-bar' id='progressBar'>0%</div>";
  html += "</div>";
  
  html += "<div id='status' style='margin:20px 0; padding:10px; border-radius:5px; display:none;'></div>";
  
  html += "<div class='warning'>";
  html += "<strong>⚠️ Important:</strong>";
  html += "<ul style='margin:10px 0;'>";
  html += "<li>Use the .bin file from Arduino IDE (Sketch → Export Compiled Binary)</li>";
  html += "<li>Do not disconnect power during upload</li>";
  html += "<li>Device will restart automatically after update</li>";
  html += "</ul>";
  html += "</div>";
  
  html += "<h2>Arduino IDE Method</h2>";
  html += "<p>Alternatively, use Arduino IDE:</p>";
  html += "<ol>";
  html += "<li>Go to Tools → Port → Network Ports</li>";
  html += "<li>Select: " + String(config.deviceName) + "</li>";
  html += "<li>Upload your sketch normally</li>";
  html += "</ol>";
  
  html += "</div>";
  
  html += "<script>";
  html += "document.getElementById('uploadForm').addEventListener('submit', function(e) {";
  html += "  e.preventDefault();";
  html += "  var fileInput = document.getElementById('file');";
  html += "  if (!fileInput.files.length) { alert('Please select a file'); return; }";
  html += "  var file = fileInput.files[0];";
  html += "  var formData = new FormData();";
  html += "  formData.append('update', file);";
  html += "  var xhr = new XMLHttpRequest();";
  html += "  xhr.upload.addEventListener('progress', function(e) {";
  html += "    if (e.lengthComputable) {";
  html += "      var percent = Math.round((e.loaded / e.total) * 100);";
  html += "      document.getElementById('progress').style.display = 'block';";
  html += "      document.getElementById('progressBar').style.width = percent + '%';";
  html += "      document.getElementById('progressBar').textContent = percent + '%';";
  html += "    }";
  html += "  });";
  html += "  xhr.addEventListener('load', function() {";
  html += "    var status = document.getElementById('status');";
  html += "    if (xhr.status === 200) {";
  html += "      status.style.display = 'block';";
  html += "      status.style.background = '#d4edda';";
  html += "      status.style.color = '#155724';";
  html += "      status.innerHTML = '<strong>✓ Update Successful!</strong><br>Device is restarting...<br>Reconnect in 10 seconds.';";
  html += "      setTimeout(function() { window.location.href = '/'; }, 10000);";
  html += "    } else {";
  html += "      status.style.display = 'block';";
  html += "      status.style.background = '#f8d7da';";
  html += "      status.style.color = '#721c24';";
  html += "      status.innerHTML = '<strong>✗ Update Failed</strong><br>' + xhr.responseText;";
  html += "    }";
  html += "  });";
  html += "  xhr.addEventListener('error', function() {";
  html += "    var status = document.getElementById('status');";
  html += "    status.style.display = 'block';";
  html += "    status.style.background = '#f8d7da';";
  html += "    status.innerHTML = '<strong>✗ Upload Error</strong>';";
  html += "  });";
  html += "  xhr.open('POST', '/updateUpload', true);";
  html += "  xhr.send(formData);";
  html += "});";
  html += "</script>";
  html += "</body></html>";
  
  server.send(200, "text/html", html);
}

void handleAPICalibrate() {
  if (server.method() == HTTP_POST) {
    if (server.hasArg("spacing")) {
      config.sensorSpacing = server.arg("spacing").toFloat();
    }
    if (server.hasArg("threshold")) {
      config.leanThreshold = server.arg("threshold").toFloat();
    }
    if (server.hasArg("hysteresis")) {
      config.hysteresis = server.arg("hysteresis").toFloat();
    }
    if (server.hasArg("leftOffset")) {
      config.leftSensorOffset = server.arg("leftOffset").toFloat();
    }
    if (server.hasArg("rightOffset")) {
      config.rightSensorOffset = server.arg("rightOffset").toFloat();
    }
    if (server.hasArg("sampleInterval")) {
      config.sampleInterval = server.arg("sampleInterval").toInt();
    }
    
    saveConfig();
    
    server.sendHeader("Location", "/calibrate");
    server.send(303);
  } else {
    server.send(405, "text/plain", "Method Not Allowed");
  }
}

void handleAPIConfig() {
  if (server.method() == HTTP_POST) {
    bool needsRestart = false;
    
    if (server.hasArg("deviceName")) {
      strncpy(config.deviceName, server.arg("deviceName").c_str(), sizeof(config.deviceName) - 1);
      needsRestart = true;
    }
    if (server.hasArg("wifiSSID")) {
      strncpy(config.wifiSSID, server.arg("wifiSSID").c_str(), sizeof(config.wifiSSID) - 1);
      needsRestart = true;
    }
    if (server.hasArg("wifiPassword")) {
      strncpy(config.wifiPassword, server.arg("wifiPassword").c_str(), sizeof(config.wifiPassword) - 1);
      needsRestart = true;
    }
    if (server.hasArg("apPassword")) {
      strncpy(config.apPassword, server.arg("apPassword").c_str(), sizeof(config.apPassword) - 1);
    }
    
    config.useAPMode = (strlen(config.wifiSSID) == 0);
    
    saveConfig();
    
    if (needsRestart) {
      server.send(200, "text/html", 
        "<html><body><h1>Configuration Saved!</h1><p>Device restarting in 3 seconds...</p>"
        "<script>setTimeout(function() { window.location='/'; }, 5000);</script></body></html>");
      delay(1000);
      ESP.restart();
    } else {
      server.sendHeader("Location", "/config");
      server.send(303);
    }
  } else {
    server.send(405, "text/plain", "Method Not Allowed");
  }
}

void handleAPIReset() {
  resetConfig();
  server.send(200, "text/html",
    "<html><body><h1>Reset Complete!</h1><p>Device restarting in 3 seconds...</p>"
    "<script>setTimeout(function() { window.location='/'; }, 5000);</script></body></html>");
  delay(1000);
  ESP.restart();
}

// ============================================================================
// WEB-BASED OTA UPLOAD HANDLERS
// ============================================================================

void handleUpdateUpload() {
  HTTPUpload& upload = server.upload();
  
  if (upload.status == UPLOAD_FILE_START) {
    Serial.printf("[OTA] Upload Start: %s\n", upload.filename.c_str());
    
    // Turn off lights during update
    setLights(false, false);
    
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      Update.printError(Serial);
    }
  }
  else if (upload.status == UPLOAD_FILE_WRITE) {
    if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
      Update.printError(Serial);
    }
  }
  else if (upload.status == UPLOAD_FILE_END) {
    if (Update.end(true)) {
      Serial.printf("[OTA] Upload Success: %u bytes\n", upload.totalSize);
    } else {
      Update.printError(Serial);
    }
  }
}

void handleUpdateComplete() {
  if (Update.hasError()) {
    server.send(500, "text/plain", "Update failed: " + String(Update.errorString()));
  } else {
    server.send(200, "text/html",
      "<html><body><h1>Update Successful!</h1>"
      "<p>Device is restarting...</p>"
      "<script>setTimeout(function() { window.location='/'; }, 10000);</script>"
      "</body></html>");
    delay(1000);
    ESP.restart();
  }
}

// ============================================================================
// OTA UPDATE SETUP
// ============================================================================

void setupOTA() {
  ArduinoOTA.setHostname(config.deviceName);
  
  ArduinoOTA.onStart([]() {
    String type = (ArduinoOTA.getCommand() == U_FLASH) ? "sketch" : "filesystem";
    Serial.println("OTA Update Started: " + type);
    setLights(false, false);
  });
  
  ArduinoOTA.onEnd([]() {
    Serial.println("\nOTA Update Complete!");
  });
  
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("Progress: %u%%\r", (progress / (total / 100)));
  });
  
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA Error[%u]: ", error);
    if (error == OTA_AUTH_ERROR) Serial.println("Auth Failed");
    else if (error == OTA_BEGIN_ERROR) Serial.println("Begin Failed");
    else if (error == OTA_CONNECT_ERROR) Serial.println("Connect Failed");
    else if (error == OTA_RECEIVE_ERROR) Serial.println("Receive Failed");
    else if (error == OTA_END_ERROR) Serial.println("End Failed");
  });
  
  ArduinoOTA.begin();
  Serial.println("OTA Update Ready");
}

// ============================================================================
// WEB SERVER SETUP
// ============================================================================

void setupWebServer() {
  server.on("/", handleRoot);
  server.on("/calibrate", handleCalibrate);
  server.on("/config", handleConfig);
  server.on("/update", HTTP_GET, handleUpdate);
  server.on("/updateUpload", HTTP_POST, handleUpdateComplete, handleUpdateUpload);
  server.on("/api/status", handleAPIStatus);
  server.on("/api/calibrate", handleAPICalibrate);
  server.on("/api/config", handleAPIConfig);
  server.on("/api/reset", handleAPIReset);
  
  server.begin();
  Serial.println("Web server started");
}

// ============================================================================
// ARDUINO SETUP
// ============================================================================

void setup() {
  Serial.begin(115200);
  delay(1000);
  
  Serial.println("\n\n========================================");
  Serial.println("Motorcycle Cornering Lights System");
  Serial.println("Xiao ESP32-C6 + DFRobot SEN0590");
  Serial.println("AP IP: 192.168.5.1 (NO CONFLICT!)");
  Serial.println("========================================\n");
  
  // Initialize pins
  pinMode(LEFT_LIGHT_PIN, OUTPUT);
  pinMode(RIGHT_LIGHT_PIN, OUTPUT);
  digitalWrite(LEFT_LIGHT_PIN, LOW);
  digitalWrite(RIGHT_LIGHT_PIN, LOW);
  
  // Load configuration
  loadConfig();
  
  // Initialize I2C
  Wire.begin(I2C_SDA, I2C_SCL);
  Serial.println("I2C initialized");
  
  // Initialize sensors
  systemInitialized = initializeSensors();
  if (!systemInitialized) {
    Serial.println("CRITICAL ERROR: Sensor initialization failed!");
    Serial.println("System will continue but lights will not activate.");
  }
  
  // Setup WiFi
  setupWiFi();
  
  // Setup web server
  setupWebServer();
  
  // Setup OTA
  setupOTA();
  
  Serial.println("\n========================================");
  Serial.println("System Ready!");
  Serial.println("========================================");
  Serial.printf("Access: http://%s.local\n", config.deviceName);
  if (config.useAPMode) {
    Serial.printf("Or: http://%s\n", WiFi.softAPIP().toString().c_str());
  } else {
    Serial.printf("Or: http://%s\n", WiFi.localIP().toString().c_str());
  }
  Serial.println("========================================\n");
}

// ============================================================================
// ARDUINO MAIN LOOP
// ============================================================================

void loop() {
  ArduinoOTA.handle();
  server.handleClient();
  
  unsigned long currentTime = millis();
  if (systemInitialized && (currentTime - lastSampleTime >= config.sampleInterval)) {
    lastSampleTime = currentTime;
    readSensors();
  }
  
  sensorData.uptime = millis();
  delay(1);
}
