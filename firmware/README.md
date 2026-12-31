# BT Sync Terminal firmware examples

Example sketches for BT Sync Terminal, including the **Change Wi-Fi** feature in version 1.1.6. Open a sketch in the Arduino IDE and upload it to your board before using Change Wi-Fi.

**The ESP32 sketches (`esp32_ble_time` and `esp32_espat_bridge`) have not been compiled or tested on hardware yet.** Test the firmware on your own board before relying on it.

## Safety warning

Change Wi-Fi is for your own devices and networks, or devices and networks you are authorized to configure. Classic Bluetooth and BLE UART links may not be encrypted, so someone nearby could intercept the network name and password. Use this feature only in a trusted place. A wrong network name or password can leave the board offline. Boards store Wi-Fi passwords so they can reconnect, and these example sketches do not encrypt what the board stores; anyone with physical access to the board may be able to read them.

C&C Tech LLC is not responsible for any damage, data loss, device malfunction, or network problems resulting from use of this feature. Use at your own risk.

## Sketches

| Sketch | Description | `WHO` reply |
| --- | --- | --- |
| [esp32_ble_time](examples/esp32_ble_time/esp32_ble_time.ino) | ESP32 or ESP32-C3 on Arduino-ESP32 2.x. Advertises Nordic UART BLE as `ClockClient`, notifies `A` every 10 seconds, and stores up to four Wi-Fi networks in flash. Connects to a saved network at startup. | `WHO ESP32-WIFI 1` |
| [hm10_wifi](examples/hm10_wifi/hm10_wifi.ino) | Arduino with an HM-10 BLE module and an ESP-01 Wi-Fi module. Stores up to four networks in EEPROM. | `WHO HM10-WIFI 1` |
| [hc05_request](examples/hc05_request/hc05_request.ino) | Arduino with an HC-05 or HC-06 Classic Bluetooth module and an ESP-01 Wi-Fi module. Requests the time with `A` every 10 seconds, prints the phone's time reply, and stores up to four networks in EEPROM. | `WHO ARDUINO-WIFI 1` |
| [esp32_espat_bridge](examples/esp32_espat_bridge/esp32_espat_bridge.ino) | ESP32 that bridges Nordic UART BLE (advertised as `EspAtBridge`) to the UART of a separate ESP-AT module. See its [README](examples/esp32_espat_bridge/README.md). | `WHO ESPAT-BRIDGE 1` |

HM-10 and HC-05/HC-06 modules have no Wi-Fi radio, so the Arduino sketches require a separate ESP-01.

## Wiring

### Arduino with HM-10 or HC-05/HC-06, plus ESP-01

The pin numbers below are Arduino pins. Cross the transmit and receive lines: Arduino RX connects to the module's TX, and Arduino TX connects to the module's RX.

| Module | Arduino RX pin | Arduino TX pin | Baud rate |
| --- | --- | --- | --- |
| HM-10, HC-05, or HC-06 | 2 | 3 | 9600 |
| ESP-01 | 4 | 5 | 115200 |

- Use a voltage divider on every connection from a 5 V Arduino pin into a module's 3.3 V RX pin.
- Connect all grounds together.
- The HM-10 is only a BLE serial bridge. Do not send AT commands to the HM-10 while the phone is connected.
- Both Arduino sketches use EEPROM addresses 0 through 405 for the network table. They initialize and clear this area on first startup if it does not contain a valid table, so keep other data out of these addresses.
- USB serial runs at 9600 baud.

### ESP32

- `esp32_ble_time` uses the ESP32's built-in Bluetooth and Wi-Fi. USB serial runs at 115200 baud.
- `esp32_espat_bridge` uses Serial2 at 115200 baud:
  - Bridge TX2 to the ESP-AT module's RX.
  - Bridge RX2 from the ESP-AT module's TX.
  - Shared ground.
- The ESP-AT module must be in AT command mode. If it is in passthrough mode, send `+++` and wait one second before sending another AT command.

## Command protocol

Applies to `esp32_ble_time`, `hm10_wifi`, and `hc05_request`. Send UTF-8 text, one command per line, ending with a newline (LF). Wait for each reply before sending the next command. A command can be at most 179 bytes, not counting the newline.

| Command | Meaning | Success reply |
| --- | --- | --- |
| `WHO` | Identify the board | `WHO <board> 1` (see the table above) |
| `WSET <slot> <ssidLen>:<ssid> <pwdLen>:<pwd>` | Join a network and save it to a slot | `ACK WSET` |
| `WLIST` | List saved slots and network names | `ACK WLIST <slot>=<ssid>; ...`, or `ACK WLIST EMPTY` |
| `WSTAT` | Report the active slot and connection state | `ACK WSTAT <slot> UP` or `ACK WSTAT <slot> DOWN` |
| `WDEL <slot>` | Delete a saved network | `ACK WDEL` |
| `WUSE <slot>` | Connect to a saved network | `ACK WUSE` |

- Slots are `0` to `3`. `WSTAT` reports `-1` when no slot is active.
- `ssidLen` and `pwdLen` are lengths in UTF-8 bytes. A network name is 1 to 32 bytes; a password is 0 to 64 bytes. Fields cannot contain a newline.
- For example, `WSET 1 4:Cafe 0:` describes an open network named `Cafe` in slot 1.
- Network names and passwords are saved only after a successful connection. If joining fails, the previously saved network in that slot remains.
- The sketches do not send stored passwords back to the phone or print them to USB serial.

Failures are reported as `NAK <command> <code>`:

| Code | Meaning |
| --- | --- |
| `1` | Invalid slot or malformed command |
| `2` | Could not connect to the network |
| `6` | The selected slot is empty |

### ESP-AT bridge

The bridge answers `WHO` itself and forwards every other line to the ESP-AT module, ending it with CR LF. It does not implement `WSET`, `WLIST`, `WSTAT`, `WDEL`, or `WUSE`. After detecting the bridge, the app sends `AT+CWJAP` to connect the ESP-AT module, and the bridge forwards that module's own replies. Never log forwarded `AT+CWJAP` commands, because they contain the Wi-Fi password.
