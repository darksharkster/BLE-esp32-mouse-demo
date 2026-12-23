# ESP32-S3 BLE Mouse Host

Demo code that turns an ESP32-S3 into a Bluetooth Low Energy (BLE) host for a single BLE mouse. The board pairs with one mouse, remembers it, reconnects to it automatically and runs a C++ function for each button press.

One ESP32 talks to one mouse, so several units can run side by side.

## Requirements

- An ESP32-S3 board with a BOOT button on GPIO0
- A **BLE** mouse (Bluetooth Classic mice and 2.4 GHz dongle mice will not work)
- Arduino framework for ESP32
- [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) 2.x (by h2zero)

`Preferences`, used to store the mouse address, ships with the ESP32 Arduino core.

## Getting started

1. Install NimBLE-Arduino 2.x.
2. Build and flash the sketch to the ESP32-S3.
3. Open the serial monitor at **115200 baud**. If your board uses the S3's native USB port and you see no output, enable *USB CDC On Boot*.
4. Pair a mouse as described below.

## Pairing

Pair one unit at a time.

1. Put only the mouse for this unit in pairing mode and hold it within a few cm of the ESP32.
2. Press **RESET** on its own, **without** holding BOOT.
3. When `Hold BOOT now (within 5 s)...` appears, press and hold **BOOT** for about 1 second.
4. Release BOOT when `PAIRING MODE` appears.
5. Wait for `Paired and saved`.

A successful pairing prints these messages, among others:

```
PAIRING MODE: hold the mouse (in pairing mode) right next to the ESP32
Scanning (pairing)...
Pairing candidate: <address> rssi=<value> name=<name>
Connected
Subscribed to boot mouse report
Paired and saved: <address>. Normal mode from now on.
```

Mice without a boot report show `Subscribed to N report characteristic(s)` instead.

**Do not hold BOOT while pressing RESET.** That puts the chip into download mode and the sketch will not run.

Entering pairing mode deletes all existing BLE bonds. Pairing mode has no timeout: it keeps scanning until it succeeds or you reset the board.

## Normal operation

On every startup the sketch waits 5 seconds for a BOOT press, then scans for the saved mouse in 30-second bursts. If the mouse disconnects, scanning resumes.

## Adding your own actions

Edit the handlers in the `YOUR ACTIONS GO HERE` section:

| Function | Called when | Default behaviour |
|---|---|---|
| `onLeftClick()` | Left button pressed | Prints `LEFT click` |
| `onRightClick()` | Right button pressed | Prints `RIGHT click` |
| `onMiddleClick()` | Middle button pressed | Prints `MIDDLE click` |
| `onSideButton(n)` | Side button 1 or 2 pressed | Prints `SIDE button n` |
| `onButtonRelease(mask)` | Any button released | Nothing |
| `onMove(dx, dy)` | Mouse moved (needs `USE_MOTION`) | Nothing |
| `onScroll(w)` | Wheel turned (needs `USE_MOTION`) | Prints `scroll w` |

The handlers run from `loop()`, not from the BLE task. Long blocking work will still delay later events and reconnection.

## Configuration

| Constant | Default | Purpose |
|---|---|---|
| `PAIR_BUTTON_PIN` | `0` | GPIO of the pairing button |
| `PAIR_RSSI_MIN` | `-50` | Minimum signal strength (dBm) for a pairing candidate |
| `USE_MOTION` | `false` | Queue movement and scroll events |
| `DEBUG_RAW` | `false` | Print raw report-protocol data |
| `DEBUG_SCAN` | `true` | In normal mode, print nearby advertisers stronger than -55 dBm |

Set `DEBUG_SCAN` to `false` to reduce serial noise.

## How it works

1. A passive BLE scan looks for the HID service (`0x1812`) when pairing, or for the saved or bonded mouse in normal mode.
2. The ESP32 connects and bonds using "Just Works" pairing (no passkey, no MITM protection).
3. It requests HID Boot Protocol and subscribes to the boot mouse report (`0x2A33`). If that is unavailable, it subscribes to the generic input reports (`0x2A4D`).
4. The notification callback places events on a FreeRTOS queue, which `loop()` processes.
5. After a successful pairing, the mouse address is saved in non-volatile storage (namespace `mouse`, key `addr`).

## Limitations

- Report layouts vary between mice. In the fallback mode, the first byte is assumed to hold the buttons, and movement and scroll are read only from 4-byte reports.
- Side buttons and the scroll wheel may not be reported in Boot Protocol, depending on the mouse.

## Troubleshooting

| Symptom | Things to try |
|---|---|
| No `Pairing candidate` line | Confirm the mouse is in pairing mode and very close. Lower `PAIR_RSSI_MIN` (for example to `-60`), or change `scan->setActiveScan(false)` to `true`. |
| `Security/bonding failed` | Put the mouse back in pairing mode and pair again. |
| Saved mouse no longer connects | Pair again. This is also needed after an interrupted pairing attempt, because the old bonds have already been deleted. |
| Buttons do nothing or are wrong | Set `DEBUG_RAW` to `true` and check the report bytes (fallback mode only). |
