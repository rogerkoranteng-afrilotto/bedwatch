# Building and running bedwatch

Two builds from one tree:

- **Host (Linux x86_64)**: the full ward end to end, tests and evaluation. Works today.
- **QNX 8.0** (SDP 8.0 Build 141): x86_64 for the QEMU quick-start image,
  aarch64le for a Raspberry Pi 5. Both architectures build with 0 warnings
  (`tools/build_qnx.sh`, logs in `results/qnx-build/`). The x86_64 build ran end
  to end on QEMU. aarch64le has not run anywhere yet. Steps still marked TODO(QNX)
  have not been run.

### Two compilers (measured)
The apk OpenCV/ONNX Runtime use LLVM libc++ (ABI v1, `std::__1`); SDP `q++` is
GCC 12 with libc++ ABI v2. One build tree per compiler, never mixed:
`cmake/nto-<arch>-qcc.cmake` (q++) builds bw-callmux, bw-nursecall, bw-board, bw-eval;
`cmake/nto-<arch>-clang.cmake` (host clang++-21 + apk libc++ headers, qcc links,
`-z noexecstack`) builds bw-eye. On QNX the eye reads cameras only
(`BW_EYE_FILE_INPUT=OFF`: no videoio/ffmpeg/gstreamer on the target).

### Measured on QEMU (2026-11-13/14, QNX 8.0 quick-start image, x86_64 KVM, 4 vCPU)
Recipe: `tools/qemu/` (helpers) and `docs/codelab/` steps 1-5 (file cameras).
Everything below ran on that image. The aarch64le build is for a Pi 5 and is ready for one.
- Four real GMDCSA24 clips (`tools/make_mov.sh`: rawvideo "raw ", bytes B,G,R,A)
  play on Sensor Framework file cameras, units 2-5; each bw-eye reads its camera
  through camapi, reports reach bw-callmux by MsgSend, calls close contacts on
  `/dev/nursecall` (`evidence/guest/run3-bgra/`, 2026-11-14). Frames the eye gets
  on the target are byte for byte the host's decode of the original mp4
  (`tools/qemu/probe/camdump.c` + `tools/qemu/frame_parity.py`: 3 of 3 frames,
  0 differing bytes). Calls match the host on the same clips: bed 3 GETTING OUT,
  OUT OF BED, ON THE FLOOR; bed 1 GETTING OUT, OUT OF BED; bed 2 armed ("Lying ·
  watching") and bed 4 armed, neither calls.
- **Superseded:** every run before 2026-11-14 18:17 (`run1-first-e2e`,
  `run2-longrun`, `s3-*`, `secpol`, `trace-*`, `lowpriv-attack`, `board`) fed the
  eyes ARGB clips that the camera service delivers as BGRA, so the models saw
  colour-swapped frames (alpha as blue): bed 2 never armed and bed 3's fall was
  missed. Those runs stand as tests of the QNX plumbing (IPC, HAM, SLM, secpol,
  priorities, latency), not of detection. Only `run3-bgra` shows detection on QNX.
- Ward under its own SLM instance with HAM watching all four eyes, BGRA clips:
  10 min 37 s with no kill and no restart (`evidence/guest/run4-longrun-bgra/`;
  the 19 min `run2-longrun` used the ARGB clips). A host-side stall during the
  load capture inside that window tripped the relay's fail-safe and two beds'
  1 s deadlines; both recovered without a restart.
- Board after review3: "Can't see a patient" instead of "Bed empty", and an
  amber banner after the board itself stalled (`evidence/guest/board-r4/`).
- Section 3 checks (`tools/qemu/qsti_section3.sh`, `evidence/guest/s3-run2/`,
  and again under the policy with the final priorities: `evidence/guest/s3-final.log`).
- Security policy enforced by a run-time push (`evidence/guest/secpol/`): every
  process in its own type, servers non-root, eyes sealed, `/dev/nursecall`
  refused to other types, a sealed eye refused on a typed filesystem.
- Latency with and without CPU load (section 4), and an unprivileged FIFO-63
  attack (`evidence/guest/lowpriv-attack/`).
- Board on QNX Screen, captured on the target (`evidence/guest/board/`).

Bugs the target found, all fixed and re-run:
- ONNX Runtime pool threads spin by default; at FIFO 12 four eyes held every
  CPU and starved sshd and login. Spinning is off (`pose_engine.cpp`).
- Non-root eyes could not attach to HAM (EACCES): HAM creates each heartbeat
  object from its own gid and umask. `system/bin/bw-ham` runs it 0:521, umask 007.
- The aggregator's channel had `_NTO_CHF_UNBLOCK`: with the aggregator stopped,
  an eye whose report it had received stayed REPLY-blocked past its timeout,
  and HAM's SIGKILL waited too. Flag removed.
- `<SLM:depend>` on bw-callmux restarted all four eyes with the aggregator.
  Now `state="stateless"`.
- A uid-1000 process at FIFO 63 (allowed by default) froze the relay (55) and
  aggregator (50). They now run at 72/73 and 70; the QNX logger no longer
  writes stderr (a disk file) when slog2 works, since that write stalled the
  aggregator for 7 s under the same load.
- Under the policy the relay watchdog's priority 56 was refused (grant 1-55).
- `ham_attach_self()` rejects heartbeat periods under 1 s (EINVAL); the eye
  uses 1 s, kill after 2 missed, and warms its models up before attaching.

## 1. Host

Needs: CMake 3.16+, a C++17 compiler, OpenCV 4.x (core, imgproc, videoio),
ONNX Runtime 1.24 (release tarball in `third_party/`), SDL2 (board only),
ffmpeg (only for `tools/make_mov.sh`), Python 3 with opencv-python (only for
`tools/make_zones.py`).

```sh
# third-party pieces that are not committed
curl -fsSL https://github.com/microsoft/onnxruntime/releases/download/v1.24.4/onnxruntime-linux-x64-1.24.4.tgz | tar xz -C third_party
models/fetch.sh                                     # RTMPose-t + YOLOX-tiny, sha256-checked
git clone --depth 1 https://github.com/ekramalam/GMDCSA24-A-Dataset-for-Human-Fall-Detection-in-Videos.git data/raw/gmdcsa24

cmake -B build -DCMAKE_BUILD_TYPE=Release            # add -DCMAKE_PREFIX_PATH=<sdl2> if SDL2 is not system-wide
cmake --build build -j8
(cd build && ctest)              # unit, vision, end-to-end replay
```

Run the ward on four real clips and open the board:

```sh
build/bw-ward -w config/ward.conf -m models -l -b    # -l loop clips, -b start the board
build/bw-ncctl status                                # what `cat /dev/nursecall/status` shows on QNX
```

Evaluation and latency:

```sh
tools/track_all.sh && python3 tools/make_zones.py    # only to regenerate data/tracks and zones
build/bw-eval -c config/thresholds.conf -o eval/results.json
tools/measure_latency_host.sh 40 16 eval/latency-host-loaded.json
```

## 2. QNX 8.0 cross-build (done: 0 warnings, both architectures)

Everything needed is in this repo except the SDP and the downloaded packages.

1. SDP 8.0 (Build 141) at `~/qnx800` (or `QNX_SDP=<dir>`); it is only read.
2. apk sysroots with camapi, ONNX Runtime 1.24.4, OpenCV 4.12, SDL2 and LLVM
   libc++ from QNX's public package repository, built by the vendored
   `tools/apkroot/bw_apkroot.py` (signature- and hash-checked; see
   `tools/apkroot/README.md`). Output dir per arch is
   `${QNX_SYSROOT_PREFIX}<arch>`, default `~/qnx-sysroot-<arch>`; about 600 MB
   each, never committed.
3. Build all four trees (two per architecture, one per compiler; see "Two
   compilers" above). Starting from a new checkout:
   ```sh
   git clone <this repo> bedwatch && cd bedwatch
   source ~/qnx800/qnxsdp-env.sh
   export QNX_SYSROOT_PREFIX=$HOME/qnx-sysroot-     # optional; this is the default
   python3 -I tools/apkroot/bw_apkroot.py --arch x86_64 --into ${QNX_SYSROOT_PREFIX}x86_64
   python3 -I tools/apkroot/bw_apkroot.py --arch aarch64le --into ${QNX_SYSROOT_PREFIX}aarch64le
   tools/build_qnx.sh            # or: tools/build_qnx.sh x86_64; logs in results/qnx-build/
   ```
   `tools/build_qnx.sh` runs, per arch, these two routes (x86_64 shown; for the
   Pi 5 use `aarch64le` and `cmake/nto-aarch64le-{qcc,clang}.cmake`):
   ```sh
   S=${QNX_SYSROOT_PREFIX:-$HOME/qnx-sysroot-}x86_64
   # q++ route (plain C/C++, camapi, SDL2): bw-callmux, bw-nursecall, bw-board, bw-eval
   cmake -B build-qnx-x86_64-control -DCMAKE_TOOLCHAIN_FILE=cmake/nto-x86_64-qcc.cmake \
         -DCMAKE_BUILD_TYPE=RelWithDebInfo -DQNX_SYSROOT=$S
   cmake --build build-qnx-x86_64-control -j2
   # clang route (OpenCV + ONNX Runtime): host clang++ compiles against the apk
   # libc++ v1 headers, qcc links; BW_CLANGXX: first of clang++-21, -22, -20 found
   cmake -B build-qnx-x86_64-eye -DCMAKE_TOOLCHAIN_FILE=cmake/nto-x86_64-clang.cmake \
         -DCMAKE_BUILD_TYPE=RelWithDebInfo -DQNX_SYSROOT=$S
   cmake --build build-qnx-x86_64-eye -j2
   ```
   Without `-DQNX_SYSROOT` the toolchain files use `$QNX_SYSROOT`, then
   `~/qnx-sysroot-<arch>`, and stop with the fetch command if it is missing.
   Last run (fresh clone, 2026-11-14, x86_64): 0 warning lines in both logs.
   Libraries linked on QNX: `camapi`, `ham`, `secpol`, `slog2`, `tracelog`,
   `onnxruntime`, OpenCV core/imgproc, SDL2.

QEMU helpers in `tools/qemu/vm/` take their paths from the environment
(`tools/qemu/vm/ward-env.sh`): `BW_VM_DIR` (VM dir with `qsti-overlay.qcow2`,
default `~/ward-vm`), `BW_QSTI` (extracted quick-start image, default
`~/ward-vm/qsti/qemu/output`), `BW_VM_PORT` (ssh port, default 5555),
`BW_VM_KEY` (ssh key, default `~/ward-vm/ward_key`). `ward-boot-stock.sh [port]` also
takes the port as an argument; `serial-key.py [socket]` the serial socket.

## 3. QNX target image

### Run 5 on the quick-start image: -P 20 cap, root-owned install, attack, Clear call, compare

Copy-paste from the repo root. VM paths and port come from `tools/qemu/vm/ward-env.sh` (`BW_VM_DIR`,
`BW_QSTI`, `BW_VM_PORT`, `BW_VM_KEY`; `BW_VM_MEM`, default 2G, the ward also runs in 1G).

```sh
# 1. an IFS whose procnto runs with -P 20 (logins top out at 19), from the extracted quick-start image
tools/qemu/vm/ward_ifs_cap20.sh ~/ward-vm/qsti/qemu "$BW_VM_DIR"      # -> $BW_VM_DIR/ifs-P20.bin
BW_VM_MEM=1G tools/qemu/vm/boot-ifs.sh "$BW_VM_DIR/ifs-P20.bin"              # [ifs] [port]
tools/qemu/vm/ward-login.sh 'pidin -p 1 arg'                                        # ... -F 2000 -P 20
# 1b. fresh disk only (once): a new overlay, our key for qnxuser, the install tree.
#     Run these before boot-ifs.sh / after it respectively:
#   qemu-img create -f qcow2 -b ~/ward-vm/qsti/qemu/output/disk-qemu.vmdk -F vmdk "$BW_VM_DIR/qsti-overlay.qcow2"
#   python3 tools/qemu/vm/serial-key.py           # installs $BW_VM_KEY.pub for qnxuser over the serial console
#   tools/qemu/vm/install_fresh.sh                # bin (incl. ham, bw-hog), etc (SLM file from make_slm_qsti.py),
#                                                 # lib (tools/qemu/vm/target-libs.txt from the vendored sysroot),
#                                                 # models, fonts, qsti_*.sh -> /data/bedwatch; the four bed
#                                                 # clips out/mov-bgra/*.mov -> /data/share/sensor
#   (verified on a new overlay 2026-11-15: evidence/guest/fresh-install/)
# 2. as root (tools/qemu/vm/rsu.sh 'cmd'; before the lockdown it uses qnxuser's sudo, after it
#    root's SSH key, which the lockdown installs; root has no usable password any more):
sh /data/bedwatch/qsti_sensor.sh        # camera service at 30r (BW_SENSOR_PRIO), above the cap
sh /data/bedwatch/qsti_start_ward.sh    # runs qsti_close_doors.sh first: install root:root 755/644,
                                        # one log per component owned by its SLM uid, AND removes qnxuser
                                        # from groups sudo+abuild and disables the %sudo/%abuild sudoers
                                        # grants (the QSTI image ships qnxuser as passwordless root),
                                        # AND locks root's password (shadow hash "*"; the image's root
                                        # password is "root") and lets root in over SSH with a key, nothing else
                                        # (sshd drop-in PermitRootLogin prohibit-password).
pidin -p bw-eye                         # 22f (SLM ability nonroot,allow,priority:1-22)
# 3. as qnxuser (uid 1000): no path to root, every write is refused, the cap holds
sudo -n true; sudo -n id                     # sudo wants a password now: both refused
su root -c id                                # "Authentication error"
python3 su_guess.py                          # tools/qemu/su_guess.py, real pty: "root", "qnxuser", "qnx",
                                             # "password", "" all -> Authentication error (before the
                                             # lockdown "root" gives uid=0): evidence/guest/root-lock/
echo x >> /data/bedwatch/bin/bw-eye; cp /bin/ls /data/bedwatch/bin/bw-eye; touch /data/bedwatch/bin/x
on -p 20f /data/bedwatch/bin/bw-hog 8 4      # Operation not permitted
on -p 19f /data/bedwatch/bin/bw-hog 8 4 &    # beds keep reporting; ssh stops answering until the hog ends
# host: tools/qemu/vm/rsu.sh 'slog2info | grep bw_'   -> no MONITOR SILENT / CAN'T SEE BED, same eye pids
# HAM detach: qnxuser is dropped from group 521 by the lockdown, so it cannot ham_detach the eyes'
# heartbeats and leave a hung eye un-restarted. Build tools/qemu/probe/hamdet.c (qcc -lham), then as
# qnxuser: LD_LIBRARY_PATH=/data/bedwatch/lib ./hamdet bw-eye1-hb -> ham_connect/ham_detach_name EPERM.
# A STOPped (hung) eye is still SIGKILLed by HAM and restarted by SLM (new pid + new HAMHBeat object).
# Logs: evidence/guest/ham-detach/ (before in 521 detach=0; after lockdown all four EPERM; hung-eye restart; 19f).
# 4. Clear call (needs a latched bed, e.g. stop an eye: slay -s STOP <pid>; slay -s CONT <pid>)
tools/qemu/vm/rsu.sh 'sh /data/bedwatch/qsti_clear_call.sh 2'   # root, by key; bw-board -C 2: keys "2","r" into its own SDL queue
                                             # -> board's "r" handler -> StaffAction::Reset IPC
# 5. host: target slog2 vs bw-ward on the same clips
python3 tools/compare_calls.py evidence/guest/run3-bgra/slog2.txt evidence/guest/run3-bgra/host-ward-mp4.log --until-silent
```
Results: `evidence/guest/cap-P20/`, `evidence/guest/lockdown/`, `evidence/guest/clear-call/`,
`evidence/guest/compare/`. The Clear call test covers the board's keyboard path and the real IPC and uid
check, not Screen input delivery or the button hit-test (the VM has no input device). During a 19f
attack ssh does not answer; it returns when the hog ends.

Run so far: the QNX quick-start image with bedwatch in /data (`tools/qemu/`,
results above). The Custom Target Image recipe below is not built yet: TODO(QNX).

QEMU, x86_64, Custom Target Image (https://gitlab.com/qnx/custom-target-image-builds/repo):

```sh
git clone https://gitlab.com/qnx/custom-target-image-builds/repo.git ~/cti
tools/stage_cti.sh build-qnx-x86_64 ~/cti      # binaries, models, fonts, clips, snippets, sensor config
# add to ~/cti/targets/qemu/world.preinstall_x86_64: onnxruntime, opencv, sdl2-compat (versions from APKINDEX)
cd ~/cti && make TARGET=qemu
```

What the snippets do: `system_files.custom.bedwatch` puts the binaries in
`/system/bin`, config in `/system/etc/bedwatch`, models and fonts in
`/system/share/bedwatch`; `data_files.custom.bedwatch` puts the camera clip in
`/data/share/sensor` (uid 521, readable by the sensor service);
`slm.~70.custom.bedwatch` starts the components in order (relay, aggregator,
HAM, one SLM component per bed's eye, board) and restarts any that end;
`etc/config/qemu/sensor/sensor_qemu.conf` makes camera unit 2 a `file_camera`
playing `bedwatch-bed1.mov`.

Security policy: merge `system/secpol/bedwatch.secpol` into the image policy,
`secpolcompile -m -o secpol.bin ...`, ship as `/proc/boot/secpol.bin`. First fix
the system type names (sensor, slogger2, filesystem) from a `secpolgenerate`
boot. Measured with the run-time push on the quick-start image: the system SLM
needs `child_newapp` to start components in their types; the
`/dev/name/local/bedwatch-callmux` path form in `allow_attach` works for the
`name_attach()` name. Also for the image: start procnto with `-P` below 70 so
unprivileged programs cannot reach the safety priorities at all (not done:
the quick-start boot image is prebuilt).

Checks on the target:

```sh
pidin -f a_n | grep bw-                        # types: bw_eye_sealed_t etc.
cat /dev/nursecall/status
ls /dev/name/local/bedwatch-callmux
slay -s STOP bw-callmux; sleep 1; cat /dev/nursecall/status   # FAIL-SAFE, all contacts closed
                                               # eyes and board must keep running (send timeouts), not hang
slay -s CONT bw-callmux
slay -s STOP bw-nursecall; sleep 2             # callmux keeps serving deadlines; board says "relay not answering"
slay -s CONT bw-nursecall                      # every contact matches the board again within ~0.1 s
slay -s STOP bw-eye                            # MONITOR SILENT in 1 s; HAM SIGKILLs the hung eye after
                                               # two lost heartbeats (2 s), SLM restarts it, board counts 1 restart
slay -s STOP bw-eye; sleep 4; slay -s CONT bw-eye  # second hang of the *restarted* eye: HAM must kill it again
                                               # (slog2info: "ham: replaced the previous eye's entity", not
                                               # "ham_attach_self: File exists")
slay -s STOP bw-eye; slay -s KILL bw-callmux   # aggregator restart while a bed shows MONITOR SILENT; then
slay -s CONT bw-eye                            # board and /dev/nursecall/status both show it; Clear opens it
# boot with bw-callmux removed from the SLM file: 5 s after start the relay
# status reads "FAIL-SAFE: controller never started"
```

Confirmed on the QEMU target since: the hand-built `_IO_DEVCTL` relay messages
are accepted (contacts follow the aggregator), the eye's seal, the HAM kill of a
restarted eye, the name_attach path rule. Still open (TODO(QNX) in the code):
the hand-built `_IO_DEVCTL` message (`io_devctl_t` + `MsgSendv()` in
`eye_link_qnx.cpp`) being accepted by `iofunc_devctl_default()` and our handler,
`ham_detach_self()` on a handle from `ham_entity_handle()` for an entity whose
process HAM killed, the watchdog thread's `pthread_mutex_trylock()` path when
the handler is stuck, the secpol path form for a `name_attach()` name, HAM's
ability set in `bw_ham_t`, and OpenCV videoio reading clips after the eye is
sealed. Not tested on the target either: an eye that `name_close()`s and
reconnects at once. Per ChannelCreate() the old scoid stays reserved until
our `ConnectDetach()` on its disconnect pulse, so the new connection should
get a new scoid and the late pulse should clear nothing; check the log for a
refused report after a reconnect.

Pi 5: same image recipe with `TARGET=rpi5`, `source = unit:3` (Camera Module 3)
or `unit:5` (USB webcam) for bed 1. The contacts: bw-nursecall writes each bed's
level ("1"/"0") to `-o <path with %d>`; on QEMU that is bw-contacts
(`/dev/bw-contacts/%d`), on the Pi it is a per-pin path served by a GPIO resource
manager in its place (same SLM entry, other command).

## 4. Latency on QNX (measured on QEMU)

```sh
# on the target, ward running, as root
on -p 45r sh tools/qemu/qsti_latency_load.sh <hog prio> 4 <seconds> /dev/shmem/bw.kev
# on the host
traceprinter -f bw.kev -o bw.txt
tools/call_latency.py --kev bw.txt --out <json> --label "..."
```

User events 700..707 (`src/core/platform.hpp`) mark frame, pose, report sent,
report received, relay command, contact closed, deadline, fail-safe.
`trace_check` in the JSON counts reports traced as sent but not as received
(must be 0), and the thread events show the hog's threads really ran.
What it took to get trustworthy captures (each one found on the target):
tracelogger at 40r, not its default 10r, where it lost user events next to
the hogs and showed report gaps that never happened; the trace in /dev/shmem
and tracelogger started before the hog (exec from disk stalls under a load
above 10); a C hog that ends by itself (`tools/qemu/probe/bw_spin.c`), because
shell loops on `$SECONDS` ended early and a kill after a load above 10 once
never ran and wedged the VM.

QNX 8.0 quick-start image, QEMU x86_64 KVM, 4 vCPU, four eyes (12f at the time; 22f since run 5b) on
camapi file cameras at 15 fps, aggregator 50f, relay 55f (the priorities before the move above 63, below); milliseconds:

| load | reports | frame to pose (median / p99 / max) | eye to aggregator MsgSend (median / max) | longest gap between reports, any bed (deadline 1000) | file |
|---|---|---|---|---|---|
| none, 20 s (eyes as root, before the no-spin change) | 786 | 21.4 / 132.5 / 156.1 | 0.02 / 0.09 | 219 | `evidence/guest/trace1/` |
| hog, 4 threads at 10r (below the eyes), 30 s | 1652 | 23.7 / 138.6 / 196.7 | 0.02 / 0.09 | 244 | `evidence/guest/trace-hog10/` |

Load above the eyes (hog, 4 threads at 20r, 17 s, `evidence/guest/trace-hog20/`):
the eyes stop, and so do HAM and everything else at 20 or below. The
aggregator fired each bed's deadline 1000.5-1000.7 ms after its last report
and re-fired it every 1000.97-1001.03 ms for the whole load (72 deadline
events); the one armed bed without a latched call went MONITOR SILENT. When
the load ended HAM killed all four starved eyes and SLM had them back 1.2 s
later.

Re-run on the BGRA clips, 2026-11-14, priorities of the time (eyes 12f, aggregator 70f, relay 72f/73f),
hog 4 threads at 10r, 30 s (`evidence/guest/run4-latency-bgra/`): 983 reports, frame to pose
34.3 / 437.6 / 1381.3 ms, MsgSend 0.02 / 7.03 ms, longest gap 1389.9 ms, 3 deadlines fired, 0 reports
lost. The host was at load average ~42 with 7 VMs, so the guest itself was preempted (the relay's 73
watchdog also fired); the 13 Nov rows above came from a quieter host. Repeat on hardware.

No new call started during these captures (the called beds were already
latched), so capture-to-contact-closed has no samples here.
