Board screenshots taken on the QNX 8.0 QEMU quick-start image, 2026-11-13, with the
ward running under SLM (four real clips on camapi file cameras).

- `board-qnx-screen.png`: bw-board as a QNX Screen window (SDL2 on SDL3, run as
  uid 1203, group screen), captured on the target with `screenshot -file=...`.
  The image's fullscreen window manager stretches the 1280x720 window to the
  1280x800 display.
- `board-qnx-headless.png`: `bw-board -s` (software renderer, same live data
  from bw-callmux), written on the target.
