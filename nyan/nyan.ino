#include <BLEDevice.h>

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

static BLEUUID serviceUUID(
  "<UUID of the service you want to connect to>"
);

static BLEUUID charUUID(
  "<UUID of the characteristic you want to connect to>"
);

BLEAdvertisedDevice *backpack = nullptr;
BLEClient *client = nullptr;
BLERemoteCharacteristic *backpackChar = nullptr;

int currentImage = -1;

// ============================================================
// BRAKE STATE
// ============================================================

bool previousBrake = false;
bool brakeHold = false;

unsigned long brakeReleasedAt = 0;


// ============================================================
// BASE IMAGE PACKET
//
// This is the Image 3 packet we captured from the NYAN app.
// Byte 13 contains the zero-based image number.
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
// BLE SCAN CALLBACK
// ============================================================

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

  // Scan for 5 seconds
  scan->start(5, false);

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
// SEND IMAGE
// ============================================================

void showImage(int image) {

  // Make sure we're connected
  if (!backpackChar) {

    Serial.println(
      "Cannot send image - backpack unavailable."
    );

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
// SETUP
// ============================================================

void setup() {

  Serial.begin(115200);

  delay(1500);


  Serial.println();
  Serial.println("=============================");
  Serial.println(" NYAN Motorcycle Controller");
  Serial.println("=============================");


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


  // ----------------------------------------------------------
  // Keep trying until backpack connects
  // ----------------------------------------------------------

  while (!connectToBackpack()) {

    Serial.println(
      "Retrying in 3 seconds..."
    );

    delay(3000);
  }


  // ----------------------------------------------------------
  // Start with normal image
  // ----------------------------------------------------------

  showImage(
    IMAGE_NORMAL
  );
}


// ============================================================
// MAIN LOOP
// ============================================================

void loop() {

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