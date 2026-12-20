// ESP32-S3 BLE mouse host: one ESP32 <-> one BLE mouse
// Requires: NimBLE-Arduino 2.x (h2zero)
//
// New pairing procedure (after reflashing with the change):
//
// 1. Put the mouse in pairing mode and hold it within a few cm of the ESP32.
// 2. Press RESET on its own, with BOOT not held.
//
// As soon as you see Hold BOOT now... in the serial monitor, press and
// hold BOOT for about a second until PAIRING MODE appears, then 
// release.
// The rest is the same: Pairing candidate, Connected, Subscribed..., 
// Paired and saved.

// On every normal boot there is now a 5 s wait before scanning starts. 
// That's the cost of having the pairing window, and it only happens at 
// startup.

// old way
// First-time pairing (one unit at a time):
//   1. Put ONLY the mouse for this unit in pairing mode, within a few cm of the ESP32
//   2. Hold BOOT (GPIO0) and press RESET (or power-cycle while holding BOOT)
//   3. Release BOOT after "PAIRING MODE" appears. Wait for "Paired and saved"
// Afterwards the unit only ever talks to that saved mouse.

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>

// ---------------- Config ----------------
static constexpr int  PAIR_BUTTON_PIN = 0;      // BOOT button
static constexpr int  PAIR_RSSI_MIN   = -50;    // dBm; mouse must be very close to pair
static constexpr bool USE_MOTION      = false;  // true = also queue movement/scroll events
static constexpr bool DEBUG_RAW       = false;  // true = print raw non-boot reports
static constexpr bool DEBUG_SCAN = true;        // true = print diags while scanning BLE


// ---------------- UUIDs ----------------
static const NimBLEUUID HID_SERVICE((uint16_t)0x1812);
static const NimBLEUUID HID_REPORT((uint16_t)0x2A4D);         // generic input report
static const NimBLEUUID HID_BOOT_MOUSE_IN((uint16_t)0x2A33);  // boot mouse input report
static const NimBLEUUID HID_PROTOCOL_MODE((uint16_t)0x2A4E);

// ---------------- State ----------------
static Preferences      prefs;
static NimBLEClient*    client = nullptr;
static NimBLEAddress    targetAddr;
static volatile bool    foundTarget = false;
static bool             pairingMode = false;
static std::string      savedAddr;

struct MouseEvent { uint8_t buttons; int8_t dx, dy, wheel; };
static QueueHandle_t evQueue;

// ======================================================
//  YOUR ACTIONS GO HERE
// ======================================================
void onLeftClick()   { Serial.println("LEFT click");   /* e.g. toggle a relay/LED */ }
void onRightClick()  { Serial.println("RIGHT click");  }
void onMiddleClick() { Serial.println("MIDDLE click"); }
void onSideButton(int n) { Serial.printf("SIDE button %d\n", n); }
void onButtonRelease(uint8_t mask) { /* Serial.printf("released 0x%02X\n", mask); */ }
void onMove(int dx, int dy) { /* Serial.printf("move %d,%d\n", dx, dy); */ }
void onScroll(int w)        { Serial.printf("scroll %d\n", w); }
// ======================================================

// ---------------- Scan callbacks ----------------
static constexpr bool DEBUG_SCAN = true;   // add near the other config constants

class ScanCB : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (foundTarget) return;

    bool hid = dev->isAdvertisingService(HID_SERVICE);

    if (!pairingMode && DEBUG_SCAN && dev->getRSSI() > -55) {
      Serial.printf("ADV %s addrtype=%d advtype=%d rssi=%d hid=%d bonded=%d name=%s\r\n",
                    dev->getAddress().toString().c_str(),
                    dev->getAddress().getType(), dev->getAdvType(), dev->getRSSI(),
                    hid, NimBLEDevice::isBonded(dev->getAddress()),
                    dev->getName().c_str());
    }

    if (pairingMode) {
      if (!hid) return;
      if (dev->getRSSI() < PAIR_RSSI_MIN) return;
      Serial.printf("Pairing candidate: %s rssi=%d name=%s\r\n",
                    dev->getAddress().toString().c_str(), dev->getRSSI(),
                    dev->getName().c_str());
    } else {
      if (savedAddr.empty()) return;
      bool match = (dev->getAddress().toString() == savedAddr);
      // Bonded mice may reconnect with a private address or without the HID UUID
      if (!match && dev->isConnectable() && NimBLEDevice::isBonded(dev->getAddress())) match = true;
      if (!match) return;
    }

    targetAddr  = dev->getAddress();
    foundTarget = true;
    NimBLEDevice::getScan()->stop();
  }
  void onScanEnd(const NimBLEScanResults&, int) override {}
} scanCB;

// ---------------- Client callbacks ----------------
class ClientCB : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient*) override { Serial.println("Connected"); }
  void onDisconnect(NimBLEClient*, int reason) override {
    Serial.printf("Disconnected (reason %d), will rescan\n", reason);
  }
} clientCB;

// ---------------- Notification handler (runs in NimBLE task: keep it short) ----------------
static void onReport(NimBLERemoteCharacteristic* chr, uint8_t* d, size_t len, bool isNotify) {
  MouseEvent ev{};
  if (chr->getUUID() == HID_BOOT_MOUSE_IN) {
    if (len < 3) return;
    ev.buttons = d[0];
    ev.dx      = (int8_t)d[1];
    ev.dy      = (int8_t)d[2];
    ev.wheel   = (len >= 4) ? (int8_t)d[3] : 0;
  } else {
    // Report-protocol fallback. Layout varies per mouse, but buttons are almost
    // always the first byte. Deltas are only trusted for the common 4-byte layout.
    if (DEBUG_RAW) {
      Serial.printf("RAW (%u):", (unsigned)len);
      for (size_t i = 0; i < len; i++) Serial.printf(" %02X", d[i]);
      Serial.println();
    }
    if (len < 3) return;
    ev.buttons = d[0];
    if (len == 4) { ev.dx = (int8_t)d[1]; ev.dy = (int8_t)d[2]; ev.wheel = (int8_t)d[3]; }
  }

  // Always queue button changes; queue motion only if enabled
  static uint8_t lastButtons = 0;
  bool buttonsChanged = (ev.buttons != lastButtons);
  lastButtons = ev.buttons;
  bool hasMotion = USE_MOTION && (ev.dx || ev.dy || ev.wheel);
  if (buttonsChanged || hasMotion) xQueueSend(evQueue, &ev, 0);
}

// ---------------- Connect, bond, subscribe ----------------
static bool connectAndSubscribe() {
  if (!client) {
    client = NimBLEDevice::createClient();
    client->setClientCallbacks(&clientCB, false);
    client->setConnectionParams(12, 24, 0, 400);   // 15-30 ms interval
    client->setConnectTimeout(10000);
  }

  if (!client->connect(targetAddr)) {
    Serial.println("Connect failed");
    return false;
  }

  // Many mice refuse to send reports until the link is encrypted/bonded
  if (!client->secureConnection()) {
    Serial.println("Security/bonding failed");
    client->disconnect();
    return false;
  }

  NimBLERemoteService* hid = client->getService(HID_SERVICE);
  if (!hid) { Serial.println("No HID service"); client->disconnect(); return false; }

  // Ask for Boot Protocol (0 = boot, 1 = report) so the format is fixed
  if (auto* pm = hid->getCharacteristic(HID_PROTOCOL_MODE)) {
    uint8_t boot = 0;
    pm->writeValue(&boot, 1, false);
  }

  int subscribed = 0;
  if (auto* boot = hid->getCharacteristic(HID_BOOT_MOUSE_IN)) {
    if (boot->canNotify() && boot->subscribe(true, onReport)) {
      Serial.println("Subscribed to boot mouse report");
      subscribed++;
    }
  }
  if (!subscribed) {
    for (auto* c : hid->getCharacteristics(true)) {
      if (c->getUUID() == HID_REPORT && c->canNotify()) {
        if (c->subscribe(true, onReport)) subscribed++;
      }
    }
    Serial.printf("Subscribed to %d report characteristic(s)\n", subscribed);
  }

  if (!subscribed) { client->disconnect(); return false; }

  if (pairingMode) {
    savedAddr = targetAddr.toString();
    prefs.putString("addr", savedAddr.c_str());
    pairingMode = false;
    Serial.printf("Paired and saved: %s. Normal mode from now on.\n", savedAddr.c_str());
  }
  return true;
}

// Press and hold BOOT for 1 s during the 5 s window after startup to enter pairing mode.
// (Do NOT hold BOOT while resetting: that enters download mode.)
static bool waitForPairButton() {
  Serial.println("Hold BOOT now (within 5 s) to enter pairing mode...");
  uint32_t start = millis(), heldSince = 0;
  while (millis() - start < 5000) {
    if (digitalRead(PAIR_BUTTON_PIN) == LOW) {
      if (!heldSince) heldSince = millis();
      if (millis() - heldSince >= 1000) return true;
    } else {
      heldSince = 0;
    }
    delay(10);
  }
  return false;
}

// ---------------- Setup ----------------
void setup() {
  Serial.begin(115200);
  delay(1500);

  pinMode(PAIR_BUTTON_PIN, INPUT_PULLUP);
  pairingMode = waitForPairButton();
  // pairingMode = (digitalRead(PAIR_BUTTON_PIN) == LOW);

  prefs.begin("mouse", false);
  if (prefs.isKey("addr")) savedAddr = prefs.getString("addr", "").c_str();
  // savedAddr = prefs.getString("addr", "").c_str();

  evQueue = xQueueCreate(32, sizeof(MouseEvent));

  NimBLEDevice::init("ESP32S3-Host");
  NimBLEDevice::setSecurityAuth(true, false, true);           // bonding, no MITM, secure connections
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);  // "just works" pairing
  NimBLEDevice::setPower(9);

  Serial.printf("ESP32 %s -> mouse %s\n",
                NimBLEDevice::getAddress().toString().c_str(),
                savedAddr.empty() ? "(unpaired)" : savedAddr.c_str());

  if (pairingMode) {
    NimBLEDevice::deleteAllBonds();   // start clean
    savedAddr.clear();
    Serial.println("PAIRING MODE: hold the mouse (in pairing mode) right next to the ESP32");
  } else if (savedAddr.empty()) {
    Serial.println("Unpaired. Reset while holding BOOT to pair a mouse.");
  }

  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&scanCB, false);
  scan->setActiveScan(false);   // passive: less radio traffic with many units
  scan->setInterval(160);       // 100 ms
  scan->setWindow(60);          // ~37% duty cycle
}

// ---------------- Loop ----------------
void loop() {
  bool connected = client && client->isConnected();

  if (!connected) {
    if (foundTarget) {
      foundTarget = false;
      connectAndSubscribe();   // on failure we simply fall through and rescan
    } else if (pairingMode || !savedAddr.empty()) {
      NimBLEScan* scan = NimBLEDevice::getScan();
      if (!scan->isScanning()) {
        Serial.println(pairingMode ? "Scanning (pairing)..." : "Scanning for saved mouse...");
        scan->start(30000, false);   // 30 s burst, restarted here when it ends
      }
    }
  }

  // Process mouse events
  static uint8_t prevButtons = 0;
  MouseEvent ev;
  while (xQueueReceive(evQueue, &ev, pdMS_TO_TICKS(10)) == pdTRUE) {
    uint8_t pressed  = ev.buttons & ~prevButtons;
    uint8_t released = prevButtons & ~ev.buttons;
    if (pressed & 0x01) onLeftClick();
    if (pressed & 0x02) onRightClick();
    if (pressed & 0x04) onMiddleClick();
    if (pressed & 0x08) onSideButton(1);
    if (pressed & 0x10) onSideButton(2);
    if (released) onButtonRelease(released);
    prevButtons = ev.buttons;

    if (USE_MOTION) {
      if (ev.dx || ev.dy) onMove(ev.dx, ev.dy);
      if (ev.wheel)       onScroll(ev.wheel);
    }
  }

  if (!connected) delay(50);
}
