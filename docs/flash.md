# Primary flash storage

`frank/flash.h` is the `frank_flash` library (`target_link_libraries(fw frank_flash)`), independent of SD/FatFs. It works
with RP2040 (SSI) and RP2350 (QMI). Offsets are relative to `XIP_BASE`.

## Capacity and the writable region

- `frank_flash_probe(mode, &info)` reads the JEDEC manufacturer/type/density.
  `info.bytes` is the physical capacity for standard power-of-two density
  codes. Unknown codes return `FRANK_FLASH_ERR_JEDEC`, not a guessed size.
- `frank_flash_size()` is the usable capacity, limited to the build's
  `PICO_FLASH_SIZE_BYTES`, the 16 MiB XIP window and any detected smaller chip.
  Build for the actual flash size to use a larger replacement chip. Probe
  before writing on hardware whose flash size is uncertain.
- `frank_flash_free_offset()` and `frank_flash_free_size()` describe the
  sector-aligned area after the linked image and before the absolute linker
  symbol `__frank_flash_reserve` (an offset, not a pointer to a variable).
  The usual `frank_firmware()` linker scripts define these symbols. No
  writable area is exposed by this API in a `LAUNCHER_KB` image.
- The free area may still contain old user data. The SDK does not allocate
  persistent records or a filesystem there; the firmware owns its layout.
  Regions protected with `__frank_flash_reserve` are not writable through
  this API. The UF2 launcher uses a different layout and writer.

## Operations

`frank_flash_erase` takes a sector-aligned offset and a nonzero multiple of
4096 bytes. `frank_flash_program` takes a page-aligned offset and a nonzero
multiple of 256 bytes. Programming cannot turn a cleared bit back to 1.
`frank_flash_write_sector` compares all 4096 bytes, erases only if required
and programs the whole sector. All three verify by reading back through XIP.
They return `FRANK_FLASH_OK` when changed, `FRANK_FLASH_UNCHANGED` when already
identical, or a negative `frank_flash_result_t`. Multi-chunk writes can be
partially completed on error; a lockout timeout can occur after a write.
There is no power-loss atomicity or wear leveling.

The source buffer must be in internal SRAM (not PSRAM or XIP). A caller
with a file in PSRAM or in flash must first copy a chunk to internal SRAM.
The SDK's flash functions run in RAM; our wrapper restores the previous
SSI BAUDR or QMI read timing/format before returning to XIP. RP2350's SDK
cleans the XIP cache and saves the CS1 configuration. ROM-managed CS1
(FLASH_DEVINFO) is rejected because the ROM can change the RAM device's
protocol; the normal frank-sdk PSRAM implementation does not register CS1.

## Core 1, DMA and interrupts

Calls run on core 0 outside interrupt handlers. With core 1 running,
initialize the SDK's lockout victim on core 1 using `frank_flash_core1_init()`
(or `multicore_lockout_victim_init()`) before calling the API with
`FRANK_FLASH_CORE1_LOCKOUT`. This exclusively uses the SIO FIFO IRQ; there is
no automatic FIFO takeover by `frank_launch_core1()`. A core1 that cannot
respond within 250 ms produces an error instead of starting an unsafe write.
`FRANK_FLASH_CORE1_IDLE` is an explicit promise that core 1 cannot access XIP
or PSRAM for the whole call (e.g. before launching it, in the boot ROM).

The firmware must stop **all DMA or other bus masters accessing XIP or QMI
PSRAM**, before entering either mode. The library cannot infer the ownership
of such transfers. Core1 and interrupts are stopped during each operation;
video/audio may briefly stall. Do not call with a watchdog period too short
for a sector erase/program; the library feeds it between chunks, not inside
ROM routines. Do not call concurrently with raw flash functions or change
clock settings during an operation.

## Hardware example

```
cmake -S examples/flash -B build-flash-m1p1 -G Ninja -DFRANK_BOARD=M1P1
cmake --build build-flash-m1p1
```

Use `M1` (or another RP2350 target) to test QMI. On startup the example only
reads JEDEC and prints the usable range and flash frequency. It then launches
core 1. `~C flash-info~` repeats the probe with lockout. `~C flash-test ERASE~`
**destroys the last sector of the writable area**, tests the operations,
leaves the sector erased and verifies the frequency and that core 1 resumed.
Use a board with no valuable data in that sector. No write is automatic.
