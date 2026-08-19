#include <BLEDevice.h>
#include "WiFi.h"
#include <WebServer.h>
#include <ArduinoJson.h>
#include <Preferences.h>

WebServer server(80);
Preferences preferences;

// ============================================================
// BLE SCAN RESULTS
// ============================================================

struct ScannedDevice {
  String address;
  String name;
  int rssi;
};

std::vector<ScannedDevice> scannedDevices;
bool isScanning = false;
unsigned long scanStartTime = 0;
const unsigned long SCAN_TIMEOUT = 3000; // 3 second scan (reduced to minimize WiFi interference)

// ============================================================
// INPUTS
// ============================================================

#define LEFT_PIN D2
#define BRAKE_PIN  D3
#define RIGHT_PIN D4

// ============================================================
// IMAGE ASSIGNMENTS
// ============================================================

#define IMAGE_NORMAL 3
#define IMAGE_LEFT   4
#define IMAGE_RIGHT  5
#define IMAGE_BRAKE  6
#define IMAGE_BOTH   9

// Keep brake image displayed for 3 seconds after brake release
#define BRAKE_HOLD_MS 3000

// ============================================================
// NYAN BACKPACK BLE
// ============================================================

// UUIDs will be discovered during pairing
BLEUUID serviceUUID;
BLEUUID charUUID;

BLEAdvertisedDevice *backpack = nullptr;
BLEClient *client = nullptr;
BLERemoteCharacteristic *backpackChar = nullptr;

int currentImage = -1;

// Persistent storage
String savedDeviceAddress = "";
String savedServiceUUID = "";
String savedCharUUID = "";
bool autoConnectAttempted = false;
unsigned long lastErrorLogTime = 0;
const unsigned long ERROR_LOG_COOLDOWN = 5000; // Only log error every 5 seconds

// ============================================================
// BRAKE STATE
// ============================================================

bool previousBrake = false;
bool brakeHold = false;

unsigned long brakeReleasedAt = 0;


// ============================================================
// BASE IMAGE PACKET
//
// Packet format determined through independent analysis of
// Bluetooth communications between the NYAN application and
// legitimately obtained hardware.
//
// This implementation was independently written and does not
// contain manufacturer firmware or source code.
//
// Image 3 = 0x02
// Image 4 = 0x03
// Image 5 = 0x04
// Image 6 = 0x05
// Image 9 = 0x08
//
// Last two bytes are recalculated automatically as checksum.
// ============================================================

uint8_t imagePacket[] = {

  0xAA,0x55,0xFF,0xFF,
  0x46,0x00,
  0x0A,0x00,
  0xC1,0x02,
  0x36,0x3E,
  0x01,0x02,

  0x00,0x01,0x02,0x03,
  0x04,0x05,0x06,0x07,
  0x08,0x09,0x0A,0x0B,
  0x0C,0x0D,0x0E,0x0F,

  0x10,0x11,0x12,0x13,
  0x14,0x15,0x16,0x17,
  0x18,0x19,0x1A,0x1B,
  0x1C,0x1D,0x1E,0x1F,

  0x20,0x21,0x22,0x23,
  0x24,0x25,0x26,0x27,
  0x28,0x29,0x2A,0x2B,
  0x2C,0x2D,0x2E,0x2F,

  0x30,0x31,0x32,0x33,
  0x34,0x35,0x36,0x37,
  0x38,0x39,0x3A,0x3B,

  0x71,0x0B
};


// ============================================================
// BLE SCAN CALLBACK - For Backpack Discovery
// ============================================================

class BackpackScanCallbacks : public BLEAdvertisedDeviceCallbacks {

  void onResult(BLEAdvertisedDevice device) override {

    if (device.haveName() &&
        device.getName() == "<DEVICE NAME OF YOUR NYAN BACKPACK>") {

      Serial.println("Found backpack!");

      backpack =
        new BLEAdvertisedDevice(device);

      BLEDevice::getScan()->stop();
    }
  }
};


// ============================================================
// BLE SCAN CALLBACK - For Web UI Device Discovery
// ============================================================

class WebScanCallbacks : public BLEAdvertisedDeviceCallbacks {

  void onResult(BLEAdvertisedDevice device) override {

    if (device.haveName()) {
      
      ScannedDevice scannedDevice;
      scannedDevice.address = device.getAddress().toString().c_str();
      scannedDevice.name = device.getName().c_str();
      scannedDevice.rssi = device.getRSSI();
      
      // Check if already in list
      bool found = false;
      for (auto& dev : scannedDevices) {
        if (dev.address == scannedDevice.address) {
          dev.rssi = scannedDevice.rssi;
          found = true;
          break;
        }
      }
      
      if (!found) {
        scannedDevices.push_back(scannedDevice);
        Serial.print("Found BLE device: ");
        Serial.print(scannedDevice.name.c_str());
        Serial.print(" (");
        Serial.print(scannedDevice.address.c_str());
        Serial.println(")");
      }
    }
  }
};


class ScanCallbacks : public BLEAdvertisedDeviceCallbacks {

  void onResult(BLEAdvertisedDevice device) override {

    if (device.haveName() &&
        device.getName() == "<DEVICE NAME OF YOUR NYAN BACKPACK>") {

      Serial.println("Found backpack!");

      backpack =
        new BLEAdvertisedDevice(device);

      BLEDevice::getScan()->stop();
    }
  }
};


// ============================================================
// CONNECT TO BACKPACK
// ============================================================

bool connectToBackpack() {

  Serial.println();
  Serial.println("-----------------------------");
  Serial.println("Scanning for backpack...");

  backpack = nullptr;
  backpackChar = nullptr;

  BLEScan *scan = BLEDevice::getScan();

  scan->setAdvertisedDeviceCallbacks(
    new ScanCallbacks()
  );

  scan->setActiveScan(true);

  // Scan for 2 seconds (reduced to minimize WiFi interference)
  scan->start(2, false);

  if (!backpack) {

    Serial.println("Backpack not found.");

    return false;
  }


  // ----------------------------------------------------------
  // Create BLE client
  // ----------------------------------------------------------

  client = BLEDevice::createClient();

  Serial.println("Connecting...");


  if (!client->connect(backpack)) {

    Serial.println("Connection FAILED.");

    return false;
  }


  Serial.println("Connected!");


  // ----------------------------------------------------------
  // Find FFF0
  // ----------------------------------------------------------

  BLERemoteService *service =
    client->getService(serviceUUID);


  if (!service) {

    Serial.println(
      "FFF0 service not found."
    );

    client->disconnect();

    return false;
  }


  Serial.println("FFF0 found.");


  // ----------------------------------------------------------
  // Find FFF2
  // ----------------------------------------------------------

  backpackChar =
    service->getCharacteristic(charUUID);


  if (!backpackChar) {

    Serial.println(
      "FFF2 characteristic not found."
    );

    client->disconnect();

    return false;
  }


  Serial.println("FFF2 found.");
  Serial.println("Backpack READY!");

  return true;
}


// ============================================================
// NVS STORAGE FUNCTIONS
// ============================================================

void savePairedDevice(String address, String svcUUID, String chrUUID) {
  preferences.begin("nyan", false);
  preferences.putString("pairedAddr", address);
  preferences.putString("serviceUUID", svcUUID);
  preferences.putString("charUUID", chrUUID);
  preferences.end();
  savedDeviceAddress = address;
  savedServiceUUID = svcUUID;
  savedCharUUID = chrUUID;
  Serial.print("Saved paired device: ");
  Serial.println(address);
  Serial.print("  Service UUID: ");
  Serial.println(svcUUID);
  Serial.print("  Char UUID: ");
  Serial.println(chrUUID);
}

void loadPairedDevice() {
  preferences.begin("nyan", true);
  savedDeviceAddress = preferences.getString("pairedAddr", "");
  savedServiceUUID = preferences.getString("serviceUUID", "");
  savedCharUUID = preferences.getString("charUUID", "");
  preferences.end();
  
  if (savedServiceUUID.length() > 0) {
    serviceUUID = BLEUUID(savedServiceUUID.c_str());
  }
  if (savedCharUUID.length() > 0) {
    charUUID = BLEUUID(savedCharUUID.c_str());
  }
}

void forgetPairedDevice() {
  preferences.begin("nyan", false);
  preferences.remove("pairedAddr");
  preferences.remove("serviceUUID");
  preferences.remove("charUUID");
  preferences.end();
  savedDeviceAddress = "";
  savedServiceUUID = "";
  savedCharUUID = "";
  Serial.println("Forgot paired device");
}

bool connectToSavedDevice() {
  if (savedDeviceAddress.length() == 0 || savedServiceUUID.length() == 0 || savedCharUUID.length() == 0) {
    Serial.println("Cannot reconnect: Missing saved device info or UUIDs.");
    return false;
  }

  Serial.println();
  Serial.println("-----------------------------");
  Serial.print("Attempting to reconnect to saved device: ");
  Serial.println(savedDeviceAddress);

  BLEClient *tempClient = BLEDevice::createClient();
  BLEAddress bleAddr(savedDeviceAddress.c_str());

  if (tempClient->connect(bleAddr)) {
    Serial.println("Successfully reconnected!");

    client = tempClient;
    backpack = new BLEAdvertisedDevice();

    // Try to get the backpack service and characteristic using saved UUIDs
    BLERemoteService *service = client->getService(serviceUUID);
    if (service) {
      backpackChar = service->getCharacteristic(charUUID);
      if (backpackChar) {
        Serial.println("Backpack service and characteristic found!");
        Serial.println("Ready to send images!");
        return true;
      } else {
        Serial.println("Characteristic not found.");
      }
    } else {
      Serial.println("Service not found.");
    }
    tempClient->disconnect();
  } else {
    Serial.println("Failed to reconnect to saved device");
    tempClient->disconnect();
  }

  return false;
}


// ============================================================
// SEND IMAGE
// ============================================================

void showImage(int image) {

  // Make sure we're connected
  if (!backpackChar) {
    // Only log error once every 5 seconds to avoid spam
    unsigned long now = millis();
    if (now - lastErrorLogTime > ERROR_LOG_COOLDOWN) {
      Serial.println("Cannot send image - backpack unavailable.");
      lastErrorLogTime = now;
    }
    return;
  }


  // Don't resend same image
  if (image == currentImage)
    return;


  // ----------------------------------------------------------
  // Set image number
  //
  // Backpack uses zero-based image numbering.
  // ----------------------------------------------------------

  imagePacket[13] = image - 1;


  // ----------------------------------------------------------
  // Calculate checksum
  // ----------------------------------------------------------

  uint16_t checksum = 0;

  for (
    int i = 0;
    i < sizeof(imagePacket) - 2;
    i++
  ) {

    checksum += imagePacket[i];
  }


  // Checksum is little-endian

  imagePacket[
    sizeof(imagePacket) - 2
  ] = checksum & 0xFF;


  imagePacket[
    sizeof(imagePacket) - 1
  ] = checksum >> 8;


  // ----------------------------------------------------------
  // Send
  // ----------------------------------------------------------

  Serial.print("Displaying IMAGE ");
  Serial.println(image);


  backpackChar->writeValue(
    imagePacket,
    sizeof(imagePacket),
    false
  );


  currentImage = image;
}


// ============================================================
// WEB SERVER HANDLERS
// ============================================================

void handleRoot() {
  
  String html = R"~~~(
<!DOCTYPE html>
<html>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>ESP32 Controller for NYAN Gear Backpacks — Unofficial</title>
  <style>
    * {
      margin: 0;
      padding: 0;
      box-sizing: border-box;
    }
    
    body {
      font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, Oxygen, Ubuntu, Cantarell, sans-serif;
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      min-height: 100vh;
      display: flex;
      justify-content: center;
      align-items: center;
      padding: 20px;
    }
    
    .container {
      background: white;
      border-radius: 10px;
      box-shadow: 0 10px 40px rgba(0, 0, 0, 0.2);
      max-width: 500px;
      width: 100%;
      padding: 30px;
    }
    
    h1 {
      color: #333;
      margin-bottom: 10px;
      font-size: 28px;
    }
    
    .subtitle {
      color: #666;
      margin-bottom: 30px;
      font-size: 14px;
    }
    
    .controls {
      display: flex;
      gap: 10px;
      margin-bottom: 20px;
    }
    
    button {
      flex: 1;
      padding: 12px 20px;
      border: none;
      border-radius: 5px;
      font-size: 14px;
      font-weight: 600;
      cursor: pointer;
      transition: all 0.3s ease;
    }
    
    .btn-scan {
      background: #667eea;
      color: white;
    }
    
    .btn-scan:hover:not(:disabled) {
      background: #5568d3;
      transform: translateY(-2px);
      box-shadow: 0 5px 15px rgba(102, 126, 234, 0.4);
    }
    
    .btn-scan:disabled {
      background: #ccc;
      cursor: not-allowed;
      opacity: 0.6;
    }
    
    .btn-clear {
      background: #f5f5f5;
      color: #333;
      border: 1px solid #ddd;
    }
    
    .btn-clear:hover {
      background: #efefef;
    }
    
    .status {
      padding: 12px;
      border-radius: 5px;
      margin-bottom: 20px;
      font-size: 14px;
      display: none;
    }
    
    .status.show {
      display: block;
    }
    
    .status.scanning {
      background: #e3f2fd;
      color: #1976d2;
      border-left: 4px solid #1976d2;
    }
    
    .status.success {
      background: #e8f5e9;
      color: #388e3c;
      border-left: 4px solid #388e3c;
    }
    
    .status.error {
      background: #ffebee;
      color: #c62828;
      border-left: 4px solid #c62828;
    }
    
    .devices {
      margin-top: 20px;
    }
    
    .device-list {
      max-height: 400px;
      overflow-y: auto;
    }
    
    .device-item {
      padding: 15px;
      border: 1px solid #e0e0e0;
      border-radius: 5px;
      margin-bottom: 10px;
      cursor: pointer;
      transition: all 0.2s ease;
      background: #f9f9f9;
    }
    
    .device-item:hover {
      background: #f0f7ff;
      border-color: #667eea;
      box-shadow: 0 2px 8px rgba(102, 126, 234, 0.2);
    }
    
    .device-item.selected {
      background: #e3f2fd;
      border-color: #667eea;
      box-shadow: 0 2px 8px rgba(102, 126, 234, 0.3);
    }
    
    .device-name {
      font-weight: 600;
      color: #333;
      margin-bottom: 4px;
    }
    
    .device-address {
      font-size: 12px;
      color: #999;
      font-family: monospace;
      margin-bottom: 4px;
    }
    
    .device-rssi {
      font-size: 12px;
      color: #666;
    }
    
    .empty-state {
      text-align: center;
      padding: 40px 20px;
      color: #999;
    }
    
    .empty-state-icon {
      font-size: 40px;
      margin-bottom: 10px;
    }
    
    .btn-pair {
      width: 100%;
      padding: 12px 20px;
      background: #4caf50;
      color: white;
      border: none;
      border-radius: 5px;
      font-size: 14px;
      font-weight: 600;
      cursor: pointer;
      margin-top: 20px;
      transition: all 0.3s ease;
      display: none;
    }
    
    .btn-pair.show {
      display: block;
    }
    
    .btn-pair:hover {
      background: #45a049;
      transform: translateY(-2px);
      box-shadow: 0 5px 15px rgba(76, 175, 80, 0.4);
    }
    
    .btn-pair:disabled {
      background: #ccc;
      cursor: not-allowed;
      opacity: 0.6;
      transform: none;
    }
    
    .btn-forget {
      width: 100%;
      padding: 10px 20px;
      background: #f44336;
      color: white;
      border: none;
      border-radius: 5px;
      font-size: 12px;
      font-weight: 600;
      cursor: pointer;
      margin-top: 10px;
      transition: all 0.3s ease;
      display: none;
    }
    
    .btn-forget.show {
      display: block;
    }
    
    .btn-forget:hover {
      background: #da190b;
      transform: translateY(-2px);
      box-shadow: 0 5px 15px rgba(244, 67, 54, 0.4);
    }
  </style>
</head>
<body>
  <div class="container">
    <h1>🐱 Nyan Backpack</h1>
    <p class="subtitle">Bluetooth Device Pairing</p>
    
    <div class="controls">
      <button class="btn-scan" onclick="scanDevices()" id="scanBtn">Scan for Devices</button>
      <button class="btn-clear" onclick="clearDevices()">Clear</button>
    </div>
    
    <div class="status" id="status"></div>
    
    <div class="devices">
      <div class="device-list" id="deviceList">
        <div class="empty-state">
          <div class="empty-state-icon">📡</div>
          <p>Click "Scan for Devices" to find Bluetooth devices</p>
        </div>
      </div>
    </div>
    
    <button class="btn-pair" id="pairBtn" onclick="pairDevice()">Pair with Selected Device</button>
    <button class="btn-forget" id="forgetBtn" onclick="forgetDevice()">Forget Paired Device</button>
  </div>

  <script>
    let selectedDevice = null;
    
    async function scanDevices() {
      const btn = document.getElementById('scanBtn');
      const status = document.getElementById('status');
      
      btn.disabled = true;
      status.className = 'status show scanning';
      status.textContent = '🔍 Scanning for Bluetooth devices...';
      
      try {
        const response = await fetch('/api/scan');
        const data = await response.json();
        
        if (data.scanning) {
          status.textContent = '⏳ Scan in progress (' + data.progress + 's)...';
          setTimeout(getScanResults, 1000);
        } else {
          displayDevices(data.devices);
          status.className = 'status show success';
          status.textContent = '✓ Found ' + data.devices.length + ' device(s)';
          btn.disabled = false;
        }
      } catch (error) {
        status.className = 'status show error';
        status.textContent = '✗ Error scanning: ' + error.message;
        btn.disabled = false;
      }
    }
    
    async function getScanResults() {
      const btn = document.getElementById('scanBtn');
      const status = document.getElementById('status');
      
      try {
        const response = await fetch('/api/scan');
        const data = await response.json();
        
        if (data.scanning) {
          status.textContent = '⏳ Scan in progress (' + data.progress + 's)...';
          setTimeout(getScanResults, 1000);
        } else {
          displayDevices(data.devices);
          status.className = 'status show success';
          status.textContent = '✓ Found ' + data.devices.length + ' device(s)';
          btn.disabled = false;
        }
      } catch (error) {
        status.className = 'status show error';
        status.textContent = '✗ Error: ' + error.message;
        btn.disabled = false;
      }
    }
    
    function displayDevices(devices) {
      const deviceList = document.getElementById('deviceList');
      
      if (devices.length === 0) {
        deviceList.innerHTML = '<div class="empty-state"><div class="empty-state-icon">📭</div><p>No devices found</p></div>';
        return;
      }
      
      let html = '';
      for (let i = 0; i < devices.length; i++) {
        const device = devices[i];
        html += '<div class="device-item" onclick="selectDevice(\'' + device.address + '\', \'' + device.name + '\')"><div class="device-name">' + device.name + '</div><div class="device-address">' + device.address + '</div><div class="device-rssi">Signal: ' + device.rssi + ' dBm</div></div>';
      }
      deviceList.innerHTML = html;
    }
    
    function selectDevice(address, name) {
      selectedDevice = { address, name };
      
      const items = document.querySelectorAll('.device-item');
      for (let i = 0; i < items.length; i++) {
        items[i].classList.remove('selected');
      }
      
      event.currentTarget.classList.add('selected');
      document.getElementById('pairBtn').classList.add('show');
    }
    
    async function pairDevice() {
      if (!selectedDevice) return;
      
      const btn = document.getElementById('pairBtn');
      const status = document.getElementById('status');
      
      btn.disabled = true;
      status.className = 'status show scanning';
      status.textContent = '🔗 Pairing with ' + selectedDevice.name + '...';
      
      try {
        const response = await fetch('/api/pair', {
          method: 'POST',
          headers: {
            'Content-Type': 'application/json',
          },
          body: JSON.stringify({ address: selectedDevice.address })
        });
        
        const data = await response.json();
        
        if (data.success) {
          status.className = 'status show success';
          status.textContent = '✓ Successfully paired with ' + selectedDevice.name;
        } else {
          status.className = 'status show error';
          status.textContent = '✗ Pairing failed: ' + data.error;
        }
      } catch (error) {
        status.className = 'status show error';
        status.textContent = '✗ Error: ' + error.message;
      } finally {
        btn.disabled = false;
      }
    }
    
    function clearDevices() {
      selectedDevice = null;
      document.getElementById('deviceList').innerHTML = '<div class="empty-state"><div class="empty-state-icon">📡</div><p>Click "Scan for Devices" to find Bluetooth devices</p></div>';
      document.getElementById('pairBtn').classList.remove('show');
      document.getElementById('status').className = 'status';
    }
    
    async function forgetDevice() {
      if (confirm('Are you sure you want to forget the paired device?')) {
        try {
          const response = await fetch('/api/forget', { method: 'POST' });
          const data = await response.json();
          if (data.success) {
            const status = document.getElementById('status');
            status.className = 'status show success';
            status.textContent = '✓ Paired device forgotten';
            document.getElementById('forgetBtn').classList.remove('show');
            setTimeout(() => { location.reload(); }, 2000);
          }
        } catch (error) {
          alert('Error: ' + error.message);
        }
      }
    }
    
    window.addEventListener('load', async () => {
      try {
        const response = await fetch('/api/status');
        const data = await response.json();
        if (data.paired) {
          document.getElementById('forgetBtn').classList.add('show');
          const status = document.getElementById('status');
          status.className = 'status show success';
          status.textContent = '✓ Connected to ' + data.deviceName;
        }
      } catch (error) {
        console.log('Status check failed:', error);
      }
    });
  </script>
</body>
</html>
  )~~~";
  
  server.send(200, "text/html", html);
}

void handleScan() {
  
  // Check if scan is running
  if (isScanning) {
    
    unsigned long elapsed = millis() - scanStartTime;
    
    // Scan complete?
    if (elapsed >= SCAN_TIMEOUT) {
      
      isScanning = false;
      BLEDevice::getScan()->stop();
    }
  }
  
  // Start new scan if not already scanning
  if (!isScanning && scannedDevices.empty()) {
    
    scannedDevices.clear();
    isScanning = true;
    scanStartTime = millis();
    
    BLEScan *scan = BLEDevice::getScan();
    scan->setAdvertisedDeviceCallbacks(new WebScanCallbacks());
    scan->setActiveScan(true);
    scan->start(SCAN_TIMEOUT / 1000, false);
    
    Serial.println("Started BLE scan for web interface...");
  }
  
  // Always return devices found so far (with scanning status)
  StaticJsonDocument<2048> jsonDoc;
  jsonDoc["scanning"] = isScanning;
  
  if (isScanning) {
    unsigned long elapsed = millis() - scanStartTime;
    jsonDoc["progress"] = (int)(elapsed / 1000);
  }
  
  JsonArray devicesArray = jsonDoc.createNestedArray("devices");
  for (const auto& device : scannedDevices) {
    JsonObject deviceObj = devicesArray.createNestedObject();
    deviceObj["address"] = device.address;
    deviceObj["name"] = device.name;
    deviceObj["rssi"] = device.rssi;
  }
  
  String response;
  serializeJson(jsonDoc, response);
  
  server.send(200, "application/json", response);
}

void handleStatus() {
  StaticJsonDocument<256> jsonDoc;
  jsonDoc["paired"] = (backpackChar != nullptr);
  if (backpackChar != nullptr) {
    jsonDoc["deviceAddress"] = savedDeviceAddress;
    jsonDoc["deviceName"] = "Nyan Backpack";
  }
  
  String response;
  serializeJson(jsonDoc, response);
  server.send(200, "application/json", response);
}

void handleForget() {
  if (server.method() != HTTP_POST) {
    server.send(405, "application/json", "{\"success\":false,\"error\":\"Method not allowed\"}");
    return;
  }
  
  forgetPairedDevice();
  
  // Disconnect current connection
  if (client) {
    client->disconnect();
    client = nullptr;
  }
  backpackChar = nullptr;
  
  StaticJsonDocument<256> responseDoc;
  responseDoc["success"] = true;
  responseDoc["message"] = "Device forgotten";
  
  String response;
  serializeJson(responseDoc, response);
  server.send(200, "application/json", response);
}

void handlePair() {
  
  if (server.method() != HTTP_POST) {
    server.send(405, "application/json", "{\"success\":false,\"error\":\"Method not allowed\"}");
    return;
  }
  
  // Parse JSON body
  StaticJsonDocument<256> jsonDoc;
  DeserializationError error = deserializeJson(jsonDoc, server.arg("plain"));
  
  if (error) {
    server.send(400, "application/json", "{\"success\":false,\"error\":\"Invalid JSON\"}");
    return;
  }
  
  String address = jsonDoc["address"];
  
  if (address.length() == 0) {
    server.send(400, "application/json", "{\"success\":false,\"error\":\"Missing address\"}");
    return;
  }
  
  // Attempt to connect to device
  Serial.print("Attempting to pair with: ");
  Serial.println(address);
  
  BLEDevice::getScan()->stop();
  
  BLEClient *pairingClient = BLEDevice::createClient();
  BLEAddress bleAddr(address.c_str());
  
  if (pairingClient->connect(bleAddr)) {
    Serial.println("Successfully connected!");
    
    // Get services (returns a map with string keys, not uint16_t)
    std::map<std::string, BLERemoteService*> *services = pairingClient->getServices();
    Serial.print("Found ");
    Serial.print(services->size());
    Serial.println(" service(s)");
    
    // Store the connection globally for future use
    client = pairingClient;
    backpack = new BLEAdvertisedDevice();
    
    // Debug: List all services and characteristics
    Serial.println();
    Serial.println("=== Available Services & Characteristics ===");
    std::map<std::string, BLERemoteService*> *servicesMap = client->getServices();
    for (auto& kv : *servicesMap) {
      BLERemoteService *svc = kv.second;
      Serial.print("Service UUID: ");
      Serial.println(svc->getUUID().toString().c_str());
      
      std::map<std::string, BLERemoteCharacteristic*> *charsMap = svc->getCharacteristics();
      for (auto& kvChar : *charsMap) {
        BLERemoteCharacteristic *chr = kvChar.second;
        Serial.print("  Characteristic UUID: ");
        Serial.println(chr->getUUID().toString().c_str());
      }
    }
    Serial.println("==========================================");
    
    // Find and save the FFF0 service and FFF2 characteristic
    BLERemoteService *service = nullptr;
    BLERemoteCharacteristic *characteristic = nullptr;
    String foundServiceUUID = "";
    String foundCharUUID = "";
    
    for (auto& kv : *servicesMap) {
      BLERemoteService *svc = kv.second;
      String svcUUIDStr = svc->getUUID().toString().c_str();
      
      // Look for FFF0 service (case-insensitive)
      if (svcUUIDStr.indexOf("fff0") >= 0) {
        service = svc;
        foundServiceUUID = svcUUIDStr;
        Serial.println("Found FFF0 service!");
        
        // Look for FFF2 characteristic
        std::map<std::string, BLERemoteCharacteristic*> *charsMap = svc->getCharacteristics();
        for (auto& kvChar : *charsMap) {
          BLERemoteCharacteristic *chr = kvChar.second;
          String chrUUIDStr = chr->getUUID().toString().c_str();
          
          if (chrUUIDStr.indexOf("fff2") >= 0) {
            characteristic = chr;
            foundCharUUID = chrUUIDStr;
            Serial.println("Found FFF2 characteristic!");
            break;
          }
        }
        break;
      }
    }
    
    if (characteristic) {
      backpackChar = characteristic;
      serviceUUID = BLEUUID(foundServiceUUID.c_str());
      charUUID = BLEUUID(foundCharUUID.c_str());
      
      Serial.println("Backpack ready!");
      Serial.println("Ready to send images!");
      
      // Save device address and UUIDs persistently
      savePairedDevice(address, foundServiceUUID, foundCharUUID);
    } else {
      Serial.println("ERROR: Could not find FFF0 service or FFF2 characteristic.");
    }
    
    StaticJsonDocument<512> responseDoc;
    responseDoc["success"] = true;
    responseDoc["message"] = "Paired successfully with " + address;
    responseDoc["servicesCount"] = (int)services->size();
    
    String response;
    serializeJson(responseDoc, response);
    
    server.send(200, "application/json", response);
    return;
  } else {
    Serial.println("Failed to connect");
    
    pairingClient->disconnect();
    
    server.send(500, "application/json", "{\"success\":false,\"error\":\"Connection failed\"}");
    return;
  }
}

void handleNotFound() {
  server.send(404, "text/plain", "Not Found");
}


// ============================================================
// SETUP
// ============================================================

void setup() {
  Serial.begin(115200);

  delay(1500);

  Serial.println();
  Serial.println("=============================");
  Serial.println("ESP32 Controller for NYAN Gear Backpacks — Unofficial");
  Serial.println("=============================");

  // ----------------------------------------------------------
  // Setup WiFi (AP Mode)
  // ----------------------------------------------------------

  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP_AP", "123456789");
  
  delay(500);
  
  Serial.println("WiFi AP Mode Enabled");
  Serial.print("AP SSID: ESP_AP");
  Serial.print("  Password: 123456789");
  Serial.print("  IP: ");
  Serial.println(WiFi.softAPIP());

  // ----------------------------------------------------------
  // Setup Web Server
  // ----------------------------------------------------------

  server.on("/", handleRoot);
  server.on("/api/scan", handleScan);
  server.on("/api/pair", handlePair);
  server.on("/api/status", handleStatus);
  server.on("/api/forget", handleForget);
  server.onNotFound(handleNotFound);
  server.begin();

  Serial.println("Web server started");
  Serial.print("Connect to: http://");
  Serial.println(WiFi.softAPIP());


  // ----------------------------------------------------------
  // Configure inputs
  // ----------------------------------------------------------

  pinMode(
    BRAKE_PIN,
    INPUT_PULLUP
  );

  pinMode(
    LEFT_PIN,
    INPUT_PULLUP
  );

  pinMode(
    RIGHT_PIN,
    INPUT_PULLUP
  );


  // ----------------------------------------------------------
  // Start Bluetooth
  // ----------------------------------------------------------

  BLEDevice::init(
    "XIAO-NYAN"
  );

  Serial.println("Bluetooth initialized");
  
  // Load saved device and UUIDs
  loadPairedDevice();
  if (savedDeviceAddress.length() > 0) {
    Serial.print("Found saved device: ");
    Serial.println(savedDeviceAddress);
    Serial.print("  Service UUID: ");
    Serial.println(savedServiceUUID);
    Serial.print("  Char UUID: ");
    Serial.println(savedCharUUID);
    
    delay(500); // Give BLE stack time to initialize
    
    // Attempt to reconnect
    if (connectToSavedDevice()) {
      autoConnectAttempted = true;
      Serial.println("✓ Auto-reconnected to saved device!");
    } else {
      Serial.println("✗ Auto-reconnect failed. Use web portal to pair.");
    }
  }
  
  if (!autoConnectAttempted) {
    Serial.println("Use the web portal to scan and pair with devices");
  }
}


// ============================================================
// MAIN LOOP
// ============================================================

void loop() {

  // Handle web server requests (MUST be frequent!)
  server.handleClient();

  // Try to reconnect to saved device if connection is lost
  if (savedDeviceAddress.length() > 0 && !backpackChar && !isScanning) {
    static unsigned long lastReconnectAttempt = 0;
    unsigned long now = millis();
    
    // Attempt reconnect every 10 seconds
    if (now - lastReconnectAttempt > 10000) {
      Serial.println("Connection lost. Attempting to reconnect...");
      if (connectToSavedDevice()) {
        Serial.println("Successfully reconnected!");
      }
      lastReconnectAttempt = now;
    }
  }

  bool brake =
    digitalRead(BRAKE_PIN) == LOW;

  bool left =
    digitalRead(LEFT_PIN) == LOW;

  bool right =
    digitalRead(RIGHT_PIN) == LOW;


  // ==========================================================
  // BRAKE
  //
  // Brake always has highest priority.
  // ==========================================================

  if (brake) {

    brakeHold = false;

    showImage(
      IMAGE_BRAKE
    );
  }


  // ==========================================================
  // BRAKE NOT CURRENTLY PRESSED
  // ==========================================================

  else {

    // --------------------------------------------------------
    // Detect brake release
    // --------------------------------------------------------

    if (previousBrake) {

      brakeReleasedAt =
        millis();

      brakeHold = true;


      Serial.println(
        "Brake released."
      );

      Serial.println(
        "Holding IMAGE 6 for 3 seconds..."
      );
    }


    // --------------------------------------------------------
    // Brake hold timer
    // --------------------------------------------------------

    if (brakeHold) {

      if (
        millis() - brakeReleasedAt
        <
        BRAKE_HOLD_MS
      ) {

        showImage(
          IMAGE_BRAKE
        );
      }

      else {

        brakeHold = false;

        Serial.println(
          "Brake hold finished."
        );
      }
    }


    // ========================================================
    // TURN SIGNALS / NORMAL
    // ========================================================

    if (!brakeHold) {

      // BOTH

      if (left && right) {

        showImage(
          IMAGE_BOTH
        );
      }


      // LEFT

      else if (left) {

        showImage(
          IMAGE_LEFT
        );
      }


      // RIGHT

      else if (right) {

        showImage(
          IMAGE_RIGHT
        );
      }


      // NORMAL

      else {

        showImage(
          IMAGE_NORMAL
        );
      }
    }
  }


  // ----------------------------------------------------------
  // Remember brake state
  // ----------------------------------------------------------

  previousBrake = brake;


  delay(20);
}