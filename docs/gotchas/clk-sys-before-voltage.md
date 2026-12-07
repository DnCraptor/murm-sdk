# A reset can keep the clocks: lower the voltage only off the PLL

**Symptom.** After a reset the firmware faults in its first steps (an instruction bus error, a bus error at a nonsense address), now and then or every time; a power cycle boots fine. Seen when the firmware before ran at a higher voltage than 1.10 V (frank-dev launching frank-wolf3d at 378 MHz and 1.30 V, then a reset).

**Cause.** A reset that does not reset the clocks (the debugger's SYSRESETREQ, perhaps others) leaves clk_sys on the PLL at the last firmware's speed, and the regulator keeps its voltage through every reset but a power cycle. frank-sdk's first initialiser set the voltage back to 1.10 V at once: at 378 MHz, too low.

**Fix.** frank_xip_fresh (platform/clocks.c) moves clk_sys to clk_ref before it touches the voltage; the SDK's clock setup takes it to the PLL again.

**Found in:** frank-dev.
