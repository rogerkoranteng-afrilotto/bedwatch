# Fresh clone, build and run on QNX, 2026-12-10

- Clone of commit 12f29c3 into a new dir. Host: `cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j4`,
  `ctest`: 100% tests passed, 0 failed out of 3 (12.7 s).
- `tools/build_qnx.sh x86_64 aarch64le`: four trees, 0 warning lines each (logs here, home path shown as ~).
- `tools/make_ward_movs.sh` equivalent: the four clips are md5-identical to the ones used in earlier runs.
- `ward_ifs_cap20.sh`, a NEW disk overlay, `boot-ifs.sh` (1 GB, 4 vCPU, KVM), `serial-key.py`, `install_fresh.sh`,
  `qsti_sensor.sh`, `qsti_start_ward.sh`, all as in README "Quick start". `pidin -p 1 arg`:
  `procnto-smp-instr -mr -d 022 -u 066 -F 2000 -P 20`.
- Calls on QNX (slog2, 05:48 UTC): bed 3 GETTING OUT -> OUT OF BED -> ON THE FLOOR, bed 1 GETTING OUT -> OUT OF BED,
  beds 2 and 4 settled: the same calls as the host replay on these clips.
- The filmed sessions (lockdown, 19f attack, hung eye, Clear call) are casts and VNC recordings in
  `submission/raw/`; their commands are `tools/demo/steps/*.txt`.
