# ESP-AT bridge

Use `esp32_espat_bridge.ino` when the phone must reach an ESP-AT command port over Bluetooth.

The phone does not talk to stock ESP-AT over Bluetooth by itself. Default ESP-AT accepts AT commands on UART from a host. This sketch is that host:

- BLE Nordic UART toward the phone, advertised as `EspAtBridge`
- Serial2 at 115200 toward the ESP-AT module
- `WHO` answered locally as `WHO ESPAT-BRIDGE 1`
- Other lines forwarded as AT commands ending in CR LF

The app sends `AT+CWJAP` only after it detects `ESPAT-BRIDGE`.

If the ESP-AT module is in passthrough mode, AT commands are treated as data until the host sends a packet that is only `+++`. Wait one second after `+++` before the next AT command.

Do not log the forwarded `AT+CWJAP` line. It contains the Wi-Fi password.
