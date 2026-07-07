/*
================================================================================
TREKSAFE XR - PRODUCTION TREKKER NODE CODE (PIN-MATCHED & FIXED)
================================================================================
*/

#include <SPI.h>
#include <LoRa.h>
#include <Wire.h>
#include <TinyGPS++.h>
#include <Adafruit_BMP085.h>
#include "esp_sleep.h"
#include "driver/adc.h"

// Your Exact Working LoRa Pins
#define SCK           18
#define MISO          19
#define MOSI          23
#define SS            5
#define RST           14
#define DIO0          2

// Re-routed Peripherals to Avoid Collision on Pin 2
#define STATUS_LED    15   // Re-routed to GPIO 15 to keep DIO0 completely free
#define ALERT_LED     13   
#define BUZZER_PIN    25   
#define SOS_BUTTON    12   
#define GPS_RX        16
#define GPS_TX        17
#define BATTERY_ADC   ADC1_CHANNEL_7 // GPIO 35

#define MPU6050_ADDR  0x68

// Configuration Constants
const String DEVICE_ID = "T01"; 
const unsigned long TELEMETRY_INTERVAL = 10000; 

// Instances
TinyGPSPlus gps;
HardwareSerial gpsSerial(2);
Adafruit_BMP085 bmp;

// Runtime States
bool bmpReady = false;
bool mpuReady = false;

double lastValidLat = 0.0;
double lastValidLon = 0.0;
float altitude = 0.0;
float temperature = 0.0;
int batteryPercent = 100;

bool sosActive = false;
bool fallActive = false;
bool baseAlertActive = false;

// Non-blocking Timing Registers
unsigned long lastTelemetryTime = 0;
unsigned long lastMpuReadTime = 0;
unsigned long lastBuzzerTime = 0;
unsigned long lastLedTime = 0;
unsigned long statusLedOffTime = 0;
bool statusLedOn = false;

// SOS Button State Machine Variables
bool lastButtonState = HIGH;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 50;
unsigned long buttonPressTime = 0;
unsigned long buttonReleaseTime = 0;
bool isPressing = false;
int clickCount = 0;
const unsigned long doubleClickWindow = 400;

// Fall Detection State Machine
enum FallState { STATE_NORMAL, STATE_FREE_FALL, STATE_IMPACT, STATE_ROTATION, STATE_STILLNESS };
FallState currentFallState = STATE_NORMAL;
unsigned long fallStateTimestamp = 0;
unsigned long fallCooldownTimer = 0;

float stillRefX = 0, stillRefY = 0, stillRefZ = 0;

// Hardware Timed Audio-Visual Flags
bool buzzerToggle = false;
bool alertLedToggle = false;

// Forward Declarations
void readMPU6050Raw(int16_t &ax, int16_t &ay, int16_t &az, int16_t &gx, int16_t &gy, int16_t &gz);
void processFallDetection(unsigned long currentMillis);
void handleButtonLogic(unsigned long currentMillis);
void checkIncomingLoRa();
void sendPacket(String payload);
void updatePeripherals(unsigned long currentMillis);
int readBatteryPercentage();
void configureUltraLowPower();

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== TREKSAFE XR SYSTEM STARTUP ===");

  // Pin Configurations
  pinMode(STATUS_LED, OUTPUT);
  pinMode(ALERT_LED, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(SOS_BUTTON, INPUT_PULLUP);

  digitalWrite(STATUS_LED, LOW);
  digitalWrite(ALERT_LED, LOW);
  noTone(BUZZER_PIN);

  // Configure Battery Read ADC Channel
  adc1_config_width(ADC_WIDTH_BIT_12);
  adc1_config_channel_atten(BATTERY_ADC, ADC_ATTEN_DB_12);

  // Power Optimization Configuration
  configureUltraLowPower();

  // Initialize I2C Bus
  Wire.begin(21, 22);
  Wire.setTimeOut(20);

  // Initialize BMP180
  if (!bmp.begin()) {
    Serial.println("[ERROR] BMP180 Offline. Continuing initialization...");
    bmpReady = false;
  } else {
    Serial.println("[OK] BMP180 Online.");
    bmpReady = true;
  }

  // Initialize MPU6050 (Direct Register Writes)
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x6B); 
  Wire.write(0);    
  if (Wire.endTransmission() != 0) {
    Serial.println("[ERROR] MPU6050 Offline. Continuing initialization...");
    mpuReady = false;
  } else {
    Wire.beginTransmission(MPU6050_ADDR);
    Wire.write(0x1C); 
    Wire.write(0x10); 
    Wire.endTransmission();

    Wire.beginTransmission(MPU6050_ADDR);
    Wire.write(0x1B); 
    Wire.write(0x18); 
    Wire.endTransmission();

    Serial.println("[OK] MPU6050 Native Interfacing Ready.");
    mpuReady = true;
  }

  // Initialize GPS Serial
  gpsSerial.begin(9600, SERIAL_8N1, GPS_RX, GPS_TX);
  Serial.println("[OK] GPS Receiver Stream Hooked.");

  // Explicit SPI initialization using your working setup configuration
  SPI.begin(SCK, MISO, MOSI, SS);
  LoRa.setPins(SS, RST, DIO0);
  
  if (!LoRa.begin(433E6)) {
    Serial.println("[CRITICAL] LoRa Radio Core Failed!");
    while (1);
  }
  Serial.println("[OK] LoRa Transceiver Online at 433 MHz.");
  Serial.println("=== SYSTEM ONLINE - ENTERING RUNTIME ===");
}

void loop() {
  unsigned long currentMillis = millis();

  // 1. Parse Streamed GPS Data
  while (gpsSerial.available()) {
    gps.encode(gpsSerial.read());
  }
  if (gps.location.isValid() && gps.location.age() < 2000) {
    lastValidLat = gps.location.lat();
    lastValidLon = gps.location.lng();
  }

  // 2. Sample Environmental Sensors & Battery Status
  if (currentMillis - lastTelemetryTime >= TELEMETRY_INTERVAL - 500) {
    if (bmpReady) {
      temperature = bmp.readTemperature();
      altitude = bmp.readAltitude(101325);
    }
    batteryPercent = readBatteryPercentage();
  }

  // 3. Process Kinetic Logic Loop (MPU6050)
  if (mpuReady && (currentMillis - lastMpuReadTime >= 20)) {
    lastMpuReadTime = currentMillis;
    processFallDetection(currentMillis);
  }

  // 4. Input Processing & Downlink Monitoring
  handleButtonLogic(currentMillis);
  checkIncomingLoRa();

  // 5. Asynchronous Peripheral Control
  updatePeripherals(currentMillis);

  // 6. Non-Blocking Status LED Timer Loop
  if (statusLedOn && (currentMillis >= statusLedOffTime)) {
    digitalWrite(STATUS_LED, LOW);
    statusLedOn = false;
  }

  // 7. Standard Interval Telemetry Broadcast with Battery Data
  if (currentMillis - lastTelemetryTime >= TELEMETRY_INTERVAL) {
    lastTelemetryTime = currentMillis;

    String packet = "ID=" + DEVICE_ID +
                    ",LAT=" + String(lastValidLat, 6) +
                    ",LON=" + String(lastValidLon, 6) +
                    ",ALT=" + String(altitude, 1) +
                    ",TEMP=" + String(temperature, 1) +
                    ",SOS=" + String(sosActive ? 1 : 0) +
                    ",FALL=" + String(fallActive ? 1 : 0) +
                    ",BAT=" + String(batteryPercent);
    
    sendPacket(packet);

    // Dynamic light sleep execution window
    if (!sosActive && !baseAlertActive && (currentFallState == STATE_NORMAL)) {
      LoRa.sleep();

      esp_sleep_enable_timer_wakeup(8000 * 1000); 
      esp_sleep_enable_ext0_wakeup((gpio_num_t)SOS_BUTTON, 0); 
      
      Serial.flush();
      esp_light_sleep_start();
      
      // Post-Sleep Recovery Vector
      LoRa.idle(); 
      lastTelemetryTime = millis() - 8000; 
    }
  }
}

void configureUltraLowPower() {
  setCpuFrequencyMhz(80); 
}

void readMPU6050Raw(int16_t &ax, int16_t &ay, int16_t &az, int16_t &gx, int16_t &gy, int16_t &gz) {
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x3B); 
  Wire.endTransmission(false);
  Wire.requestFrom(MPU6050_ADDR, 14, true);

  ax = (Wire.read() << 8) | Wire.read();
  ay = (Wire.read() << 8) | Wire.read();
  az = (Wire.read() << 8) | Wire.read();
  int16_t tempRaw = (Wire.read() << 8) | Wire.read(); 
  gx = (Wire.read() << 8) | Wire.read();
  gy = (Wire.read() << 8) | Wire.read();
  gz = (Wire.read() << 8) | Wire.read();
}

int readBatteryPercentage() {
  int rawValue = adc1_get_raw(BATTERY_ADC);
  float voltage = (rawValue / 4095.0) * 3.3 * 2.0; 
  int percent = map(voltage * 100, 320, 420, 0, 100); 
  return constrain(percent, 0, 100);
}

void processFallDetection(unsigned long currentMillis) {
  if (fallActive && (currentMillis < fallCooldownTimer)) return;
  if (fallActive && (currentMillis >= fallCooldownTimer)) fallActive = false; 

  int16_t rawAx, rawAy, rawAz, rawGx, rawGy, rawGz;
  readMPU6050Raw(rawAx, rawAy, rawAz, rawGx, rawGy, rawGz);

  float ax = rawAx / 4096.0; 
  float ay = rawAy / 4096.0;
  float az = rawAz / 4096.0;
  float gx = rawGx / 16.4;   
  float gy = rawGy / 16.4;
  float gz = rawGz / 16.4;

  float accMag = sqrt(ax*ax + ay*ay + az*az);
  float gyroMag = sqrt(gx*gx + gy*gy + gz*gz);

  switch (currentFallState) {
    case STATE_NORMAL:
      if (accMag < 0.3) { 
        currentFallState = STATE_FREE_FALL;
        fallStateTimestamp = currentMillis;
      }
      break;

    case STATE_FREE_FALL:
      if (accMag > 2.8) { 
        currentFallState = STATE_IMPACT;
        fallStateTimestamp = currentMillis;
      } else if (currentMillis - fallStateTimestamp > 1000) {
        currentFallState = STATE_NORMAL; 
      }
      break;

    case STATE_IMPACT:
      if (gyroMag > 180.0) { 
        currentFallState = STATE_ROTATION;
        fallStateTimestamp = currentMillis;
        stillRefX = ax; stillRefY = ay; stillRefZ = az;
      } else if (currentMillis - fallStateTimestamp > 1500) {
        currentFallState = STATE_NORMAL;
      }
      break;

    case STATE_ROTATION:
      if (gyroMag > 35.0 || abs(sqrt(ax*ax + ay*ay + az*az) - sqrt(stillRefX*stillRefX + stillRefY*stillRefY + stillRefZ*stillRefZ)) > 0.25) {
        currentFallState = STATE_NORMAL;
      } else if (currentMillis - fallStateTimestamp >= 3000) {
        fallActive = true;
        fallCooldownTimer = currentMillis + 5000; 
        currentFallState = STATE_NORMAL;

        Serial.println("[CRITICAL ALERT] Fall Logic Verified!");
        sendPacket("ID=" + DEVICE_ID + ",FALL=1,BAT=" + String(readBatteryPercentage()));
        tone(BUZZER_PIN, 3000, 1000); 
      }
      break;
  }
}

void handleButtonLogic(unsigned long currentMillis) {
  int reading = digitalRead(SOS_BUTTON);
  static int lastStableState = HIGH;

  if (reading != lastButtonState) {
    lastDebounceTime = currentMillis;
  }

  if ((currentMillis - lastDebounceTime) > debounceDelay) {
    if (reading != lastStableState) {
      lastStableState = reading;

      if (lastStableState == LOW) { 
        buttonPressTime = currentMillis;
        isPressing = true;
      } else { 
        unsigned long pressDuration = currentMillis - buttonPressTime;
        isPressing = false;
        buttonReleaseTime = currentMillis;

        if (pressDuration >= 3000) {
          if (sosActive) {
            sosActive = false;
            Serial.println("[EVENT] SOS Manually Reset.");
            sendPacket("ID=" + DEVICE_ID + ",SOS=0,BAT=" + String(readBatteryPercentage()));
          }
          clickCount = 0; 
        } else {
          clickCount++;
        }
      }
    }
  }

  if (clickCount > 0 && !isPressing && (currentMillis - buttonReleaseTime > doubleClickWindow)) {
    if (clickCount >= 2) {
      if (baseAlertActive) {
        baseAlertActive = false;
        Serial.println("[EVENT] Base Alert Terminated via Local ACK.");
        sendPacket("ID=" + DEVICE_ID + ",ACK=1,BAT=" + String(readBatteryPercentage()));
      }
    } else if (clickCount == 1) {
      if (!sosActive) {
        sosActive = true;
        Serial.println("[EVENT] Emergency SOS Initialized!");
        sendPacket("ID=" + DEVICE_ID + ",SOS=1,BAT=" + String(readBatteryPercentage()));
      }
    }
    clickCount = 0;
  }
  lastButtonState = reading;
}

void checkIncomingLoRa() {
  int packetSize = LoRa.parsePacket();
  if (packetSize) {
    String incoming = "";
    while (LoRa.available()) {
      incoming += (char)LoRa.read();
    }

    if (incoming.indexOf("ID=" + DEVICE_ID) != -1) {
      if (incoming.indexOf("ALERT=1") != -1) {
        baseAlertActive = true;
        Serial.println("[ALERT] Remote Base Warning Directive Received!");
      } else if (incoming.indexOf("ALERT=0") != -1) {
        baseAlertActive = false;
        Serial.println("[ALERT] Remote Base Warning Cleared.");
      }
    }
  }
}

// Synchronous execution loop matched with working properties
void sendPacket(String payload) {
  LoRa.beginPacket();
  LoRa.print(payload);
  LoRa.endPacket(false); // Synchronous mode gives airtime execution clearance before sleep blocks

  digitalWrite(STATUS_LED, HIGH);
  statusLedOn = true;
  statusLedOffTime = millis() + 150; 
}

void updatePeripherals(unsigned long currentMillis) {
  if (baseAlertActive) {
    if (currentMillis - lastLedTime >= 100) {
      lastLedTime = currentMillis;
      alertLedToggle = !alertLedToggle;
      digitalWrite(ALERT_LED, alertLedToggle ? HIGH : LOW);
    }
  } else if (sosActive) {
    digitalWrite(ALERT_LED, HIGH);
  } else {
    digitalWrite(ALERT_LED, LOW);
  }

  if (baseAlertActive) {
    if (currentMillis - lastBuzzerTime >= 150) {
      lastBuzzerTime = currentMillis;
      buzzerToggle = !buzzerToggle;
      if (buzzerToggle) tone(BUZZER_PIN, 2400); else noTone(BUZZER_PIN);
    }
  } else if (sosActive) {
    unsigned long patternTime = currentMillis % 1000;
    if (patternTime < 200) {
      tone(BUZZER_PIN, 1500);
    } else {
      noTone(BUZZER_PIN);
    }
  } else {
    if (currentFallState != STATE_ROTATION) { 
      noTone(BUZZER_PIN);
    }
  }
}