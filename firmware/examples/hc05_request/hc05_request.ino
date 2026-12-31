/*
 * Arduino time requests over HC-05 or HC-06, plus Wi-Fi setup.
 *
 * HC-05 SoftwareSerial RX = pin 2, TX = pin 3, 9600 baud.
 * ESP-01 SoftwareSerial RX = pin 4, TX = pin 5, 115200 baud.
 * The ESP-01 is required for Wi-Fi. The HC-05 has no Wi-Fi radio.
 * Use a divider into each 3.3 V RX pin if the Arduino pin is 5 V.
 *
 * Still sends A every 10 seconds and prints the phone time reply.
 * Wi-Fi lines: WHO, WSET, WLIST, WSTAT, WDEL, WUSE.
 * Answers WHO ARDUINO-WIFI 1. Never prints or echoes the password.
 * A failed join leaves the previous EEPROM slot unchanged.
 */

#include <SoftwareSerial.h>
#include <EEPROM.h>

SoftwareSerial bt(2, 3);
SoftwareSerial wifi(4, 5);

static char line[180];
static uint8_t lineLen = 0;
static unsigned long nextAsk = 0;
static int activeSlot = -1;
static bool wifiUp = false;
static const int SLOT_SIZE = 100;
static const int TABLE_AT = 6;

static uint8_t crc8(const uint8_t *data, int len) {
  uint8_t crc = 0;
  for (int i = 0; i < len; i++) crc ^= data[i];
  return crc;
}

static int slotAddr(int slot) { return TABLE_AT + slot * SLOT_SIZE; }

static bool readSlot(int slot, char *ssid, char *pwd) {
  int addr = slotAddr(slot);
  uint8_t raw[SLOT_SIZE];
  for (int i = 0; i < SLOT_SIZE; i++) raw[i] = EEPROM.read(addr + i);
  if (crc8(raw, SLOT_SIZE - 1) != raw[SLOT_SIZE - 1]) return false;
  if ((raw[0] & 0x01) == 0) return false;
  uint8_t ssidLen = raw[1];
  uint8_t pwdLen = raw[34];
  if (ssidLen == 0 || ssidLen > 32 || pwdLen > 64) return false;
  memcpy(ssid, raw + 2, ssidLen);
  ssid[ssidLen] = '\0';
  memcpy(pwd, raw + 35, pwdLen);
  pwd[pwdLen] = '\0';
  return true;
}

static void writeSlot(int slot, const char *ssid, const char *pwd, bool used) {
  uint8_t raw[SLOT_SIZE];
  memset(raw, 0, sizeof(raw));
  if (used) {
    raw[0] = 0x01;
    raw[1] = (uint8_t)strlen(ssid);
    memcpy(raw + 2, ssid, raw[1]);
    raw[34] = (uint8_t)strlen(pwd);
    memcpy(raw + 35, pwd, raw[34]);
  }
  raw[SLOT_SIZE - 1] = crc8(raw, SLOT_SIZE - 1);
  int addr = slotAddr(slot);
  for (int i = 0; i < SLOT_SIZE; i++) EEPROM.update(addr + i, raw[i]);
}

static void writeHeader() {
  uint8_t header[5] = {'W', 'P', 1, 4, (uint8_t)activeSlot};
  for (int i = 0; i < 5; i++) EEPROM.update(i, header[i]);
  EEPROM.update(5, crc8(header, 5));
}

static bool headerOk() {
  uint8_t header[5];
  for (int i = 0; i < 5; i++) header[i] = EEPROM.read(i);
  return header[0] == 'W' && header[1] == 'P' && header[2] == 1 && EEPROM.read(5) == crc8(header, 5);
}

static void escapeAt(const char *in, char *out, uint8_t outLen) {
  uint8_t n = 0;
  for (uint8_t i = 0; in[i] != '\0' && n + 2 < outLen; i++) {
    char c = in[i];
    if (c == '\\' || c == '"' || c == ',') out[n++] = '\\';
    out[n++] = c;
  }
  out[n] = '\0';
}

static bool waitWifi(const char *token, unsigned long timeoutMs) {
  char buf[48];
  uint8_t n = 0;
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    while (wifi.available() > 0) {
      char c = (char)wifi.read();
      if (c == '\n' || c == '\r') {
        if (n == 0) continue;
        buf[n] = '\0';
        if (strstr(buf, token) != nullptr) return true;
        if (strcmp(buf, "ERROR") == 0 || strcmp(buf, "FAIL") == 0) return false;
        n = 0;
      } else if (n + 1 < sizeof(buf)) {
        buf[n++] = c;
      } else {
        n = 0;
      }
    }
  }
  return false;
}

static bool joinEsp(const char *ssid, const char *pwd) {
  char escSsid[70];
  char escPwd[140];
  escapeAt(ssid, escSsid, sizeof(escSsid));
  escapeAt(pwd, escPwd, sizeof(escPwd));
  wifi.listen();
  wifi.print(F("AT+CWMODE=1\r\n"));
  if (!waitWifi("OK", 2000)) {
    bt.listen();
    return false;
  }
  wifi.print(F("AT+CWAUTOCONN=1\r\n"));
  if (!waitWifi("OK", 2000)) {
    bt.listen();
    return false;
  }
  wifi.print(F("AT+CWJAP=\""));
  wifi.print(escSsid);
  wifi.print(F("\",\""));
  wifi.print(escPwd);
  wifi.print(F("\"\r\n"));
  bool ok = waitWifi("OK", 20000);
  bt.listen();
  wifiUp = ok;
  return ok;
}

static bool readField(const char *text, uint8_t *index, char *out, uint8_t outLen) {
  uint8_t len = 0;
  while (text[*index] >= '0' && text[*index] <= '9') {
    len = (uint8_t)(len * 10 + (text[*index] - '0'));
    (*index)++;
  }
  if (text[*index] != ':' || len >= outLen) return false;
  (*index)++;
  for (uint8_t i = 0; i < len; i++) {
    if (text[*index] == '\0') return false;
    out[i] = text[(*index)++];
  }
  out[len] = '\0';
  return true;
}

static bool readTimeField(const char *text, uint8_t *index, char *out, uint8_t outLen) {
  uint8_t n = 0;
  while (text[*index] != '\0' && text[*index] != ',') {
    if (n + 1 < outLen) out[n++] = text[*index];
    (*index)++;
  }
  out[n] = '\0';
  if (text[*index] == ',') (*index)++;
  return n > 0;
}

static void handleTime(const char *text) {
  Serial.println(text);
  if (text[0] != 'A') return;
  uint8_t i = 1;
  char date[12];
  char dow[4];
  char clock[9];
  char zone[8];
  char epoch[16];
  if (!readTimeField(text, &i, date, sizeof(date))) return;
  if (!readTimeField(text, &i, dow, sizeof(dow))) return;
  if (!readTimeField(text, &i, clock, sizeof(clock))) return;
  if (!readTimeField(text, &i, zone, sizeof(zone))) return;
  if (!readTimeField(text, &i, epoch, sizeof(epoch))) return;
  Serial.print("date ");
  Serial.print(date);
  Serial.print(" ");
  Serial.print(dow);
  Serial.print(" time ");
  Serial.print(clock);
  Serial.print(" zone ");
  Serial.print(zone);
  Serial.print(" epoch ");
  Serial.println(epoch);
}

static void handleWifi(const char *text) {
  if (strcmp(text, "WHO") == 0) {
    bt.print(F("WHO ARDUINO-WIFI 1\n"));
    return;
  }
  if (strcmp(text, "WLIST") == 0) {
    bt.print(F("ACK WLIST"));
    bool any = false;
    for (int i = 0; i < 4; i++) {
      char ssid[33];
      char pwd[65];
      if (!readSlot(i, ssid, pwd)) continue;
      any = true;
      bt.print(' ');
      bt.print(i);
      bt.print('=');
      bt.print(ssid);
      bt.print(';');
    }
    if (!any) bt.print(F(" EMPTY"));
    bt.print('\n');
    return;
  }
  if (strcmp(text, "WSTAT") == 0) {
    bt.print(F("ACK WSTAT "));
    bt.print(activeSlot);
    bt.print(wifiUp ? F(" UP\n") : F(" DOWN\n"));
    return;
  }
  if (strncmp(text, "WDEL ", 5) == 0 && text[6] == '\0') {
    int slot = text[5] - '0';
    if (slot < 0 || slot > 3) {
      bt.print(F("NAK WDEL 1\n"));
      return;
    }
    writeSlot(slot, "", "", false);
    if (activeSlot == slot) {
      activeSlot = -1;
      wifiUp = false;
    }
    writeHeader();
    bt.print(F("ACK WDEL\n"));
    return;
  }
  if (strncmp(text, "WUSE ", 5) == 0 && text[6] == '\0') {
    int slot = text[5] - '0';
    char ssid[33];
    char pwd[65];
    if (slot < 0 || slot > 3) {
      bt.print(F("NAK WUSE 1\n"));
      return;
    }
    if (!readSlot(slot, ssid, pwd)) {
      bt.print(F("NAK WUSE 6\n"));
      return;
    }
    if (!joinEsp(ssid, pwd)) {
      bt.print(F("NAK WUSE 2\n"));
      return;
    }
    activeSlot = slot;
    writeHeader();
    bt.print(F("ACK WUSE\n"));
    return;
  }
  if (strncmp(text, "WSET ", 5) == 0) {
    uint8_t index = 5;
    int slot = text[index] - '0';
    char ssid[33];
    char pwd[65];
    if (slot < 0 || slot > 3 || text[index + 1] != ' ') {
      bt.print(F("NAK WSET 1\n"));
      return;
    }
    index += 2;
    if (!readField(text, &index, ssid, sizeof(ssid)) || text[index] != ' ') {
      bt.print(F("NAK WSET 1\n"));
      return;
    }
    index++;
    if (!readField(text, &index, pwd, sizeof(pwd)) || text[index] != '\0' || ssid[0] == '\0') {
      bt.print(F("NAK WSET 1\n"));
      return;
    }
    if (!joinEsp(ssid, pwd)) {
      bt.print(F("NAK WSET 2\n"));
      return;
    }
    writeSlot(slot, ssid, pwd, true);
    activeSlot = slot;
    writeHeader();
    bt.print(F("ACK WSET\n"));
  }
}

static void handleLine(const char *text) {
  if (text[0] == 'A' || text[0] == 'T' || text[0] == 'D' || text[0] == 'U' || text[0] == 'Z') {
    handleTime(text);
    return;
  }
  if (strncmp(text, "WSET ", 5) == 0) Serial.println("WSET");
  else Serial.println(text);
  handleWifi(text);
}

void setup() {
  Serial.begin(9600);
  bt.begin(9600);
  wifi.begin(115200);
  bt.listen();
  nextAsk = millis() + 2000;
  if (!headerOk()) {
    activeSlot = -1;
    writeHeader();
    for (int i = 0; i < 4; i++) writeSlot(i, "", "", false);
  } else {
    activeSlot = (int8_t)EEPROM.read(4);
  }
}

void loop() {
  if ((long)(millis() - nextAsk) >= 0) {
    nextAsk = millis() + 10000;
    bt.print(F("A\n"));
  }
  while (bt.available() > 0) {
    char c = (char)bt.read();
    if (c == '\n' || c == '\r') {
      if (lineLen > 0) {
        line[lineLen] = '\0';
        handleLine(line);
        lineLen = 0;
      }
    } else if (lineLen + 1 < sizeof(line)) {
      line[lineLen++] = c;
    } else {
      lineLen = 0;
    }
  }
}
