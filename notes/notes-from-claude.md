19th Dec 2026

It's working, and the log explains why the earlier version failed.

**What happened**
- **The filter was the bug:** The reconnect line shows `hid=0` and an empty name. A bonded mouse that wakes up sends a directed advertisement with no service list. My original check, `isAdvertisingService(HID_SERVICE)`, rejected it before the address was ever compared. The address matched all along. `bonded=1` plus the saved-address match is what lets it through now.
- **Reason 531:** It means the remote side terminated the connection. The mouse dropped the link itself, probably because it went idle or slept, and the ESP32 rescanned and reconnected without help. That's the behaviour you want.

**Safe with 12 units**
The relaxed rule accepts any bonded, connectable device, but each ESP32 only holds one bond. Pairing mode calls `deleteAllBonds()` first, so a unit can never reconnect to a neighbour's mouse.

**Small tweaks**
1. Set `DEBUG_SCAN` back to `false`.
2. Directed advertisements are short bursts, so a wider scan window catches them more reliably. Passive scanning transmits nothing, so a larger window doesn't add radio traffic between units. It only costs a little power, plus some Wi-Fi coexistence if you use Wi-Fi. I'd change it to:
   ```cpp
   scan->setInterval(100);
   scan->setWindow(99);
   ```
   This corrects my earlier reason for the low duty cycle. It didn't actually reduce traffic.
3. Click once and see whether you still get repeated lines. A single physical click printing 2 or 3 times would point to duplicate notifications, but if you were clicking repeatedly the log is correct.

**Before rolling out to the other 11**
- Leave a paired unit idle until the mouse sleeps, click, and confirm it reconnects. The log above shows that once, so this just confirms it's repeatable.
- Power-cycle the ESP32 while the mouse is asleep, then click to wake it.
- Set `EraseFlash` to none before the next reflash of unit 1, so its pairing survives.

If you plan to pair units from the same flashed image, you can flash all 12 with this final version first and pair them one at a time afterwards.

===

Here's a `platformio.ini` that mirrors the FlashESP board config, minus the settings that don't matter.

```ini
[env:esp32-s3-n16r8]
; Stock platformio/espressif32 is stuck on Arduino-ESP32 2.x.
; pioarduino gives you core 3.x, which is what current esp32:esp32 uses.
platform = https://github.com/pioarduino/platform-espressif32/releases/download/stable/platform-espressif32.zip
board = esp32-s3-devkitc-1
framework = arduino

; 16 MB flash, PSRAM disabled (so no memory_type override needed)
board_upload.flash_size = 16MB
board_build.partitions = default_16MB.csv

; CDCOnBoot=cdc, DebugLevel=error
build_flags =
    -DARDUINO_USB_MODE=1
    -DARDUINO_USB_CDC_ON_BOOT=1
    -DCORE_DEBUG_LEVEL=1

lib_deps =
    h2zero/NimBLE-Arduino@^2.1.0

monitor_speed = 115200
; upload_port = /dev/ttyACM0
; monitor_port = /dev/ttyACM0
```

**Project layout**

```
project/
  platformio.ini
  src/main.cpp      <- the sketch, renamed from .ino
```

The sketch already has `#include <Arduino.h>` and defines every function before use, so renaming it to `main.cpp` should compile without changes. If you keep it as `.ino` inside `src/`, PlatformIO converts it too.

**Commands**

```bash
pio run                       # build
pio run -t upload             # build and flash
pio device monitor           # serial monitor
pio run -t erase              # erase flash (this wipes the saved pairing)
```

I left out `EraseFlash=all`, so a normal upload keeps the NVS partition and pairing survives re-flashing. I also left out `LoopCore=0` and `EventsCore=0`. The defaults are fine, as I said earlier.

**Alternative: arduino-cli**

Since you already have the FQBN from FlashESP, this reproduces its build exactly:

```bash
arduino-cli core install esp32:esp32
arduino-cli lib install "NimBLE-Arduino"
arduino-cli compile --upload -p /dev/ttyACM0 \
  --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,DebugLevel=error,FlashSize=16M,PSRAM=disabled,UploadMode=cdc" \
  mouse_host/
```

The sketch folder must have the same name as the `.ino` inside it (`mouse_host/mouse_host.ino`).

**Gotchas**
- **Core version:** I don't know which Arduino-ESP32 version FlashESP builds with. If PlatformIO throws API errors that FlashESP didn't, check the core version first. You can pin a specific release in the `platform =` URL.
- **Flashing a board stuck in download mode:** If a board is sitting at `waiting for download` after a BOOT+RESET, a plain RESET returns it to the sketch, and `pio run -t upload` works from either state.
- **Port changes:** The port can change between flashing and running, because the USB device re-enumerates. Setting `upload_port` to a fixed path is only reliable with udev rules, so for 12 units it's easier to leave it auto-detected and flash one at a time.

