// First set-up over Bluetooth, for the phone app: the phone lists the WiFi networks the finder sees and
// sends the choice and password, without leaving its own WiFi. The open Improv protocol (https://www.improv-wifi.com/ble/), so
// Improv.ino does the work for USB and Bluetooth alike. The password only travels over an encrypted link: the phone asks to
// pair first. That stops someone listening in, not someone pretending to be the finder: there is no screen to compare a code.
// Bluetooth shares the radio with the WiFi, so it is on only while there is no WiFi joined, for the first BLE_WINDOW_MS after
// power-up, and off for good (its memory given back) once joined or once a Find starts.
#if !BLE_SETUP || defined(SFT_SIM)
void bleUpdate() {}
#else
#include <BLEDevice.h>
#include <BLESecurity.h>
#include <BLE2902.h>
#include "ImprovPacket.h"
constexpr uint32_t BLE_WINDOW_MS = 10 * 60000, BLE_LINGER_MS = 15000, BLE_WAIT_MS = 30000;
static const char* const BLE_SERVICE = "00467768-6228-2272-4663-277478268000";
static BLECharacteristic *bleState = nullptr, *bleError = nullptr, *bleResult = nullptr;
enum class BleSt : uint8_t { WAIT, ON, OVER };
static BleSt bleSt = BleSt::WAIT;
static volatile bool blePhone = false;
static uint32_t bleJoinedAt = 0;
// Written by the Bluetooth task, read by loop(): one question at a time, handed over by bleReady.
static uint8_t bleIn[258];
static size_t bleInN = 0;
static uint32_t bleInAt = 0;
static volatile bool bleReady = false;

struct BleRpc : BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    if (bleReady) return;  // the last one is still being answered
    const String v = c->getValue();
    if (bleInN && millis() - bleInAt > 2000) bleInN = 0;  // a question cut short
    bleInAt = millis();
    if (bleInN + v.length() > sizeof(bleIn)) { bleInN = 0; return; }
    memcpy(bleIn + bleInN, v.c_str(), v.length());
    bleInN += v.length();
    if (bleInN >= 3 && bleInN >= (size_t)bleIn[1] + 3) bleReady = true;  // command, length, data, checksum
  }
};
struct BlePhone : BLEServerCallbacks {
  void onConnect(BLEServer*) override { blePhone = true; }
  void onDisconnect(BLEServer*) override { blePhone = false; BLEDevice::startAdvertising(); }
};

// An answer from Improv.ino: its state, an error, or a result (with a checksum, as the protocol has it over Bluetooth).
void bleAnswer(uint8_t type, const uint8_t* d, uint8_t len) {
  if (bleSt != BleSt::ON) return;
  if (type == improv::TYPE_STATE || type == improv::TYPE_ERROR) {
    BLECharacteristic* c = type == improv::TYPE_STATE ? bleState : bleError;
    c->setValue(d, 1); c->notify();
    return;
  }
  uint8_t out[256], sum = 0;
  for (int i = 0; i < len; i++) { out[i] = d[i]; sum += d[i]; }
  out[len] = sum;
  bleResult->setValue(out, len + 1); bleResult->notify();
  delay(20);  // a list of networks is many answers in a row: let each one leave
}

static void bleBegin() {
  const unsigned before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  WiFi.setSleep(true);  // with both radios on this must be on: the chip stops itself otherwise
  BLEDevice::init("SFT Finder");
  if (!BLEDevice::getInitialized()) { WiFi.setSleep(false); bleSt = BleSt::OVER; logMsg("Bluetooth didn't start. Set up over USB or the SolarFinder Wi-Fi."); return; }
  BLESecurity::setCapability(ESP_IO_CAP_NONE);
  BLESecurity::setAuthenticationMode(false, false, true);  // encrypted (secure connections), nothing remembered afterwards
  BLEServer* srv = BLEDevice::createServer();
  static BlePhone phone; static BleRpc rpc;
  srv->setCallbacks(&phone);
  BLEService* s = srv->createService(BLEUUID(BLE_SERVICE), 24);
  auto bleChar = [s](int n, uint32_t props) {
    char id[40];
    snprintf(id, sizeof(id), "00467768-6228-2272-4663-27747826800%d", n);
    return s->createCharacteristic(id, props);
  };
  constexpr uint32_t RN = BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY;
  bleState = bleChar(1, RN); bleError = bleChar(2, RN);
  BLECharacteristic* in = bleChar(3, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_ENC);
  in->setAccessPermissions(ESP_GATT_PERM_WRITE_ENCRYPTED);
  in->setCallbacks(&rpc);
  bleResult = bleChar(4, RN);
  BLECharacteristic* caps = bleChar(5, BLECharacteristic::PROPERTY_READ);
  uint8_t v = improv::STATE_READY; bleState->setValue(&v, 1);
  v = improv::ERR_NONE; bleError->setValue(&v, 1);
  v = 0x06; caps->setValue(&v, 1);  // it says what it is, and lists the networks it sees
  s->start();
  BLEAdvertising* a = BLEDevice::getAdvertising();
  a->addServiceUUID(BLE_SERVICE);
  a->setScanResponse(true);
  BLEDevice::startAdvertising();
  bleSt = BleSt::ON;
  logMsg("Bluetooth on for set-up (internal memory %u -> %u bytes).", before, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}
static void bleEnd(const char* why) {
  bleSt = BleSt::OVER;
  bleState = bleError = bleResult = nullptr;
  BLEDevice::deinit(true);
  WiFi.setSleep(false);
  memset(bleIn, 0, sizeof(bleIn));
  logMsg("Bluetooth off (%s), until the next power-up.", why);
}

void bleUpdate() {
  if (bleSt == BleSt::OVER) return;
  const uint32_t now = millis();
  const bool joined = WiFi.status() == WL_CONNECTED, idle = mode == Mode::IDLE || mode == Mode::ERROR;
  if (bleSt == BleSt::WAIT) {
    if (joined || !idle || now > BLE_WINDOW_MS) { bleSt = BleSt::OVER; return; }  // set up already, or not wanted
    if (!pc.ssid[0] || now > BLE_WAIT_MS) bleBegin();
    return;
  }
  if (bleReady) {
    uint8_t sum = 0;
    const size_t n = (size_t)bleIn[1] + 2;
    for (size_t i = 0; i < n; i++) sum += bleIn[i];
    if (sum == bleIn[n]) improvFromBle(bleIn, n);
    else { const uint8_t e = improv::ERR_BAD_PACKET; bleAnswer(improv::TYPE_ERROR, &e, 1); }
    memset(bleIn, 0, sizeof(bleIn));  // it may hold the password
    bleInN = 0; bleReady = false;
  }
  if (!idle) { bleEnd("the finder is working"); return; }
  if (!joined) bleJoinedAt = 0;
  else if (!bleJoinedAt) bleJoinedAt = max(1UL, (unsigned long)now);
  else if (now - bleJoinedAt > BLE_LINGER_MS) { bleEnd("the Wi-Fi is joined"); return; }
  if (now > BLE_WINDOW_MS && !blePhone) bleEnd("nobody used it");
}
#endif
