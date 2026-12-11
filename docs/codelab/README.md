# Codelab: play a recorded video through QNX's camera API, and have HAM and SLM restart the reader when it stalls

About 30 minutes on a QNX 8.0 quick-start image (QSTI) in QEMU. You end up with:

- a recorded clip served by the Sensor Framework as a **file camera**, so `camera_open()` on unit 2
  gets the clip's frames as if a real camera were plugged in;
- a small reader, `camwatch`, that waits for each frame as a **pulse** under a kernel timeout;
- **HAM** watching the reader's heartbeat and killing it after two missed beats, and **SLM**
  starting the next one, which is back on the same camera 74 ms after the kill.

This is the camera half of bedwatch with the pose model taken out. `camwatch.c` is the frame loop
of [`src/qnx/capture_camapi.cpp`](../../src/qnx/capture_camapi.cpp) and the heartbeat of
[`src/qnx/eye_os_qnx.cpp`](../../src/qnx/eye_os_qnx.cpp) in 160 lines of C that `qcc`
builds without OpenCV or ONNX Runtime. Each step shows what our run printed on 10 December 2026
(QSTI in QEMU, x86_64, 4 vCPU, 1 GB). The full logs are in [`outputs/`](outputs/), one file per
step, and [`run_all.sh`](run_all.sh) runs every step again and rewrites them.

[`check_outputs.py`](check_outputs.py) checks a run's logs against this page: 30 checks, from "frame 0's first pixel on
the guest equals the host's" to "after a SIGKILL from priority 253 the next reader gets none". We ran the whole codelab
three times, each on a new overlay, and all three pass 30 of 30: [`outputs/`](outputs/checks.txt) (the run quoted
below), [`outputs-run2/`](outputs-run2/checks.txt) and [`outputs-run3/`](outputs-run3/checks.txt). To check your own
run: `python3 docs/codelab/check_outputs.py <dir>`; `run_all.sh` does it at the end (`CODELAB_OUT` sets the dir).

The same codelab is also written in the [qnx/codelabs](https://github.com/qnx/codelabs) format, ready to
contribute there: [`qnx-codelabs/file-camera-ham-slm/`](qnx-codelabs/file-camera-ham-slm/). It needs nothing from
this repository: it boots its own QSTI overlay, fetches the camapi headers with pinned checksums, downloads the clip,
and ends with the same 30 checks. Its `expected-output/` is a run from a fresh clone of that folder: 30 of 30, first
frame 104 ms after HAM's kill.

Two things went wrong while we wrote this, and the steps below handle both:

1. `ffprobe` reports the converted clip as `argb`. The file camera reads it as B,G,R,A, so step 6
   checks the first pixel on both sides.
2. A reader killed by HAM at HAM's default priority (253) left the file camera unable to start a
   viewfinder for the next reader. Step 7 starts HAM with its priority ability denied, and step 10
   shows the difference.

## What you need

- QNX SDP 8.0 at `~/qnx800` (for `qcc`, and for `ham` from `$QNX_TARGET/x86_64/usr/sbin`).
- The QSTI disk unpacked by `tools/qemu/vm/extract-qsti.py`. Then `BW_QSTI` points at its
  `qemu/output` dir. See `tools/qemu/vm/ward-env.sh` for every setting and its default.
- camapi headers. They come from QNX's apk repository with the same script bedwatch's build uses:
  `python3 -I tools/apkroot/bw_apkroot.py --arch x86_64 --into ~/qnx-sysroot-x86_64` (BUILDING.md,
  section 1).
- `ffmpeg`, and one clip. We used GMDCSA24 `Subject 3/ADL/03.mp4` (MIT licence): a patient
  lying in bed, then sitting up, then standing. BUILDING.md shows where to clone it. Any short
  video will do.

Every command runs from the repository root. The VM helpers read `BW_VM_DIR`, `BW_QSTI`,
`BW_VM_PORT` and `BW_VM_KEY` from the environment. Our run used `BW_VM_PORT=2262` and a
codelab-only `BW_VM_DIR`.

## Step 1. Boot a clean quick-start image

A new qcow2 overlay on the QSTI disk, so nothing from an earlier run is left over. Then a key for
`qnxuser`, installed over the serial console.

```sh
qemu-img create -q -f qcow2 -F vmdk -b $BW_QSTI/disk-qemu.vmdk $BW_VM_DIR/qsti-overlay.qcow2
ssh-keygen -q -t ed25519 -N '' -f $BW_VM_KEY
BW_VM_MEM=1G tools/qemu/vm/ward-boot-stock.sh
python3 tools/qemu/vm/serial-key.py
tools/qemu/vm/ward-login.sh 'uname -a; id; ls /dev/sensor; ls /proc/ham'
```

Expected ([`outputs/01-boot.txt`](outputs/01-boot.txt)):

```
QNX qnxqemu 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64
uid=1000(qnxuser) gid=1000(qnxuser) groups=1000(qnxuser),27(sudo),2001(abuild),36(screen),521(sensor)
camera1
camera2
ls: /proc/ham: No such file or directory
```

The image already runs the Sensor Framework with two cameras. HAM is not running yet. `qnxuser`
is in group 521, the sensor group, which is all a reader needs to open a camera.

## Step 2. Turn the video into a clip the file camera can play

The file camera plays a QuickTime `.mov` holding raw 32-bit pixels, the same layout as the image's
own `/data/share/sensor/simulator_camera.mov`. [`tools/make_mov.sh`](../../tools/make_mov.sh) scales
to 640x360 at 15 fps, writes the bytes as B,G,R,A, and patches the fourcc to `raw `. ffmpeg writes
`BGRA` there, and the camera service refuses that with "Failed to create video decode session".

```sh
tools/make_mov.sh "data/raw/gmdcsa24/Subject 3/ADL/03.mp4" out/codelab/bed.mov
ffmpeg -v error -i out/codelab/bed.mov -frames:v 1 -c:v copy -f rawvideo -y out/codelab/frame0.raw
od -An -tu1 -N4 out/codelab/frame0.raw
```

Expected ([`outputs/02-clip.txt`](outputs/02-clip.txt)):

```
stream|codec_name=rawvideo|codec_tag_string=raw |width=640|height=360|pix_fmt=argb|nb_frames=149
  19  48  42 255
```

Note the `pix_fmt=argb`. With a `raw ` tag ffprobe assumes A,R,G,B, but the bytes really are
B,G,R,A: the first pixel is blue 19, green 48, red 42, alpha 255. Keep those four numbers for
step 6. bedwatch's first clips were written as real ARGB, and the model saw blue patients.

## Step 3. Build the reader

```sh
. ~/qnx800/qnxsdp-env.sh; S=~/qnx-sysroot-x86_64
qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -I$S/usr/include -o out/codelab/camwatch docs/codelab/camwatch.c \
    -L$S/usr/lib -lcamapi -Bstatic -lham -Bdynamic
ntox86_64-readelf -d out/codelab/camwatch | grep NEEDED
```

Expected ([`outputs/03-build.txt`](outputs/03-build.txt)): no warnings, and only libraries the image
already has (libham is linked in statically).

```
 0x0000000000000001 (NEEDED)             Shared library: [libcamapi.so.1]
 0x0000000000000001 (NEEDED)             Shared library: [libc.so.6]
 0x0000000000000001 (NEEDED)             Shared library: [libgcc_s.so.1]
```

What the reader does, in the order of [`camwatch.c`](camwatch.c):

| Call | Why |
|---|---|
| `ham_attach_self("camwatch-hb", 1 s, 1, 2, 0)` | HAM expects a beat every second: one miss is "low", two are "high". |
| `ham_condition(CONDHBEATMISSEDHIGH)` + `ham_action_notify_signal(SIGKILL)` | On "high", HAM kills this pid. HAM starts nothing itself. |
| `camera_open(unit, DREAD\|PREAD\|PWRITE)` | Read-only use. The only setting written is the viewfinder format. |
| `camera_set_vf_property(FORMAT, BGR8888)` | 4 bytes per pixel, B,G,R,A: the clip's own layout, so nothing is converted. |
| `ChannelCreate(_NTO_CHF_PRIVATE)` + `camera_enable_viewfinder_event(READONLY, pulse)` | The camera service tells us "frame ready" with a pulse on our own channel. |
| `TimerTimeout(_NTO_TIMEOUT_RECEIVE, 1 s)` + `MsgReceivePulse` | The kernel wakes the reader with a frame or ETIMEDOUT, never neither. A quiet camera is noticed by the reader. |
| `camera_get_viewfinder_buffers` / `camera_return_buffer` | Borrow the frame and hand it straight back. |
| `ham_heartbeat()` once per loop | If the loop stops coming round, the beats stop. |

In bedwatch the same calls are at `capture_camapi.cpp` `open()` and `next()`, and
`eye_os_qnx.cpp` `heartbeat_attach()`. The eye also converts the frame for the pose model and seals
itself with `secpol_transition_type` before it watches.

## Step 4. Copy everything to the guest

```sh
tools/qemu/vm/ward-put.sh out/codelab/camwatch out/codelab/bed.mov $QNX_TARGET/x86_64/usr/sbin/ham \
    docs/codelab/sensor_codelab.conf docs/codelab/camwatch.slm.xml
tools/qemu/vm/rsu.sh < docs/codelab/guest/4-install.sh
```

[`guest/4-install.sh`](guest/4-install.sh) runs as root (`rsu.sh` uses qnxuser's sudo on a fresh
image). It puts the program, HAM and the configs in `/data/codelab`, and the clip in
`/data/share/sensor`, owned by the sensor user. Expected ([`outputs/04-install.txt`](outputs/04-install.txt)):

```
/data/share/sensor:
-rw-r--r--  1 521 sensor 137319733 2026-12-10 23:40 codelab-bed.mov
-rw-r--r--  1 521 sensor  92161088 2026-09-02 20:52 simulator_camera.mov
```

## Step 5. Make the clip camera unit 2

[`sensor_codelab.conf`](sensor_codelab.conf) keeps the image's simulator camera as unit 1 and adds:

```
begin SENSOR_UNIT_2
    type = file_camera
    address = /data/share/sensor/codelab-bed.mov
end SENSOR_UNIT_2
```

[`guest/5-sensor.sh`](guest/5-sensor.sh) restarts the service with it. Only one `sensor` may run,
and the command line is the image's own from `/system/etc/startup/post_startup.sh` with a
different `-c`:

```sh
tools/qemu/vm/rsu.sh < docs/codelab/guest/5-sensor.sh
```

Expected ([`outputs/05-sensor.txt`](outputs/05-sensor.txt)):

```
-rw-rw----  1 521 sensor 0 2026-12-10 23:40 camera1
-rw-rw----  1 521 sensor 0 2026-12-10 23:40 camera2
     pid Arguments
10485779 sensor -U 521:521 -r /data/share/sensor -c /data/codelab/sensor_codelab.conf
```

bedwatch's [`system/etc/bedwatch/sensor_bedwatch.conf`](../../system/etc/bedwatch/sensor_bedwatch.conf)
does the same with four clips on units 2 to 5, one per bed.

## Step 6. Read frames as an ordinary user

```sh
tools/qemu/vm/ward-login.sh '/data/codelab/camwatch 2 & sleep 3; kill $!'
```

Expected ([`outputs/06-first-frames.txt`](outputs/06-first-frames.txt)):

```
23:40:09.521 camwatch[10543135] ham_attach_self: No such file or directory (is ham running?)
23:40:09.591 camwatch[10543135] camera unit 2 open, waiting for frame pulses
23:40:09.595 camwatch[10543135] frame 0 640x360 ts=72003257 us px0 B,G,R,A = 19,48,42,255
23:40:10.595 camwatch[10543135] frame 15 640x360 ts=73003257 us px0 B,G,R,A = 50,40,59,255
23:40:11.595 camwatch[10543135] frame 30 640x360 ts=74003257 us px0 B,G,R,A = 48,39,62,255
```

Three things to check:

- **Same bytes.** Frame 0's first pixel is `19,48,42,255`, the value `od` printed on the host in
  step 2, so the camera service passes the clip's bytes through unchanged. bedwatch compares whole
  frames the same way: 0 of 921,600 bytes differ (`evidence/guest/run3-bgra/frame-parity-bed2.txt`,
  using `tools/qemu/probe/camdump.c`).
- **15 fps.** The camera timestamps step by 1,000,000 µs every 15 frames.
- **No HAM yet.** The reader says so and carries on without a watchdog.

## Step 7. Start HAM, and let SLM run the reader

```sh
tools/qemu/vm/rsu.sh < docs/codelab/guest/7-ham-slm.sh
```

[`guest/7-ham-slm.sh`](guest/7-ham-slm.sh) does two things:

```sh
on -A root,deny,priority /data/codelab/ham </dev/null >/dev/null 2>&1
slm -n /dev/slm-codelab -V /data/codelab/camwatch.slm.xml </dev/null >/data/codelab/slm.out 2>&1 &
```

- `on -A root,deny,priority` starts HAM without the ability to raise its own priority, so its two
  high-priority threads run at 63 instead of 253. Step 10 shows why that matters here.
- A second SLM instance under its own name (`-n`), so the image's own `slm` is left alone.
  [`camwatch.slm.xml`](camwatch.slm.xml) has a single component with `<SLM:repair>restart</SLM:repair>`.
  bedwatch's [`system/slm/bedwatch.slm.xml`](../../system/slm/bedwatch.slm.xml) has the same rule for
  each eye.

Expected ([`outputs/07-ham-slm.txt`](outputs/07-ham-slm.txt)):

```
/proc/ham is up
     pid tid name               prio
10637347   1 ham                 10r
10637347   2 ham                 10r
10637347   3 ham                 63r
10637347   4 ham                 63r
     pid Arguments
10674214 camwatch 2 1000 /data/codelab/camwatch.log
HAM entities: camwatch-hb
23:40:12.773 camwatch[10674214] ham: camwatch-hb, beat every 1000 ms, SIGKILL after 2 missed
23:40:12.838 camwatch[10674214] camera unit 2 open, waiting for frame pulses
23:40:12.843 camwatch[10674214] frame 0 640x360 ts=75251247 us px0 B,G,R,A = 19,48,42,255
```

`/proc/ham/camwatch-hb` is the reader's entity. The reader appends to its log (the third argument)
rather than letting SLM truncate it, so one file holds every reader SLM starts.

## Step 8. Stall the reader

```sh
tools/qemu/vm/rsu.sh < docs/codelab/guest/8-stall-reader.sh
```

[`guest/8-stall-reader.sh`](guest/8-stall-reader.sh) freezes the reader with SIGSTOP and waits.
Nothing else is touched. Expected ([`outputs/08-stall-reader.txt`](outputs/08-stall-reader.txt)):

```
reader is pid 10674214; SIGSTOP at 23:40:19
     pid Arguments
10821670 camwatch 2 1000 /data/codelab/camwatch.log
Dec 10 23:40:21.276                   slm.10666016                 high*     0  slm: Component 'camwatch' (pid 10674214) terminated by uncaught signal 9
23:40:18.843 camwatch[10674214] frame 90 640x360 ts=81251247 us px0 B,G,R,A = 57,60,12,255
23:40:21.278 camwatch[10821670] ham: camwatch-hb, beat every 1000 ms, SIGKILL after 2 missed
23:40:21.346 camwatch[10821670] camera unit 2 open, waiting for frame pulses
23:40:21.350 camwatch[10821670] frame 0 640x360 ts=83758302 us px0 B,G,R,A = 19,48,42,255
23:40:22.351 camwatch[10821670] frame 15 640x360 ts=84758302 us px0 B,G,R,A = 50,40,59,255
```

Read it as a timeline:

| Time | What happened | Who |
|---|---|---|
| 23:40:18.843 | the last frame line from pid 10674214, then SIGSTOP | you |
| 23:40:21.276 | two beats missed, SIGKILL; SLM logs "terminated by uncaught signal 9" | HAM, SLM |
| 23:40:21.278 | the new reader, pid 10821670, attaches to HAM | SLM |
| 23:40:21.350 | its first frame from camera unit 2, 74 ms after the kill (74 ms in run 2, 102 ms in run 3) | camapi |

In bedwatch the same chain turns a hung eye into a restarted one, sealed again before it watches:
in the night log HAM's SIGKILL is at 11:38:15.737 and the new eye is watching at 11:38:22.272,
after loading its models (`evidence/guest/film-1210/slog2-ward.txt`). The bed had gone
MONITOR SILENT at 11:38:07.365, from the aggregator's own one-second deadline, which doesn't wait for HAM.

## Step 9. Stall the camera instead

```sh
tools/qemu/vm/rsu.sh < docs/codelab/guest/9-quiet-camera.sh
```

[`guest/9-quiet-camera.sh`](guest/9-quiet-camera.sh) stops the sensor service for 3 s and leaves
the reader alone. Expected ([`outputs/09-quiet-camera.txt`](outputs/09-quiet-camera.txt)):

```
reader is pid 10821670; sensor service SIGSTOP at 23:40:27
sensor service SIGCONT at 23:40:30
     pid Arguments
10821670 camwatch 2 1000 /data/codelab/camwatch.log
23:40:28.351 camwatch[10821670] no frame within 1000 ms
23:40:29.352 camwatch[10821670] no frame within 1000 ms
23:40:30.353 camwatch[10821670] no frame within 1000 ms
23:40:30.446 camwatch[10821670] frame 105 640x360 ts=91158302 us px0 B,G,R,A = 64,39,53,255
```

Same pid: HAM left the reader alone, because the reader was fine. The kernel timeout woke it once
a second, it said the camera was quiet, and it kept beating. A reader that stops is HAM's to
handle; a camera that stops is the reader's to report. In bedwatch that report is the bed going
MONITOR SILENT on the board and its nurse-call contact closing.

## Step 10. Why HAM runs with its priority ability denied

```sh
tools/qemu/vm/rsu.sh < docs/codelab/guest/10-kill-priority.sh
```

[`guest/10-kill-priority.sh`](guest/10-kill-priority.sh) stops the codelab's SLM and HAM, then
three times: a fresh sensor service, a reader, SIGSTOP, SIGKILL from a shell at a chosen priority,
and a new reader. Expected ([`outputs/10-kill-priority.txt`](outputs/10-kill-priority.txt)):

```
SIGKILL sent at priority 10: the next reader printed 5 frame lines in 4 s
SIGKILL sent at priority 63: the next reader printed 5 frame lines in 4 s
SIGKILL sent at priority 253: the next reader printed 0 frame lines in 4 s
Dec 10 23:41:01.610 sensor_service.11411475 errors_warnings 0 unit 0x2:virtual int32_t IspFile::startPreview(ispc_preview_mode_t, ispc_preview_params_t*, ispc_buffer_list_t*)(387): Failed to define video decode buffers: err = 5
```

A SIGKILL sent from priority 253, which is where a stock HAM's threads run, left the file camera
unable to start a viewfinder for the next reader. The same kill from 10 or 63 did not. That held in
all three full runs of this codelab (the kill sent once per priority, in the order 10, 63, 253). We first
saw it as an SLM restart loop in which every new reader failed. Starting HAM with
`on -A root,deny,priority` keeps its threads at 63 and the restart works (step 8). bedwatch's ward
gets the same limit from its policy: HAM runs in `bw_ham_t`, which has the `signal` ability and
no `priority` ability (`system/secpol/bedwatch.secpol`).

## Step 11. Clean up

```sh
tools/qemu/vm/rsu.sh < docs/codelab/guest/11-stop.sh
kill $(cat $BW_VM_DIR/qemu.pid)
```

[`guest/11-stop.sh`](guest/11-stop.sh) stops the codelab's SLM instance first (otherwise it would
restart the reader), then the reader, then HAM and its guardian.

## Where to go next

- **Run it as a non-root uid.** bedwatch's eyes run as 1202:521. HAM then has to create its
  heartbeat objects group-writable: [`system/bin/bw-ham`](../../system/bin/bw-ham) starts it with
  `umask 007` and `-G 521`.
- **Seal the reader.** After `camera_open()`, `secpol_transition_type(NULL, "sealed", 0)` moves the
  eye into a type with no filesystem connections, so it has nowhere to save a frame
  (`seal_storage()` in `eye_os_qnx.cpp`).
- **Four cameras.** `system/etc/bedwatch/sensor_bedwatch.conf` and `tools/make_ward_movs.sh` set
  up units 2 to 5, one per bed, and the SLM config has one eye component per unit.
