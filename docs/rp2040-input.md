# RP2040 UAT: PS/2, NES and native USB HID

Standalone test, no video, storage or audio. The existing input API and
board pin definitions are used. PIO-USB remains disabled on RP2040.

```powershell
python tools/build_rp2040_uat.py --input
python tools/build_rp2040_uat.py --input-usb
```

The first builds `*-input.uf2` (USB CDC console, no USB host). The second
builds `*-input-usb.uf2` (native USB host, UART console). Both sets include
M1P1, M2P1, PCP1 (`PCp1` prefix), and Z0P1. Native host takes the USB port,
so use a 3.3 V USB-to-UART adapter with a common ground, TX/RX crossed,
115200 baud, 8N1. Wired inputs are deliberately not initialized in that
variant: UART shares pins with PS/2 on M1P1/M2P1/PCP1, NES on Z0P1.

| Board | PS/2 keyboard CLK/DATA | PS/2 mouse CLK/DATA | NES CLK/LATCH/DATA1/DATA2 | UART TX/RX |
|---|---|---|---|---|
| M1P1 | 0/1 | — | 14/15/16/— | 0/1 |
| M2P1 | 2/3 | 0/1 | 20/21/26/27 | 0/1 |
| PCP1 | 0/1 | 2/3 | 8/9/20/21 | 0/1 |
| Z0P1 | 0/1 | — | 4/5/6/7 | 4/5 |

Live events are printed by default. `~C events off~` disables event logging
without stopping polling; `~C events on~` enables it. `~C keys~` reports
connected USB devices, keyboard events and held keys. `~C stat~` adds mouse
and pad event counts, totals, buttons and separate NES1/NES2/USB states.

* Press/release letters, arrows, modifiers, and extended keys; verify HID
  usages, up/down and modifier state. Hold a key and check `keys`.
* With a PS/2 mouse connected at boot (where supported), move, click and
  scroll. Verify deltas and button changes; the existing 150 ms PS/2
  button-release failsafe is unchanged and long drag behavior is deferred.
* Verify each NES port independently, then both simultaneously. The second
  port now samples its adjacent data GPIO in the same PIO state machine.
  Only the original eight-button NES protocol is tested; extra SNES
  buttons are outside this checkpoint.
* Native USB: connect keyboard, mouse, and HID pad, then repeat through a
  hub if available. Unplug/replug and verify enumeration and releases.
  `stat` shows analog pad axes and buttons. Do not expect CDC in this image.

Record exact UF2 name and boot log, event samples, PASS/FAIL per device;
absent hardware is NOT TESTED. PIO-USB, concurrent video/I2S/input, Wii,
and launcher are separate checkpoints.
