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
