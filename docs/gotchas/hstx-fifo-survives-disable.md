# Turning the HSTX off does not empty its FIFO

**Symptom.** HDMI lost for good after a graphics mode ends (frank-dev: gfx.c's 800x600, 4 bits, a PSRAM buffer); the firmware runs on. `~C video~`: resyncs and late IRQs climbing by hundreds a second, frames at 4x the rate.

**Cause.** A resync or a mode change aborts both line DMA channels mid-line and clears CSR.EN. The words already in the HSTX FIFO stay there; started again, the HSTX reads leftover pixel data as commands: lines of any length, a frame too short, another resync, the same junk again. It sustains itself once it starts.

**Fix.** In the resync, reset the HSTX block (RESETS_RESET_HSTX) with the DMA stopped, then write back its registers (CSR, BIT0..7, EXPAND_SHIFT, EXPAND_TMDS): drivers/video/hstx/psx_video.c hstx_resync.

**Found in:** frank-dev.
