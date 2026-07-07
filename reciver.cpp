/*
================================================================================
TREKSAFE XR - BASE STATION CLIENT CORE (BUILT FROM WORKING DIAGNOSTIC)
================================================================================
*/

#include <SPI.h>
#include <LoRa.h>
#include <FS.h>
#include <SD.h>
#include <WiFi.h>
#include <HTTPClient.h>

// Your Exact Working LoRa Pins
#define SCK     18
#define MISO    19
#define MOSI    23
#define SS      5
#define RST     14
#define DIO0    2

// Shared SPI Peripheral Chip Select
#define SD_CS   4

// Physical Interface Buttons (Manual Evacuation Triggers)
#define BTN_T01 12
#define BTN_T02 25
#define BTN_T03 26

// Physical Interface Indicators (Active Emergency Trackers)
#define LED_T01 27
#define LED_T02 32
#define LED_T03 33

// External Network Credentials
const char* ssid = "your_wifi_ssid";                 // <-- Replace with your Wi-Fi Name
const char* password = "your_wifi_password";         // <-- Replace with your Wi-Fi Password
const char* serverEndpoint = "http://YOUR_NODE_SERVER_IP:3000/ingest"; // <-- Replace with the computer running server.js

File logFile;

// Remote System Alert States Trackers
bool t01_AlertState = false;
bool t02_AlertState = false;
bool t03_AlertState = false;

bool lastBtn1 = HIGH, lastBtn2 = HIGH, lastBtn3 = HIGH;

// Forward Declarations
void logToSD(String data);
void broadcastAlert(String id, bool state);
void forwardToWebsite(String payload);

void setup() {
  Serial.begin(115200);
  while (!Serial);

  Serial.println("=== LoRa Receiver & Command Base Station Initialization ===");

  // Pin Configurations
  pinMode(BTN_T01, INPUT_PULLUP);
  pinMode(BTN_T02, INPUT_PULLUP);
  pinMode(BTN_T03, INPUT_PULLUP);
  pinMode(LED_T01, OUTPUT);
  pinMode(LED_T02, OUTPUT);
  pinMode(LED_T03, OUTPUT);
  
  digitalWrite(LED_T01, LOW);
  digitalWrite(LED_T02, LOW);
  digitalWrite(LED_T03, LOW);

  // Clear SPI Bus Pins before configuration to avoid signal collision
  pinMode(SS, OUTPUT);
  pinMode(SD_CS, OUTPUT);
  digitalWrite(SS, HIGH);
  digitalWrite(SD_CS, HIGH);

  // Setup SPI pins explicitly exactly like your working code
  SPI.begin(SCK, MISO, MOSI, SS);
  LoRa.setPins(SS, RST, DIO0);

  // Initialize MicroSD Module sharing the SPI Bus
  if (!SD.begin(SD_CS)) {
    Serial.println("[WARN] MicroSD Mount Failure! System continuing without local logging...");
  } else {
    Serial.println("[OK] MicroSD Card Mounted Successfully.");
    logToSD("--- BASE STATION INITIALIZED LOGGER SESSION ---");
  }

  // Initialize LoRa at 433 MHz
  if (!LoRa.begin(433E6)) {
    Serial.println("Starting LoRa failed!");
    while (1);
  }
  Serial.println("LoRa Initialized successfully! Waiting for packets...");

  // Establish Wi-Fi Client Connection Link
  Serial.print("[WIFI] Connecting to network: ");
  Serial.println(ssid);
  WiFi.begin(ssid, password);
  
  unsigned long startAttemptTime = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 8000) {
    delay(500);
    Serial.print(".");
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[OK] Wi-Fi Connection Established.");
    Serial.print("[WIFI] IP Assigned: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n[WARN] Wi-Fi Link Timed Out. Retrying in background loops...");
  }
}

void loop() {
  // 1. Try to parse packet using your exact working routine
  int packetSize = LoRa.parsePacket();
  if (packetSize) {
    Serial.print("Received packet '");

    String LoRaData = "";
    while (LoRa.available()) {
      LoRaData = LoRa.readString(); // Preserves your working buffer read mechanism
      Serial.print(LoRaData);
    }

    Serial.print("' with RSSI ");
    Serial.println(LoRa.packetRssi());

    // Local Storage Data Logging
    logToSD(LoRaData);

    // Forward Stream Payload data straight to your remote website URL
    forwardToWebsite(LoRaData);

    // Parse Emergency safety assertions to adjust local notification hardware LEDs
    if (LoRaData.indexOf("SOS=1") != -1 || LoRaData.indexOf("FALL=1") != -1) {
      if (LoRaData.indexOf("ID=T01") != -1) digitalWrite(LED_T01, HIGH);
      if (LoRaData.indexOf("ID=T02") != -1) digitalWrite(LED_T02, HIGH);
      if (LoRaData.indexOf("ID=T03") != -1) digitalWrite(LED_T03, HIGH);
    } else if (LoRaData.indexOf("SOS=0") != -1) {
      if (LoRaData.indexOf("ID=T01") != -1) digitalWrite(LED_T01, LOW);
      if (LoRaData.indexOf("ID=T02") != -1) digitalWrite(LED_T02, LOW);
      if (LoRaData.indexOf("ID=T03") != -1) digitalWrite(LED_T03, LOW);
    }
  }

  // 2. Scan Local Hardware Buttons for Manual Evacuation Triggers
  bool btn1 = digitalRead(BTN_T01);
  bool btn2 = digitalRead(BTN_T02);
  bool btn3 = digitalRead(BTN_T03);

  if (btn1 == LOW && lastBtn1 == HIGH) {
    t01_AlertState = !t01_AlertState;
    broadcastAlert("T01", t01_AlertState);
    delay(250); 
  }
  if (btn2 == LOW && lastBtn2 == HIGH) {
    t02_AlertState = !t02_AlertState;
    broadcastAlert("T02", t02_AlertState);
    delay(250);
  }
  if (btn3 == LOW && lastBtn3 == HIGH) {
    t03_AlertState = !t03_AlertState;
    broadcastAlert("T03", t03_AlertState);
    delay(250);
  }

  lastBtn1 = btn1;
  lastBtn2 = btn2;
  lastBtn3 = btn3;
}

// Write tracking operations straight to local storage
void logToSD(String data) {
  logFile = SD.open("/TrekSafe_Log.txt", FILE_APPEND);
  if (logFile) {
    logFile.println("[" + String(millis()) + "] " + data);
    logFile.close(); 
  }
}

// Forward data string packets directly to the Node dashboard server
void forwardToWebsite(String payload) {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.begin(serverEndpoint);
    
    // Sets text content-type parsing descriptor
    http.addHeader("Content-Type", "text/plain");
    
    int httpResponseCode = http.POST(payload);
    
    if (httpResponseCode > 0) {
      Serial.print("[HTTP Success] Payload forwarded. Code: ");
      Serial.println(httpResponseCode);
    } else {
      Serial.print("[HTTP Error] POST Delivery Fault. Code: ");
      Serial.println(httpResponseCode);
    }
    http.end();
  } else {
    Serial.println("[WIFI WARN] Network dropping packets. Wi-Fi status disconnected.");
  }
}

// Broadcast target alarm commands downstream to Trekker Nodes
void broadcastAlert(String id, bool state) {
  String commandPacket = "ID=" + id + ",ALERT=" + String(state ? 1 : 0);
  
  LoRa.beginPacket();
  LoRa.print(commandPacket);
  LoRa.endPacket(); 
  
  Serial.print("[BASE COMMAND] Transmitted downstream alert packet -> ");
  Serial.println(commandPacket);
  logToSD("BASE_CMD: " + commandPacket);
}