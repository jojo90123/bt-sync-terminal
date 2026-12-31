/*
 * ESP32 BLE time client with Wi-Fi slots for BT Sync Terminal.
 *
 * Board: ESP32 or ESP32-C3 on Arduino-ESP32 2.x.
 * Advertises Nordic UART as ClockClient.
 * Notifies "A\n" every 10 seconds. The phone writes replies to RX.
 *
 * Wi-Fi lines, UTF-8, ending with LF:
 *   WHO
 *   WSET <slot> <ssidLen>:<ssid> <pwdLen>:<pwd>
 *   WLIST
 *   WSTAT
 *   WDEL <slot>
 *   WUSE <slot>
 *
 * Replies are ACK or NAK. The password is never printed or notified.
 * A failed join leaves the previous saved network in place.
 * Line buffer is 180 bytes.
 */

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <WiFi.h>
#include <WiFiMulti.h>
#include <Preferences.h>

#define SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define RX_UUID "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define TX_UUID "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

static BLECharacteristic *tx;
static bool connected = false;
static char line[180];
static uint8_t lineLen = 0;
static Preferences prefs;
static WiFiMulti wifiMulti;
static char ssids[4][33];
static char pwds[4][65];
static uint8_t used[4];
static int activeSlot = -1;

static void notifyLine(const char *text) {
  if (!connected || tx == nullptr) return;
  tx->setValue((uint8_t *)text, strlen(text));
  tx->notify();
}

static void loadSlots() {
  prefs.begin("wifi", true);
  for (int i = 0; i < 4; i++) {
    char keyS[4] = {'s', (char)('0' + i), 0, 0};
    char keyP[4] = {'p', (char)('0' + i), 0, 0};
    String ssid = prefs.getString(keyS, "");
    String pwd = prefs.getString(keyP, "");
    used[i] = ssid.length() > 0 ? 1 : 0;
    ssid.toCharArray(ssids[i], sizeof(ssids[i]));
    pwd.toCharArray(pwds[i], sizeof(pwds[i]));
  }
  activeSlot = prefs.getInt("a", -1);
  prefs.end();
}

static void saveSlot(int slot) {
  char keyS[4] = {'s', (char)('0' + slot), 0, 0};
  char keyP[4] = {'p', (char)('0' + slot), 0, 0};
  prefs.begin("wifi", false);
  if (used[slot]) {
    prefs.putString(keyS, ssids[slot]);
    prefs.putString(keyP, pwds[slot]);
  } else {
    prefs.remove(keyS);
    prefs.remove(keyP);
  }
  prefs.putInt("a", activeSlot);
  prefs.end();
}

static void rebuildMulti() {
  wifiMulti = WiFiMulti();
  for (int i = 0; i < 4; i++) {
    if (used[i]) wifiMulti.addAP(ssids[i], pwds[i]);
  }
}

static bool joinSlot(int slot) {
  if (slot < 0 || slot > 3 || !used[slot]) return false;
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssids[slot], pwds[slot]);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000UL) {
    delay(200);
  }
  if (WiFi.status() != WL_CONNECTED) return false;
  activeSlot = slot;
  return true;
}

static bool readField(const char *text, uint8_t *index, char *out, uint8_t outLen, uint8_t *got) {
  uint8_t len = 0;
  while (text[*index] >= '0' && text[*index] <= '9') {
    len = (uint8_t)(len * 10 + (text[*index] - '0'));
    (*index)++;
  }
  if (text[*index] != ':') return false;
  (*index)++;
  if (len >= outLen) return false;
  for (uint8_t i = 0; i < len; i++) {
    if (text[*index] == '\0') return false;
    out[i] = text[*index];
    (*index)++;
  }
  out[len] = '\0';
  *got = len;
  return true;
}

static void replyList() {
  char out[160];
  strcpy(out, "ACK WLIST");
  bool any = false;
  for (int i = 0; i < 4; i++) {
    if (!used[i]) continue;
    any = true;
    char item[48];
    snprintf(item, sizeof(item), " %d=%s;", i, ssids[i]);
    if (strlen(out) + strlen(item) < sizeof(out)) strcat(out, item);
  }
  if (!any) strcat(out, " EMPTY");
  strcat(out, "\n");
  notifyLine(out);
}

static void handleWifi(const char *text) {
  if (strcmp(text, "WHO") == 0) {
    notifyLine("WHO ESP32-WIFI 1\n");
    return;
  }
  if (strcmp(text, "WLIST") == 0) {
    replyList();
    return;
  }
  if (strcmp(text, "WSTAT") == 0) {
    char out[40];
    snprintf(out, sizeof(out), "ACK WSTAT %d %s\n", activeSlot, WiFi.status() == WL_CONNECTED ? "UP" : "DOWN");
    notifyLine(out);
    return;
  }
  if (strncmp(text, "WDEL ", 5) == 0) {
    int slot = text[5] - '0';
    if (slot < 0 || slot > 3 || text[6] != '\0') {
      notifyLine("NAK WDEL 1\n");
      return;
    }
    used[slot] = 0;
    ssids[slot][0] = '\0';
    pwds[slot][0] = '\0';
    if (activeSlot == slot) activeSlot = -1;
    saveSlot(slot);
    rebuildMulti();
    notifyLine("ACK WDEL\n");
    return;
  }
  if (strncmp(text, "WUSE ", 5) == 0) {
    int slot = text[5] - '0';
    if (slot < 0 || slot > 3 || text[6] != '\0') {
      notifyLine("NAK WUSE 1\n");
      return;
    }
    if (!used[slot]) {
      notifyLine("NAK WUSE 6\n");
      return;
    }
    if (!joinSlot(slot)) {
      notifyLine("NAK WUSE 2\n");
      return;
    }
    saveSlot(slot);
    notifyLine("ACK WUSE\n");
    return;
  }
  if (strncmp(text, "WSET ", 5) == 0) {
    uint8_t index = 5;
    if (text[index] < '0' || text[index] > '3' || text[index + 1] != ' ') {
      notifyLine("NAK WSET 1\n");
      return;
    }
    int slot = text[index] - '0';
    index += 2;
    char ssid[33];
    char pwd[65];
    uint8_t ssidLen = 0;
    uint8_t pwdLen = 0;
    if (!readField(text, &index, ssid, sizeof(ssid), &ssidLen) || text[index] != ' ') {
      notifyLine("NAK WSET 1\n");
      return;
    }
    index++;
    if (!readField(text, &index, pwd, sizeof(pwd), &pwdLen) || text[index] != '\0' || ssidLen == 0) {
      notifyLine("NAK WSET 1\n");
      return;
    }
    char oldSsid[33];
    char oldPwd[65];
    uint8_t oldUsed = used[slot];
    strcpy(oldSsid, ssids[slot]);
    strcpy(oldPwd, pwds[slot]);
    strcpy(ssids[slot], ssid);
    strcpy(pwds[slot], pwd);
    used[slot] = 1;
    if (!joinSlot(slot)) {
      strcpy(ssids[slot], oldSsid);
      strcpy(pwds[slot], oldPwd);
      used[slot] = oldUsed;
      notifyLine("NAK WSET 2\n");
      return;
    }
    saveSlot(slot);
    rebuildMulti();
    notifyLine("ACK WSET\n");
    return;
  }
}

static void handleLine() {
  line[lineLen] = '\0';
  if (strncmp(line, "WSET ", 5) == 0) Serial.println("WSET");
  else Serial.println(line);
  handleWifi(line);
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
  loadSlots();
  WiFi.mode(WIFI_STA);
  rebuildMulti();
  if (used[0] || used[1] || used[2] || used[3]) wifiMulti.run(15000);

  BLEDevice::init("ClockClient");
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
  Serial.println("Advertising ClockClient");
}

void loop() {
  static unsigned long nextAsk = 0;
  if (connected && (long)(millis() - nextAsk) >= 0) {
    nextAsk = millis() + 10000;
    tx->setValue("A\n");
    tx->notify();
  }
  delay(20);
}
