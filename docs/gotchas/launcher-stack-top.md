# A launcher boots on the firmware's stack: keep the top of RAM clear

**Symptom.** A firmware flashed from murmulator-os2's file manager ("flash and run .uf2") never starts: MOS2 comes back every time. The same image starts from frank-kickstart and from BOOTSEL.

**Cause.** MOS2 writes the image with the reset vector of sector 0 patched to its own, keeps the original sector 0 at the end of the flash, and boots on the firmware's *initial stack pointer* (the first word of sector 0: `__StackTop`). Its "start the firmware" word lives in the last 8 bytes of RAM (0x2007FFF8); the launcher's startup pushes onto the firmware's stack before it reads the word. With frank-sdk's stack top at 0x20080000 the pushes erased it. frank-kickstart replaces the stack pointer with its own and uses the watchdog scratch registers, so it never saw this.

**Fix.** `ld/memmap_frank.ld` keeps the last 256 bytes of RAM out of `STACK_RAM` (`32k - 256`), so `__StackTop` is 0x2007FF00. A firmware with its own linker script must do the same, and size `.stack_dummy` from `LENGTH(STACK_RAM)`, not a literal. Nothing else is needed for kickstart or MOS2: both jump to the saved sector 0's reset vector with the firmware's vector table at 0x10000000.

**Found in:** frank-carma (2026-12-07), from MOS2's `src/app.c` and `main.cpp` and the image's sector 0.
