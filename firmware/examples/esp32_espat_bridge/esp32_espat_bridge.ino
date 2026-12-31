/*
 * ESP-AT bridge for BT Sync Terminal.
 *
 * Phone side: Nordic UART BLE, name EspAtBridge.
 * AT side: Serial2 at 115200, wired to the ESP-AT UART.
 *   Bridge TX2 -> ESP-AT RX
 *   Bridge RX2 <- ESP-AT TX
 *   Shared ground.
 *
 * WHO is answered here as WHO ESPAT-BRIDGE 1.
 * Every other line is forwarded to the ESP-AT module with CR LF.
 * ESP-AT replies are forwarded back to the phone.
 * The bridge does not print AT+CWJAP lines, because those contain the password.
 *
 * The ESP-AT module must be in AT command mode, not BLE or Classic passthrough.
 * If it is in passthrough, the phone can send +++ and wait one second.
 */

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

#define SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define RX_UUID "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define TX_UUID "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

static BLECharacteristic *tx;
static bool connected = false;
static char line[256];
static uint16_t lineLen = 0;

static void notifyBytes(const uint8_t *data, size_t len) {
  if (!connected || tx == nullptr || len == 0) return;
  tx->setValue((uint8_t *)data, len);
  tx->notify();
}

static void handleLine() {
  line[lineLen] = '\0';
  if (strcmp(line, "WHO") == 0) {
    const char *reply = "WHO ESPAT-BRIDGE 1\n";
    notifyBytes((const uint8_t *)reply, strlen(reply));
    Serial.println("WHO");
  } else {
    if (strncmp(line, "AT+CWJAP=", 9) != 0) Serial.println(line);
    else Serial.println("AT+CWJAP");
    Serial2.print(line);
    Serial2.print("\r\n");
  }
  lineLen = 0;
}

static void takeBytes(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    char c = (char)data[i];
    if (c == '\n' || c == '\r') {
      if (lineLen > 0) handleLine();
    } else if (lineLen + 1 < sizeof(line)) {
      line[lineLen++] = c;
    } else {
      lineLen = 0;
    }
  }
}

class RxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *characteristic) override {
    std::string value = characteristic->getValue();
    if (!value.empty()) takeBytes((const uint8_t *)value.data(), value.size());
  }
};

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *server) override { connected = true; }
  void onDisconnect(BLEServer *server) override {
    connected = false;
    server->startAdvertising();
  }
};

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200);
  BLEDevice::init("EspAtBridge");
  BLEServer *server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  BLEService *service = server->createService(SERVICE_UUID);
  BLECharacteristic *rx = service->createCharacteristic(
      RX_UUID,
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rx->setCallbacks(new RxCallbacks());
  tx = service->createCharacteristic(TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  tx->addDescriptor(new BLE2902());
  service->start();
  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(SERVICE_UUID);
  BLEDevice::startAdvertising();
  Serial.println("Advertising EspAtBridge");
}

void loop() {
  while (Serial2.available() > 0) {
    uint8_t buf[20];
    size_t n = 0;
    while (n < sizeof(buf) && Serial2.available() > 0) {
      buf[n++] = (uint8_t)Serial2.read();
    }
    notifyBytes(buf, n);
  }
  delay(5);
}
