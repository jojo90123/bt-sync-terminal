# Wi-Fi credential proposal and audit

**App:** BT Sync Terminal (`com.cctech.btsyncterminal`), version 1.1.5 (`versionCode` 7)  
**Status:** proposal only. No app code, firmware, Gradle files, or version numbers are changed by this document.  
**Audience:** Jolian, before any implementation.  
**Date:** 31 December 2026

This note has two parts. Part A proposes a Wi-Fi credential feature. Part B audits the app and every firmware sketch in this repository, and says which boards can change Wi-Fi over the live Bluetooth link.

The GitHub Pages repository `jojo90123/bt-sync-terminal` is a separate site. It currently holds the privacy page, the user guide, and a demo. It has no `docs/` folder. This file lives in the app repository at `docs/wifi-credentials-proposal.md`. A copy was not added to the Pages repository from this workspace, because that repository is not writable here. The hosted `privacy/` and `guide/` pages were left unchanged.

---

## Part A. Proposal

### Shared rules for every section

- The password is typed on the phone, sent only to the board the user picked, over the Bluetooth link that is already open, and then cleared from the form.
- The password field is masked. A Show control may reveal it while the form is open.
- The terminal log, the saved command list, and command history must never store the password. Replace it with `********` in both text view and hex view.
- The app has no account and no server. Wi-Fi credentials stay on the phone and on the board. They are not sent to C&C TECH.
- Clock-sync commands `T`, `D`, `A`, `U`, and `Z` keep their current meaning. A Wi-Fi session pauses time push and automatic replies for that one device, then restores them.
- If detection is unsure, the app asks the user to pick the board type. It does not guess and send a password.

### 1. Auto board detection

#### What the app can already see

Verified in code:

- Classic connections use RFCOMM SPP (`BluetoothConnector`, UUID `00001101-0000-1000-8000-00805F9B34FB`), with a fallback to RFCOMM channel 1. That path is how HC-05, HC-06, and an ESP32 Classic serial sketch are reached.
- BLE connections accept Nordic UART (`6E400001-B5A3-F393-E0A9-E50E24DCCA9E`, write `6E400002-...`, notify `6E400003-...`) or HM-10/HM-19 (`FFE0` / `FFE1`). `BleLink` records the profile as `Nordic UART` or `HM-10` and shows it in the connection status.
- There is no USB serial transport. `SavedDevice.Transport` is only `CLASSIC` or `BLE`. The manifest declares Bluetooth hardware and does not declare USB host.

The GATT profile is a transport hint. It is not a board identity. An ESP32 custom sketch can advertise Nordic UART. An HM-10 only proves that a BLE serial bridge is present. The Arduino behind that bridge may or may not have Wi-Fi.

#### What vendor documentation says

- ESP-AT is a slave firmware. The host normally sends AT commands on UART, and each command ends with CR LF. Commands are handled one at a time. [What is ESP-AT](https://docs.espressif.com/projects/esp-at/en/latest/esp32/Get_Started/What_is_ESP-AT.html), [AT command set](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/index.html).
- `AT` is the basic attention command. `AT+GMR` returns AT version, SDK version, compile time, and bin version, then `OK`. [Basic AT commands](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/Basic_AT_Commands.html).
- Default ESP-AT firmware supports BLE AT commands. Classic Bluetooth SPP AT commands are not in the default build. [BLE AT commands](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/BLE_AT_Commands.html), [Classic Bluetooth AT commands](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/BT_AT_Commands.html).
- BLE SPP passthrough (`AT+BLESPP`) carries data, not AT commands, until the host sends a packet that is only `+++`. [BLE AT commands](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/BLE_AT_Commands.html).
- HM-10 factory firmware uses service `FFE0` and characteristic `FFE1`. On the data-transmission firmware, AT commands are accepted on UART only while no remote device is connected. After a connection, UART bytes are payload. A bare `AT` while connected can drop the link. [HM-10 datasheet copy](https://people.ece.cornell.edu/land/courses/ece4760/PIC32/uart/HM10/DSD%20TECH%20HM-10%20datasheet.pdf).
- HC-05 is a Bluetooth serial bridge. In data mode it forwards bytes. AT mode is a separate local mode, usually with the key pin high, and is not the phone's SPP session. [HC-05 datasheet copy](https://www.faranux.com/wp-content/uploads/2016/12/Datasheet.pdf).

#### Probing strategy

Run detection only after the user opens **Change Wi-Fi** for one connected device. Do not probe every background reconnect. The original clock answers `OK` to a time push, and that `OK` must not be treated as an ESP-AT reply.

1. Confirm the link is up. If it is not, show **Connect first** and stop.
2. Pause time push and automatic replies for this address only. Use the same pause the terminal already has (`TerminalBridge.setAutoReplyPaused`).
3. Wait 400 ms and discard any bytes that arrive, so a late `A\n` from a request sketch is not read as a probe answer.
4. Classify from facts the app already has, then send at most one safe probe.
5. Stop at the first confident match. If nothing matches within the overall timeout, open manual board selection.

Probe order:

| Step | When | Send | Success | Timeout | On timeout or mismatch |
| --- | --- | --- | --- | --- | --- |
| 1 | BLE and profile is HM-10 (`FFE0`/`FFE1`) | `WHO\n` only. Do not send `AT`. | A line `WHO HM10-WIFI <n>` or `WHO ARDUINO-WIFI <n>` | 1.2 s | Manual selection. Offer **Arduino + HM-10, custom sketch** and **Not a Wi-Fi board**. |
| 2 | BLE and profile is Nordic UART | `WHO\n` | `WHO ESP32-WIFI <n>` | 1.2 s | Go to step 4 only if the user already chose **ESP-AT over BLE**. Otherwise manual selection. The current ESP32 example ignores unknown lines, so silence is expected today. |
| 3 | Classic SPP | `WHO\n` | `WHO ESP32-WIFI <n>`, `WHO ARDUINO-WIFI <n>`, or `WHO ESPAT-BRIDGE <n>` | 1.2 s | Step 4. |
| 4 | Classic SPP, or the user chose ESP-AT | `AT\r\n` | A line that is exactly `OK`, and the link stays up | 1.5 s | Manual selection. Do not send `AT+GMR` yet. |
| 5 | Step 4 returned `OK` | `AT+GMR\r\n` | Any line containing `AT version` or `Bin version`, followed later by `OK` | 2.5 s | If `OK` arrived but `AT+GMR` did not look like ESP-AT, do not classify as ESP-AT. Ask the user. |
| 6 | User says the board is a plain Arduino on USB | Nothing over Bluetooth | USB is not available in this app | — | Explain that this version talks Bluetooth only. |

Overall detection timeout: 6 seconds, including the 400 ms settle. Each probe is sent once. There is no automatic retry, because a second `AT` on an HM-10 path could drop the link.

`AT+GMR` lines can be longer than the 120-character limit in `LineBuffer`. Detection must read raw terminal bytes, or the line limit must be raised before this probe is trusted. That limit is verified in `LineBuffer.kt`. The time-protocol parser can keep the 120-character cap.

#### Coexistence with `T`, `D`, `A`, `U`, and `Z`

- While detection or a Wi-Fi change is running, the phone does not answer `T`, `D`, `A`, `U`, `Z`, `TIME`, `DATE`, `ALL`, `NOW`, `EPOCH`, `UNIX`, `ZONE`, `TZ`, `OFFSET`, or `?` for that device.
- The phone does not push `Thh:mm:ss` during that window.
- Incoming `OK` is ignored by the time protocol today (`TimeProtocol.parseRequest` returns null for `OK`). The Wi-Fi waiter is the only code that may treat `OK` as success, and only while it is waiting for a specific command.
- `WHO` is not a time command. Current firmware will ignore it or print it. That is safe.
- After success, failure, cancel, or timeout, clear the pause and let the next hourly push happen on the normal schedule. Do not send an immediate time push in the same moment as the last AT line.
- Other saved devices keep their own links. The pause is per address.

#### Fallback to manual selection

Show a short list:

- ESP32 with ESP-AT, AT port reachable on this Bluetooth link
- ESP32 with the custom Wi-Fi sketch
- Arduino with HM-10 and a separate Wi-Fi module
- Arduino with HC-05 or HC-06 and a separate Wi-Fi module
- Plain Arduino on USB serial (not available until a USB transport exists)
- This board has no Wi-Fi

Save the choice on the device record so the next visit can skip probing. A **Detect again** button clears the saved choice. If the saved choice and a later probe disagree, trust the user and show both results.

#### Edge cases

- The clock sketch answers `OK` to `Thh:mm:ss`. If push is not paused, step 4 can mis-detect ESP-AT. Pause first.
- An HM-10 data-transmission module that receives `AT` from the phone may disconnect. Never send `AT` on an `FFE0` link unless the user explicitly selects a firmware that documents remote AT, and even then warn that the link may drop.
- ESP-AT in BLE or Classic passthrough mode will not answer `AT` until `+++` returns it to command mode. If the user selected ESP-AT and `AT` times out, offer **Send +++ and try again**, with a one-second guard after `+++`.
- A board that echoes every byte will echo `WHO`. Treat an echo as not a match unless the identity line also arrives.
- Several devices can be connected. Probe only the device on the Wi-Fi screen.
- If the link drops mid-probe, stop, show **Connection lost**, and do not send the password on the next reconnect automatically.

#### Security and privacy

Detection sends `WHO`, and only on a Classic or user-confirmed ESP-AT path, `AT` and `AT+GMR`. Those probes contain no SSID and no password. Version text from `AT+GMR` may be shown in the terminal. It is not uploaded.

#### Effort

About 2 to 3 days for the probe state machine, pause handling, manual fallback, and tests with a silent board, an echoing board, and the current clock sketch.

### 2. Wi-Fi credential prompt

#### UX

Add **Change Wi-Fi** on the device row and on the terminal, enabled only while that device is connected.

The form shows:

- Detected or chosen board type, with **Change**.
- Network name (SSID), up to 32 bytes.
- Password, masked, up to 63 characters for WPA2, or 64 hex digits. Empty password is allowed only when the user marks the network as open.
- Optional: **Remember this network on the phone** (SSID and board slot only).
- **Show password** while the form is open.
- **Send to board** and **Cancel**.

After send, replace the form with a result card: connecting, connected, or failed, plus the board's reason. **Open terminal** shows the redacted exchange.

Do not pre-fill the password from the board. The proposed sketch protocol can list SSIDs and must not return passwords.

#### Edge cases

- SSID or password containing space, comma, quote, backslash, or non-ASCII. The form accepts them. The command builder escapes them for the chosen board. If the board type cannot carry a character, say so before sending.
- Hidden SSID: allow typing the name. Scanning is out of scope for the first version.
- User rotates the phone or leaves the screen: cancel the wait, clear the password field, and do not leave the password in the saved instance state.
- Second tap on **Send** while a command is in flight: ignore it.
- Open network: send an empty password and require the open-network checkbox so an accidental blank password is not sent to a locked network.

#### Security and privacy

- Use `inputType` password, and disable autofill hints that would offer to save the Wi-Fi password into a keyboard or password manager unless Jolian later decides otherwise. Default for this proposal: do not offer the password to autofill.
- `FLAG_SECURE` on the Wi-Fi screen so a screenshot or recents thumbnail does not show a revealed password.
- Clear the password `EditText` on success, failure, cancel, and `onPause`.
- Do not write the password to `SharedPreferences`, the terminal command store, logcat, or a crash log.
- The current terminal stores every sent line in history (`TerminalCommandStore`). The Wi-Fi sender must bypass that history.

#### Effort

About 1 to 2 days for the form, validation, masking, and clearing.

### 3. Per-board command templates

Send one command at a time. Wait for that command's result before the next one. ESP-AT rejects overlapping commands with `busy p...`. [AT command set](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/index.html).

#### ESP-AT

Vendor rules used here:

- Station mode is required before `AT+CWJAP`.
- `AT+CWMODE=1` sets station mode. The setting is stored in NVS when `AT+SYSSTORE=1`.
- `AT+CWJAP="<ssid>","<pwd>"` connects. Password maximum is 64 bytes. Default command timeout is 15 seconds, configurable from 3 to 600 seconds with `jap_timeout`.
- Success prints `WIFI CONNECTED`, `WIFI GOT IP`, and `OK`. Failure prints `+CWJAP:<code>` and `ERROR`.
- `AT+CWAUTOCONN=1` enables connection to the saved AP at power-on. That setting is always stored in flash.
- Strings are quoted. `,`, `"`, and `\` must be escaped as `\,`, `\"`, and `\\`.
- Each AT command must be at most 256 bytes, and must end with CR LF.

Sources: [Wi-Fi AT commands](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/Wi-Fi_AT_Commands.html), [AT command set](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/index.html).

Proposed sequence, each line ending with `\r\n`:

```
AT+CWMODE=1
AT+CWAUTOCONN=1
AT+CWJAP="<escaped-ssid>","<escaped-password>",,,,,,20
```

Use `jap_timeout` 20 so the phone's wait can be 25 seconds and still outlast the board. For an open network send `AT+CWJAP="<escaped-ssid>",""`.

Escape function, applied inside the quotes:

- `\` becomes `\\`
- `"` becomes `\"`
- `,` becomes `\,`

Example from the Espressif guide: SSID `ab\,c` and a password ending in `"\` are sent as `AT+CWJAP="ab\\\,c","0123456789\"\\"`.

If the escaped command would exceed 256 bytes, refuse to send and tell the user the name or password is too long for ESP-AT.

`AT+CWJAP?` may be used after success to show the SSID. Its reply includes the SSID and BSSID, not the password. Still redact the log if a password was sent earlier in the same session.

Stock ESP-AT keeps one station configuration, not a list of profiles. See section 5.

This template works only when the phone's bytes reach the ESP-AT command port. Default ESP-AT expects those bytes on UART from a host MCU, not from the phone. A Bluetooth link reaches that port only if the product bridges Bluetooth to the AT UART, or if the firmware is in AT command mode on that Bluetooth link. The app cannot assume that from the device name.

#### Custom sketch protocol for ESP32, Arduino + HM-10, and Arduino + HC-05/06

The Bluetooth module is only the pipe. The sketch parses lines and talks to Wi-Fi hardware.

Use length-prefixed fields so the password may contain commas, quotes, and backslashes without a second escaping scheme. Lengths are decimal byte counts. Text is UTF-8. Lines end with `\n`.

```
WHO
WSET <slot> <ssidLen>:<ssid> <pwdLen>:<pwd>
WUSE <slot>
WDEL <slot>
WLIST
WSTAT
```

Examples:

```
WHO
WSET 0 7:HomeNet 8:secret12
WSET 1 4:Cafe 0:
WLIST
```

Rules:

- `slot` is 0 to 3.
- SSID length 1 to 32. Password length 0 to 64.
- The parser reads exactly `ssidLen` bytes after the colon, then a space, then `pwdLen` and the password. A newline inside a field is rejected.
- `WLIST` returns SSIDs and slot numbers only.
- `WSTAT` returns the slot in use and whether Wi-Fi is connected. It does not return the password.
- The sketch answers every command. Silence is a failure on the phone.
- Keep each command at or under 120 bytes until the app's line buffer is raised, or raise that buffer for Wi-Fi replies only. `WSET` with a 32-byte SSID and a 63-byte password is longer than 120 bytes, so the sketch and the phone both need a larger line limit. Proposed limit: 180 bytes.

HM-10 notify payloads are often 20 bytes. [HM-10 service notes](https://acoptex.com/uploads/HM10ServicesandCharacteristics.pdf). The phone already reassembles BLE chunks until newline, and the sketch must do the same. The microcontroller guide already requires that reassembly.

#### Plain Arduino USB serial

Same custom protocol, if a later version adds USB serial. This app cannot send it today.

#### Edge cases

- ESP-AT echo is on by default in many setups. The waiter should ignore an echo of the command it just sent, including the escaped password, and must not print that echo.
- If `AT+CWMODE=1` fails, do not send the password.
- If the user cancels during `AT+CWJAP`, stop waiting. The board may still finish the join. The next **Change Wi-Fi** should start with `AT+CWJAP?` or `WSTAT`.
- Do not send `AT+RST` as part of the normal path. A reset drops Bluetooth.

#### Security and privacy

The password exists in the outbound command for the duration of the send. The terminal listener redacts that command before it is drawn or copied. Redaction must cover the escaped ESP-AT form and the length-prefixed custom form. Hex view must redact the password bytes too, otherwise the hex dump reveals the password.

#### Effort

About 2 days for the two builders, escaping, length checks, and unit tests with commas, quotes, backslashes, and a 63-character password.

### 4. Acknowledgement, timeouts, and the terminal

#### What to parse

ESP-AT, from the Wi-Fi command guide:

| Board text | Meaning |
| --- | --- |
| `OK` | This AT command finished successfully. For `AT+CWJAP`, IPv4 is ready. |
| `ERROR` | The command failed. |
| `FAIL` | Treat as failure if it appears. It is not the documented `AT+CWJAP` failure line, but a waiter should not hang on it. |
| `+CWJAP:1` | Connection timeout. |
| `+CWJAP:2` | Wrong password. |
| `+CWJAP:3` | Cannot find the target AP. |
| `+CWJAP:4` | Connection failed. |
| other `+CWJAP:<code>` | Unknown connection error. |
| `WIFI CONNECTED` | Associated. Not final until `OK`. |
| `WIFI GOT IP` | IPv4 address received. Not final until `OK`. |
| `WIFI DISCONNECT` | Station dropped. If this arrives during the wait, show failure. |
| `busy p...` | Previous command still running. Wait and do not send the password again automatically. |

Custom sketch:

| Board text | Meaning |
| --- | --- |
| `ACK WSET <slot>` | Credentials stored and join started or finished, as defined by the sketch. Proposed sketches reply `ACK WSET <slot>` only after `WiFi.status()` is connected, or after the ESP-AT-style join returns. |
| `ACK WUSE <slot>` | That slot is now the active network. |
| `ACK WDEL <slot>` | Slot cleared. |
| `ACK WLIST ...` | SSID list. |
| `ACK WSTAT <slot> <UP or DOWN>` | Current state. |
| `NAK <command> <code>` | Failed. Codes: `1` bad format, `2` join failed, `3` SSID not found, `4` storage failed, `5` no Wi-Fi hardware, `6` slot empty. |

#### Timeouts

| Wait | Duration |
| --- | --- |
| `AT`, `WHO`, `AT+CWMODE`, `AT+CWAUTOCONN`, `WLIST`, `WSTAT`, `WDEL` | 2 s |
| `AT+GMR` | 2.5 s |
| `AT+CWJAP` | 25 s, matching a 20 s board timeout plus margin |
| Custom `WSET` or `WUSE` | 25 s |
| No bytes at all after send | Fail at the same timeout, with **No reply** |

A timeout is a failure. The result card says **No reply from the board** and leaves the previous Wi-Fi state unknown.

#### Terminal display

While the Wi-Fi screen is open, mirror the exchange into the terminal log with the password replaced:

```
TX AT+CWMODE=1
RX OK
TX AT+CWAUTOCONN=1
RX OK
TX AT+CWJAP="HomeNet","********"
RX WIFI CONNECTED
RX WIFI GOT IP
RX OK
```

The result card uses plain language:

- **Connected to HomeNet.**
- **Wrong password.**
- **Network not found.**
- **The board did not answer.**
- **This board has no Wi-Fi radio.**

The raw lines stay visible under the card so a person can compare them with a serial monitor. Copy and share of the terminal log use the redacted text.

#### Edge cases

- `WIFI GOT IP` without `OK` before the timeout is not success.
- `OK` for `AT+CWMODE` is not Wi-Fi success.
- A late reply after timeout is shown in the terminal and does not flip the card to success unless the user taps **Check again**, which sends `AT+CWJAP?` or `WSTAT`.
- Unsolicited `A\n` during the wait is ignored by the waiter and is not answered, because replies are paused.
- The current clock's `OK` is ignored unless the waiter is active. The waiter is active only after the app sent a Wi-Fi command.

#### Security and privacy

Success and failure messages include the SSID and never the password. `+CWJAP:2` is shown as wrong password. The app does not log the password to diagnose that failure.

#### Effort

About 1 to 2 days for the waiter, the result card, and redaction in text and hex views.

### 5. Multiple Wi-Fi profiles

#### What each board can store

**ESP-AT, vendor documentation.** `AT+CWJAP` saves the station configuration in NVS when `AT+SYSSTORE=1`. `AT+CWAUTOCONN=1` reconnects to that saved AP at power-on. The documented station join command takes one SSID. It is not a multi-SSID picker. [Wi-Fi AT commands](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/Wi-Fi_AT_Commands.html), [AT command set](https://docs.espressif.com/projects/esp-at/en/latest/esp32/AT_Command_Set/index.html).

App behavior for ESP-AT: keep several profiles on the phone if the user opts in, and send one `AT+CWJAP` for the profile the user picks. The board itself auto-connects only to the last successful station config. Do not promise on-board multi-SSID roaming for stock ESP-AT.

**ESP32 custom sketch, vendor documentation.** Arduino-ESP32 `WiFiMulti` can hold several APs in RAM and `run()` joins one that is in range. `WiFiMulti` does not by itself persist that list across reboot. [Wi-Fi API](https://docs.espressif.com/projects/arduino-esp32/en/latest/api/wifi.html). Preferences stores key-value pairs in NVS and is the documented replacement for EEPROM on ESP32. Namespace and key names are limited to 15 characters. [Preferences](https://docs.espressif.com/projects/arduino-esp32/en/latest/tutorials/preferences.html).

Proposed ESP32 sketch storage, namespace `wifi` (within the 15-character limit):

- `n` : slot count, 0 to 4
- `s0`..`s3` : SSID
- `p0`..`p3` : password
- `a` : preferred slot

On boot, load the slots into `WiFiMulti`, then call `run()`. `WSET` writes Preferences and updates `WiFiMulti`. Passwords stay in NVS on the ESP32. The phone's `WLIST` never asks for them.

**Arduino or HM-10 or HC-05 setup.** A classic Uno has no Wi-Fi. If a separate Wi-Fi module is added, the AVR sketch can store profiles in EEPROM. Arduino documents 1024 bytes of EEPROM on ATmega328P, 512 bytes on ATmega168 and ATmega8, and 4096 bytes on ATmega2560. A write takes about 3.3 ms, and `EEPROM.put` / `EEPROM.update` avoid rewriting unchanged bytes. [EEPROM library](https://docs.arduino.cc/learn/built-in-libraries/eeprom/).

The ATtiny88 clock in this repository is a poor fit for this table. That board has no Wi-Fi, and the proposal does not put Wi-Fi profiles on the clock.

Proposed EEPROM layout for an Uno-class board, starting at address 0:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 2 | Magic `W` `P` |
| 2 | 1 | Layout version, `1` |
| 3 | 1 | Slot count, 0 to 4 |
| 4 | 1 | Preferred slot |
| 5 | 1 | CRC-8 of the header bytes before this CRC |
| 6 | 100 × 4 | Four slots |

Each 100-byte slot:

| Offset in slot | Size | Field |
| --- | --- | --- |
| 0 | 1 | Flags: bit 0 used, bit 1 open network |
| 1 | 1 | SSID length |
| 2 | 32 | SSID bytes |
| 34 | 1 | Password length |
| 35 | 64 | Password bytes |
| 99 | 1 | CRC-8 of the slot |

Four slots use 6 + 400 = 406 bytes, which fits in 1024 bytes and leaves the rest of EEPROM to the sketch. On boot, if magic or CRC fails, treat the table as empty. `WSET` writes one slot with `EEPROM.put` semantics. `WDEL` clears the used flag and overwrites the password bytes with zero.

The Wi-Fi module's own join command is board-specific. The sketch, not the phone, translates `WSET` into that module's command. The phone only speaks the custom line protocol.

#### App-side profile management

- Per Bluetooth address, store up to four profiles: label, SSID, slot, and board type.
- Store the password on the phone only if the user turns on **Remember password on this phone**. Default is off. If it is on, use Android Keystore-backed encrypted storage, not plain `SharedPreferences`.
- The list shows SSID, slot, and last result. It does not show the password.
- Actions: **Use this network**, **Replace**, **Delete from phone**, **Delete from board** (`WDEL` or, for ESP-AT, a note that the board keeps only the last station config).
- **Use this network** still opens the password prompt unless a remembered password exists. Sending a remembered password still redacts the terminal.
- Deleting the app removes phone-side profiles. It does not erase the board.

#### Edge cases

- Two boards can share an SSID and use different passwords. Profiles are keyed by Bluetooth address, not by SSID alone.
- Slot full: ask which slot to replace.
- ESP-AT user picks a second phone profile: warn that the board will forget the previous station config after the new join succeeds.
- EEPROM CRC failure: show **Board storage was empty or unreadable** after `WLIST`, and do not invent profiles.

#### Security and privacy

Board storage holds the password because the board needs it to reconnect. That copy is on the user's hardware. The phone copy is optional and encrypted. Neither copy is sent off the phone except over the Bluetooth link to that board. `WLIST` and `AT+CWJAP?` are specified so a later screen can show SSIDs without reading passwords back.

#### Effort

About 3 to 4 days for phone-side profile storage, the list screen, and the ESP-AT single-slot warning. Firmware storage is extra and is listed in Part B.

### Privacy policy and Play Data safety

This task does not edit the privacy policy. If the feature is built later, the policy should add a short section:

- The user may type a Wi-Fi network name and password.
- The app sends them over Bluetooth to the board the user selected.
- The password is masked on screen and redacted in the terminal log.
- The developer does not receive the password, the SSID, or the Bluetooth traffic.
- An optional saved password stays in encrypted storage on the phone.

Play Data safety asks what the app collects and shares. Collection means data transmitted off the device to the developer or a third party. A password that stays on the phone and is sent only to the user's own board over Bluetooth is not a developer collection, as long as the app still has no server, no analytics, and no upload of terminal logs. The Data safety form should be reviewed again before release, and the answers should stay **no data collected** only if that remains true. Nearby-device permission text does not need to change for Bluetooth. USB, if added later, would need its own disclosure.

The current in-repo policy is `docs/PRIVACY_POLICY.md`. The hosted policy is `https://jojo90123.github.io/bt-sync-terminal/privacy/`. Neither page is changed by this proposal.

### Effort summary

| Piece | Rough effort |
| --- | --- |
| Detection, pause, manual fallback | 2 to 3 days |
| Credential form | 1 to 2 days |
| Command templates and escaping | 2 days |
| Acknowledgement, timeouts, terminal result | 1 to 2 days |
| Phone-side profiles | 3 to 4 days |
| Firmware sketches in Part B | 4 to 6 days |
| Privacy text and a Data safety review, later | half a day |

These are engineering estimates for someone who already knows this app. They are not a release date.

---

## Part B. Audit

### How to read this audit

**Verified in code** means the statement was checked in this repository's Kotlin, manifest, or `.ino` files.

**Vendor documentation** means the statement comes from Espressif, Arduino, or module documentation, and was not demonstrated by a sketch in this repository.

The app version audited is 1.1.5. The firmware files audited are:

- `firmware/clock/clock.ino`
- `firmware/examples/hc05_request/hc05_request.ino`
- `firmware/examples/esp32_ble_time/esp32_ble_time.ino`

The docs mention those same three sketches (`README.md`, `docs/MICROCONTROLLER_GUIDE.md`, `docs/USER_GUIDE.md`). There is no ESP-AT example, no HM-10 sketch, and no USB serial sketch in the repository.

### App codebase

#### Connection types — verified in code

| Item | What is there |
| --- | --- |
| Classic Bluetooth | `ClassicLink` + `BluetoothConnector`. SPP UUID, channel-1 fallback. Used for HC-05, HC-06, and ESP32 SPP. |
| BLE | `BleLink` + `BleUart`. Nordic UART or HM-10/HM-19. Status text includes the profile name. |
| USB serial | Not present. No `UsbManager`, no USB permission, no USB transport. |
| Several devices | `ClockSyncService` keeps a link per saved device. |
| Terminal sharing | `TerminalBridge` lets the terminal send raw bytes on the link the service already owns. |

#### Command sending — verified in code

- The time service sends ASCII replies and optional `Thh:mm:ss` pushes.
- The terminal sends whatever the user types, as ISO-8859-1, or as hex, with a chosen line ending: none, LF, CR, or CRLF. Default ending is LF.
- BLE writes are split to the negotiated MTU. The default payload is 20 bytes until a larger MTU is granted. The clock and the examples must reassemble lines. The ESP32 example does that. The HM-10 path uses the same reassembly on the phone.
- There is no command template, no escaping helper, and no Wi-Fi screen.
- Saved terminal commands and history are plain strings in `SharedPreferences` named `clock_sync_terminal`. Anything typed in the terminal today, including a password, can be stored in history and shown again.

#### Response parsing — verified in code

- `LineBuffer` splits on `\n`, `\r`, or `\r\n`, drops empty lines, and discards a line longer than 120 characters.
- `TimeProtocol.parseRequest` accepts `T`/`TIME`/`?`, `D`/`DATE`, `A`/`ALL`/`NOW`, `U`/`EPOCH`/`UNIX`, and `Z`/`ZONE`/`TZ`/`OFFSET`.
- `OK` is not a request. A line such as `T22:35:07` is not a request. Unknown lines are ignored. The phone does not parse `ERROR`, `FAIL`, `+CWJAP`, `ACK`, or `NAK`.
- Classic links remember `OK` only as the clock's answer to a time push, so the service can push once more if that answer never comes. BLE links do not use that `OK` retry.
- The terminal shows raw TX and RX bytes. It does not redact anything.
- **Pause auto-replies** stops answers and pushes for the selected terminal device only, and clears when the terminal closes.

#### Other relevant facts — verified in code

- Push starts about 200 ms after the link is ready (`LINK_SETTLE_MS`).
- A Classic push that gets no `OK` is retried once after 3 seconds (`OK_WAIT_MS`).
- Device records store name, address, transport, push flag, and last request. They do not store a board type or a Wi-Fi profile.
- The privacy policy in `docs/PRIVACY_POLICY.md` says the app has no server and keeps Bluetooth names and addresses on the phone. It does not mention Wi-Fi passwords, because the app does not handle them today.

### Firmware audit

#### `firmware/clock/clock.ino` — verified in code

- Board named in the sketch: MH-Tiny, ATtiny88, HC-05 or HC-06 on SoftwareSerial at 9600.
- It waits for `Thh:mm:ss\n`, shows `HH.MM`, and replies `OK\n`.
- It does not parse `T`, `D`, `A`, `U`, `Z`, `AT`, or any Wi-Fi command.
- It has no Wi-Fi code, no EEPROM Wi-Fi table, and no identity reply.

Wi-Fi credentials cannot be changed over this Bluetooth link. The sketch has nowhere to put them, and the hardware named in the sketch has no Wi-Fi radio. Changing the clock's behavior requires a reflash, and a reflash still would not add Wi-Fi to an ATtiny88 plus HC-05.

#### `firmware/examples/hc05_request/hc05_request.ino` — verified in code

- Arduino Uno, Nano, or Mega, HC-05 or HC-06 on SoftwareSerial pins 2 and 3, 9600 baud.
- Every 10 seconds it sends `A\n`.
- It reads a reply and, if the line starts with `A`, parses the date, time, zone, and epoch and prints them on USB `Serial`.
- Any other line is printed and otherwise ignored. There is no `WHO`, no `WSET`, no ACK, and no Wi-Fi library.

Over the live HC-05 link, the phone can already send bytes to this sketch. The sketch will not store or apply Wi-Fi credentials. A credential change needs a sketch update, and the Uno needs Wi-Fi hardware it does not have in this example. USB `Serial` on this sketch is a debug print, and the phone app cannot open that USB port.

#### `firmware/examples/esp32_ble_time/esp32_ble_time.ino` — verified in code

- ESP32 or ESP32-C3 on Arduino-ESP32, Nordic UART, advertised name `ClockClient`.
- It notifies `A\n` every 10 seconds while connected.
- Bytes written by the phone are collected until CR or LF. A line longer than 79 characters is dropped (`line[80]`).
- A complete line is printed on USB `Serial` at 115200 and then discarded.
- The sketch includes BLE headers only. It does not include `WiFi.h` or `Preferences.h`, and it never calls `WiFi.begin`.

The ESP32 chip can use Wi-Fi and BLE together, but this sketch does not. Credentials sent over the current BLE link are printed on the USB serial monitor and then lost. They are not saved, and they are not applied at boot. A sketch update can change that. A reflash of the current sketch cannot, because the current sketch has no Wi-Fi logic.

#### Docs-only mentions — verified in docs

`docs/MICROCONTROLLER_GUIDE.md` describes HC-05/HC-06 wiring, the clock sketch, the ESP32 BLE example, and HM-10/HM-19 UUIDs. It does not include an HM-10 `.ino` file. HM-10 support in the product is the phone's GATT client, plus wiring notes. There is no HM-10 firmware in the repository to update until a sketch is added.

### Can credentials change live?

"Live" means: the Bluetooth connection the app already uses stays up, the user types a new SSID and password, and the board applies them without a USB reflash and without a boot-only serial menu.

| Board type | Live over the active Bluetooth link? | Why |
| --- | --- | --- |
| ESP32 with ESP-AT | Only if this Bluetooth link reaches the AT command port. Not possible with the sketches in this repository. | No ESP-AT firmware is in the repo. Vendor docs say ESP-AT normally takes AT commands on UART from a host MCU. BLE or Classic passthrough carries data, not AT commands, until `+++`. If a product does bridge Bluetooth to the AT UART, `AT+CWJAP` can change the station live, and `AT+CWAUTOCONN` controls the next boot. That bridge is a product design, not something this app can detect from the name `ESP32`. |
| ESP32 with a custom Arduino sketch | Not with the sketch in this repository. Yes, after a sketch update, over the same BLE link. | The chip has Wi-Fi. `esp32_ble_time.ino` only prints received lines. After an update, `WSET` can join immediately and save to NVS for the next boot. Wi-Fi and BLE share one 2.4 GHz radio, so the BLE link can slow down or drop during the join. |
| Arduino + HM-10 | Not with anything in this repository. Yes, after a new sketch, and only if the Arduino also has Wi-Fi hardware. | HM-10 is a BLE serial bridge. The phone already talks to `FFE0`/`FFE1`. The bytes reach the Arduino UART. No HM-10 sketch is in the repo. HM-10 has no Wi-Fi radio. Sending `AT` to the HM-10 over the live link is the wrong tool, and on data-transmission firmware it can disconnect. |
| Arduino + HC-05/HC-06 | Not with the sketches in this repository. Yes, after a sketch update, and only if the Arduino also has Wi-Fi hardware. | HC-05 and HC-06 are Bluetooth serial bridges. The current sketches ignore Wi-Fi commands. The modules have no Wi-Fi radio. The live SPP link can carry `WSET` once a sketch listens for it. |
| Plain Arduino USB serial | Not from this app. | The app has no USB serial connection. The HC-05 example uses USB serial only as a local monitor. A plain Uno also has no Wi-Fi radio. Credentials could be typed on USB at boot or written by a reflash only after a future USB feature and a Wi-Fi module. |

### Hardware facts

Verified in this repository:

- The clock example is an ATtiny88 with an HC-05 or HC-06 and a 4-digit display.
- The request example is a classic Arduino with an HC-05 or HC-06.
- The ESP32 example uses the ESP32 BLE radio and does not start Wi-Fi.
- The phone can connect to HM-10 GATT, but the repository has no HM-10 sketch.

From vendor documentation, not from a measurement in this repo:

- HM-10 is a Bluetooth 4.0 BLE UART module. Its datasheet lists Bluetooth, UART, and AT configuration. It does not list Wi-Fi. [HM-10 datasheet copy](https://people.ece.cornell.edu/land/courses/ece4760/PIC32/uart/HM10/DSD%20TECH%20HM-10%20datasheet.pdf).
- HC-05 is a Bluetooth 2.0+EDR serial module with UART. Its datasheet does not list Wi-Fi. [HC-05 datasheet copy](https://www.faranux.com/wp-content/uploads/2016/12/Datasheet.pdf).
- A classic Arduino therefore needs a separate Wi-Fi module or a different board, such as an ESP32, before any credential command can join a network.
- ESP32 has one 2.4 GHz RF path shared by Wi-Fi and Bluetooth. The radios take turns. Station connected plus BLE connected is a supported coexistence case, with time divided between them. SoftAP connected plus Bluetooth is supported with unstable performance. [ESP-IDF RF coexistence](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-guides/coexist.html).
- Practical limit for this feature: keep the ESP32 in station mode while the phone is connected over BLE or Classic Bluetooth. Expect slower BLE writes during the Wi-Fi scan and join. Do not start SoftAP provisioning while the phone link must stay reliable. If the join drops the Bluetooth link, the app should reconnect and then ask `WSTAT` or `AT+CWJAP?` rather than sending the password again on its own.

### Firmware gaps and proposed sketch changes

These sketches are proposals. They are not added to `firmware/` by this document.

#### Gap 1. `firmware/clock/clock.ino`

No Wi-Fi change is possible on this hardware. Do not extend the ATtiny88 clock sketch for Wi-Fi.

Proposed note for a later firmware README, not a code change now: this clock stays a time display. Wi-Fi setup belongs on a board that has a Wi-Fi radio.

#### Gap 2. `firmware/examples/esp32_ble_time/esp32_ble_time.ino`

The sketch drops every phone line after printing it, uses a 79-character line cap, and never starts Wi-Fi.

Proposed replacement behavior, still keeping the `A\n` time request:

```cpp
// Add to the ESP32 BLE time example. Proposal only.
#include <WiFi.h>
#include <WiFiMulti.h>
#include <Preferences.h>

// In the line handler, after a full line arrives:
//   WHO        -> notify "WHO ESP32-WIFI 1\n"
//   WSET ...   -> parse length-prefixed SSID and password, save slot, join
//   WLIST      -> notify SSIDs only
//   WSTAT      -> notify "ACK WSTAT <slot> UP" or "DOWN"
//   WDEL <n>   -> clear that Preferences slot
//   WUSE <n>   -> join that slot
//   A / T / D / U / Z stay requests for the phone, unchanged
//
// Raise the line buffer from 80 to 180.
// On boot: Preferences namespace "wifi", load slots into WiFiMulti, WiFiMulti.run().
// Reply ACK only after WiFi.status() == WL_CONNECTED, else NAK WSET 2.
// Never notify the password back to the phone.
// Keep BLE advertising after a Wi-Fi join. If BLE drops, start advertising again.
```

Also document that USB `Serial` must not print the password. Print the SSID and `ACK` or `NAK` only.

#### Gap 3. New sketch: Arduino + HM-10 + a Wi-Fi module

There is no HM-10 sketch to patch. A new example is required, for example `firmware/examples/hm10_wifi/hm10_wifi.ino`.

Proposed behavior:

```cpp
// Proposal only. HM-10 on SoftwareSerial, Wi-Fi module on the other UART.
// Phone writes FFE1. HM-10 forwards those bytes to the Arduino.
// Parse the same WHO / WSET / WLIST / WSTAT / WDEL / WUSE lines.
// Answer "WHO HM10-WIFI 1".
// Store four slots in the EEPROM layout in Part A.
// Translate a stored slot into the Wi-Fi module's join command.
// Reply ACK or NAK on the HM-10 UART. Do not echo the password.
// Keep answering the existing time flow: the phone still replies to "A".
// Do not send AT commands to the HM-10 from the sketch while the phone is connected.
```

The Wi-Fi module model has to be chosen first. An ESP-01 on AT firmware is one option. An Arduino board with built-in Wi-Fi is another. The phone protocol stays the same either way.

#### Gap 4. `firmware/examples/hc05_request/hc05_request.ino`

The sketch ignores every line that does not start with `A`, and the Uno has no Wi-Fi.

Proposed change, only together with added Wi-Fi hardware:

```cpp
// Proposal only. Keep sending "A\n" every 10 seconds.
// Also read lines from the HC-05.
// If the line is WHO, WSET, WLIST, WSTAT, WDEL, or WUSE, handle it
// with the same parser and EEPROM table as the HM-10 sketch.
// Answer "WHO ARDUINO-WIFI 1".
// Leave lines that start with A, T, D, U, or Z as time replies from the phone.
// Do not print the password on USB Serial.
```

HC-06 can use the same sketch. The phone already treats both as Classic SPP.

#### Gap 5. ESP-AT bridge example

There is no ESP-AT sketch or wiring note. If Jolian wants the `AT+CWJAP` template, add `firmware/examples/esp32_espat_bridge/README.md` that states the exact condition: phone Bluetooth bytes must arrive on the ESP-AT UART in command mode, lines must end with CR LF, and passthrough mode must be exited with `+++` before `AT`.

A small ESP32 Arduino sketch can be the Bluetooth side of that bridge:

```cpp
// Proposal only. ESP32 speaks Nordic UART or Classic SPP to the phone
// and forwards bytes to a second UART wired to an ESP-AT module.
// Answer "WHO ESPAT-BRIDGE 1" locally, then forward AT lines unchanged.
// Do not log the forwarded AT+CWJAP line.
```

Without that bridge, the app should not offer the ESP-AT template for a Bluetooth device.

#### Gap 6. Plain Arduino USB serial

No phone support and no sketch. A later USB serial feature would reuse the custom line protocol. Until then, the Wi-Fi screen should say USB serial is not available.

#### Gap 7. Line length on every new sketch

Current ESP32 example drops lines at 79 characters. Current phone parser drops lines at 120 characters. `WSET` and `AT+GMR` need a larger buffer on both sides. Proposed sketch buffer: 180 bytes.

### Summary table

| Board type | In this repo today | Live Wi-Fi change over the current Bluetooth link | After the proposed sketch update | Boot behavior | Reflash required for a credential change today | Main limit |
| --- | --- | --- | --- | --- | --- | --- |
| ESP32 ESP-AT | No example | No, unless a Bluetooth-to-AT bridge already exists outside this repo | Yes, if the bridge forwards AT command mode | `AT+CWAUTOCONN` can join the last saved AP | Yes, or a local UART AT session, because the app has no path to ESP-AT | One saved station config. AT port is UART by default. BLE and Wi-Fi share the radio. |
| ESP32 custom Arduino sketch | `esp32_ble_time.ino` | No. Lines are printed and discarded. | Yes, over Nordic UART, with `WSET` and NVS | Sketch can reload Preferences and `WiFiMulti` | Yes | Sketch update required. Coexistence can disturb BLE during the join. |
| Arduino + HM-10 | Phone supports `FFE0`/`FFE1`. No sketch. | No | Yes, if the Arduino has a separate Wi-Fi module | EEPROM table can rejoin on boot | Yes, and hardware must be added | HM-10 has no Wi-Fi. Do not probe the module with `AT` while connected. |
| Arduino + HC-05/HC-06 | `clock.ino`, `hc05_request.ino` | No | Yes for a new or updated request sketch with separate Wi-Fi hardware. No for the ATtiny88 clock. | EEPROM table on an Uno-class board | Yes | HC-05/HC-06 have no Wi-Fi. The clock MCU is the wrong board for this feature. |
| Plain Arduino USB serial | USB `Serial` is debug only | No USB path in the app | Not until USB serial is added | Depends on a future sketch | A reflash or a local serial monitor, and only with Wi-Fi hardware | App transports are Classic Bluetooth and BLE only. |

### What was verified in code, and what was not

Verified in code:

- Classic SPP and BLE UART are the only transports.
- Nordic UART and HM-10 are detected by GATT UUID, and the profile name is shown.
- Time commands and replies match `T`, `D`, `A`, `U`, and `Z`.
- Unknown lines are ignored. `OK` is not treated as a time request.
- The terminal can send arbitrary bytes and shows unredacted TX and RX.
- Terminal history can store sent lines.
- Line assembly stops at 120 characters in the app and at 79 characters in the ESP32 example.
- All three sketches lack Wi-Fi join, Wi-Fi storage, and a `WHO` reply.
- The clock answers `OK` to `Thh:mm:ss` and does nothing else with the link.

Not verified in code, taken from vendor documentation:

- ESP-AT command spelling, escaping, 256-byte limit, CR LF ending, `+CWJAP` error codes, NVS save, and `AT+CWAUTOCONN`.
- ESP-AT default UART host interface, and BLE or Classic passthrough behavior.
- HM-10 `FFE0`/`FFE1`, and the rule that data-transmission firmware accepts AT on UART only while disconnected.
- HC-05 and HM-10 having no Wi-Fi radio.
- ESP32 Wi-Fi and Bluetooth coexistence limits.
- Arduino EEPROM sizes and `WiFiMulti` / Preferences behavior.

No board was flashed or joined to Wi-Fi for this audit. The live-change column is a reading of the source and the cited documents.

---

## Phased implementation plan

Do these in order. Each phase leaves clock sync working.

1. **Decision.** Jolian answers the open questions below. No code until the board list and the ESP-AT bridge question are settled.
2. **Safety rails.** Pause push and replies during a Wi-Fi session. Redact secrets in the terminal. Stop storing Wi-Fi lines in command history. Raise the Wi-Fi line limit. Clock sync stays the default outside that session.
3. **Detection and manual choice.** `WHO` probe, Classic `AT` / `AT+GMR` only when safe, HM-10 path that never sends `AT`, and a saved board type.
4. **Credential form.** Masked password, open-network checkbox, clear-on-exit, result card.
5. **Custom protocol on ESP32.** Update `esp32_ble_time.ino`, join one network, save it in Preferences, reply `ACK` or `NAK`.
6. **Profiles.** Phone list, optional encrypted remembered password, ESP32 `WiFiMulti` plus Preferences, and the ESP-AT warning that the module keeps one station config.
7. **Arduino Wi-Fi sketches.** Only after a Wi-Fi module is chosen. Add the HM-10 example and update the HC-05 request example. Leave the ATtiny88 clock unchanged.
8. **ESP-AT template.** Only if a real Bluetooth-to-AT bridge exists. Then send `AT+CWMODE`, `AT+CWAUTOCONN`, and `AT+CWJAP`, and parse `OK`, `ERROR`, and `+CWJAP:<code>`.
9. **Policy review.** Update the privacy policy and re-check Play Data safety. Do not publish those pages until the feature actually ships.
10. **USB serial.** Separate later project. Not part of the first Wi-Fi release.

## Open questions for Jolian

1. Which boards must the first release support: ESP32 custom sketch only, or also Arduino plus a Wi-Fi module?
2. Which Wi-Fi module should an Uno or Nano use, if Arduino support is in scope? The phone protocol can stay the same, but the sketch cannot.
3. Do you have an ESP32 that the phone can reach over Bluetooth while that same chip, or a second chip, is in ESP-AT command mode? If not, the `AT+CWJAP` template should wait.
4. Should the phone remember Wi-Fi passwords, or should every change require typing the password again? The safer default is to type it again.
5. Is four saved networks per board enough?
6. Should a failed join leave the previous network in place? The proposal says yes.
7. May the ESP32 drop the BLE link during a join if it reconnects and reports `WSTAT` afterward, or must the link stay up for the whole join?
8. Should **Change Wi-Fi** be hidden for devices whose saved type is **no Wi-Fi**, including the ATtiny88 clock?
9. After the feature ships, do you want the privacy policy updated in the app repository only, or also on the GitHub Pages privacy page? This proposal does not change either page.
10. Is USB serial wanted later for a plain Arduino on a cable, or is Bluetooth the only transport this app should ever use?
