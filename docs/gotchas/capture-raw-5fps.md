# The capture stick sends 5 frames a second at 1920x1080 raw

**Symptom.** A clip from the stick shows no motion at all: every frame identical, or the same frame repeated; a jitter or flicker test finds nothing.

**Cause.** At 1920x1080 in uyvy422 the stick delivers about 5 frames a second; ffmpeg's constant frame rate fills the gap with copies of the first frame.

**Fix.** Capture with `-fps_mode passthrough` and check the frames differ (a hash each), or capture at the mode's own size (640x480, 720x576), which runs at 50 fps. The stick re-times the signal: a picture a monitor shows shaking can be steady in the capture; measure a static part (the HUD) frame against frame, sideways and up and down.

**Found in:** frank-blood (VGA on M2).
