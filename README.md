# BedWatch

The night nurse hears about a bed exit while the patient is still sitting up. One camera per bed reads
the patient's pose, never keeps a picture, and closes that bed's nurse-call
contact when the patient starts to get out: when they sit up, swing their legs
over the edge, or stand, depending on the bed's setting. When the camera
cannot see the bed, or a bed's monitor goes quiet, that is a call too.

**On recorded video, scored on the QNX guest:** all four bed exits by the two people whose clips never
tuned a threshold (the test split) were called before a pressure pad would sound, a median 3.43 s ahead
(the pad-race log from the 10 December feature run). The clips are real recordings of four people getting
out of bed in real bedrooms (GMDCSA24), played into QNX's camera API as file cameras, not simulated vital
signs.

It is written for **QNX 8.0** as a set of small processes: one perception
process per bed camera, a nurse-call aggregator at the top real-time priority,
and a resource manager, /dev/nursecall, that models the relay contacts a
ward's nurse-call system reads. Every process builds for QNX 8.0 x86_64 and
aarch64le, and the whole ward runs on the QNX 8.0 quick-start image in QEMU
(x86_64): four real clips on Sensor Framework file cameras, read through
camapi, to /dev/nursecall, with frames byte for byte equal to the host's
decode and the same calls as the host on those clips. The aarch64le build is
ready for real hardware. What was measured on QNX is in [Results](#results)
and BUILDING.md.

The codelab in docs/codelab (start at step 1) is also written in the
qnx/codelabs format, ready to contribute: docs/codelab/qnx-codelabs/.

![Nurse-station board, live ward on real clips](docs/board-fall-exit-silent.png)

*The board on a live host run: bed 3's on-the-floor call and bed 1's
out-of-bed call stay latched until a nurse clears them, and "Now:" says what
each patient is doing at this moment (the clips loop); bed 2's eye was stopped
on purpose; the header counts 3 of 4 beds watched. Each bed shows a posture
pictogram drawn from the eye's report, with the keypoints the model was sure
of drawn faintly behind it; no camera image reaches this screen. With the
aggregator stopped the board says so, and reads the relay's own status
([docs/board-offline.png](docs/board-offline.png)).*

## Quick start on QNX 8.0 (what the demo video shows)

Toolchain: **QNX SDP 8.0** (Build 141) `qcc`/`q++` (`gcc_ntox86_64`, `gcc_ntoaarch64le`, GCC 12.2), plus
host clang++ against QNX's apk LLVM libc++ for the one process that links OpenCV and ONNX Runtime
(BUILDING.md "Two compilers"). Target that ran: **x86_64, the QNX 8.0 quick-start image (QSTI) in QEMU/KVM**,
booted from an IFS whose `procnto` line carries `-P 20`, so logins can't schedule at 20 or above. aarch64le (Raspberry Pi 5)
builds with 0 warnings from the same tree. Everything below was re-run from a fresh clone on 2026-12-10.

```sh
git clone <this repo> bedwatch && cd bedwatch
source ~/qnx800/qnxsdp-env.sh
python3 -I tools/apkroot/bw_apkroot.py --arch x86_64 --into ~/qnx-sysroot-x86_64   # camapi, ORT, OpenCV, SDL2 apks
models/fetch.sh                                                             # RTMPose-t + YOLOX-tiny (sha256)
git clone --depth 1 https://github.com/ekramalam/GMDCSA24-A-Dataset-for-Human-Fall-Detection-in-Videos.git data/raw/gmdcsa24
tools/build_qnx.sh x86_64 aarch64le      # 4 build trees, 0 warning lines (results/qnx-build/)
tools/make_ward_movs.sh                  # 4 clips in the QSTI file-camera format (raw "raw ", B,G,R,A)

# QEMU: the extracted quick-start image (tools/qemu/vm/extract-qsti.py), a fresh disk overlay, -P 20 IFS
export BW_VM_DIR=~/ward-vm BW_VM_PORT=5555 BW_VM_MEM=1G
tools/qemu/vm/ward_ifs_cap20.sh ~/ward-vm/qsti/qemu "$BW_VM_DIR"
qemu-img create -f qcow2 -b ~/ward-vm/qsti/qemu/output/disk-qemu.vmdk -F vmdk "$BW_VM_DIR/qsti-overlay.qcow2"
tools/qemu/vm/boot-ifs.sh                # add BW_VNC=42 to watch the screen on 127.0.0.1:5942
python3 tools/qemu/vm/serial-key.py      # ssh key for qnxuser, over the serial console
tools/qemu/vm/install_fresh.sh           # binaries, libs, models, clips -> /data/bedwatch, /data/share/sensor
tools/qemu/vm/rsu.sh 'sh /data/bedwatch/qsti_sensor.sh; sh /data/bedwatch/qsti_start_ward.sh'
tools/qemu/vm/rsu.sh 'cat /dev/nursecall/status'
```

QNX pieces used: Sensor Framework file cameras read through **libcamapi**; **message passing**
(`name_attach`, `MsgSend`/`MsgReceive`/`MsgReply`, pulses, `ConnectClientInfo`); a **resource manager**
(`resmgr_attach`, `/dev/nursecall`); **SLM** (start order, restarts); **HAM** (`ham_attach_self`,
heartbeats, SIGKILL on a missed beat); **secpol** (`secpol_transition_type`, per-process types) and
`procmgr_ability`; `SCHED_FIFO` priorities with the `procnto -P` cap; **slog2**, **tracelogger**
user events; **Screen** for the board. File-by-file list: [Where the QNX work is](#where-the-qnx-work-is).
The filmed sessions are reproducible: `tools/demo/` (VNC recorder for the guest screen, terminal recorder,
step files) and `submission/raw/`.

## The QNX parts, by the clock

Ward clock time when each part first matters, its file, then what we measured on the guest (QNX 8.0 quick-start image in QEMU, x86_64, 4 vCPU, 1 GB; every path is under `evidence/guest/`).

- **11:25:01. `procnto -P 20` and SLM priorities** (`tools/qemu/vm/ward_ifs_cap20.sh`, `system/slm/bedwatch.slm.xml`). A login can't schedule at 20 or above, and BedWatch runs at 21-73. SLM gives the eyes, the call aggregator, the contact drivers and the board separate uids and secpol types. The login's best attack is FIFO 19 spinners on all four CPUs; we measured it at each step on the way to the final priorities (`cap-P20/`, `lockdown/README.md`):

| Priorities | What the spinners starve | Beds |
|---|---|---|
| eyes 12f, under the cap | the eyes | 2 beds MONITOR SILENT in 1 s (a call) |
| eyes 22f, camera service 10r | the camera: 7.8 fps | 2 beds CAN'T SEE BED (a call) |
| eyes 22f, camera service 30r | nothing BedWatch uses: 15.0-15.1 fps | all 4 keep reporting, no false call |

- **11:25:08. `secpol_transition_type`** (`src/qnx/eye_os_qnx.cpp`). Each eye seals itself after loading its models. In `bw_eye_sealed_t` it can't open the vault for reading or writing, so it has nowhere to put a frame (`policy-quickstart-1210/seal-check.txt`).
- **11:25:09. camapi over Sensor Framework file cameras** (`src/qnx/capture_camapi.cpp`). Four real clips on camera units 2-5, each frame a pulse under `TimerTimeout`. A frame read on the guest matches the host decode: 0 of 921,600 bytes differ (`run3-bgra/frame-parity-bed2.txt`).
- **11:25:10. `MsgSend` with `_msg_info` binding.** An eye sends posture and keypoints, never a picture; the aggregator ties each sender to its bed from the kernel's client info. Eye to aggregator: median 0.02 ms (`run5-latency/`).
- **11:38:07. `timer_create` deadline pulses.** One missed second of reports and the bed is MONITOR SILENT with its contact closed. With four spinners at 20r above the eyes, the pulses fired 1000.5-1000.7 ms after each bed's last report and every 1000.97-1001.03 ms after that (72 deadlines, `trace-hog20/`).
- **11:38:15. HAM and SLM** (`ham_attach_self`, SIGKILL after two missed beats). On a quiet guest HAM's kill lands 1.06 s after MONITOR SILENT, and SLM's new eye is up 1.8 s after the call (`quiet-guest-1210/`).
- **Contacts: `resmgr_attach` + `io_devctl`** (`src/qnx/nursecall_resmgr.cpp`). Latched calls live in `/dev/nursecall`; a separate driver writes `/dev/bw-contacts/<bed>`. We `kill -9`'d the driver: SLM restarted it alone, every line came back CLOSED, and the lines were back in step 271 ms later; `/dev/nursecall` and the aggregator kept their pids and their latched calls (`contact-lines-1210/`).
- **11:39:02. `ConnectClientInfo`.** Only the board's uid may clear a call. The board is a QNX Screen app, and every board shot in the video is grabbed from the guest's display.

A hands-on codelab for the camera half of this: [docs/codelab/](docs/codelab/README.md). Play a recorded video into
camapi as a file camera, and have HAM kill a stalled reader and SLM restart it, in eleven steps with the output of a
clean run under each. `check_outputs.py` checks a run against the page (30 checks); three clean runs on new overlays
pass 30 of 30. Step 10 is a finding: a SIGKILL from priority 253 leaves the file camera unable to serve the next reader.

## The problem on the ward

Patients fall in hospital all the time: about 700,000 to 1,000,000 falls a year in US hospitals (AHRQ,
*Preventing Falls in Hospitals* toolkit) and about 250,000 reported inpatient falls a year in England's
acute, community and mental-health trusts (NHS Improvement, *The incidence and costs of inpatient falls in
hospitals*, 2017). In the US,
medical costs attributable to falls were about $50.0 billion in 2015, $28.9
billion of it Medicare for non-fatal falls (Florence et al., *J Am Geriatr Soc*
2018, PMID 29512120), and CMS counts "Falls and Trauma" as a hospital-acquired
condition it does not pay extra for. In the UK, one NHS dementia ward recorded
5.4 falls per 1,000 occupied bed days before a quality-improvement programme
took it to 1.4 (Sorlie et al., *BMJ Open Quality* 2026, PMID 42225373).

The usual tool for a patient at risk of getting up alone is a pressure-pad
bed-exit alarm, which only knows once the weight has left the mattress. A camera can
see the patient sit up and put their feet down first, and it can also tell the
ward when it is not seeing anything at all. Being filmed is a main objection
older adults raise to cameras (Tham et al., *Innovation in Aging* 2025, PMID
39968358; Maidhof et al., *Front Public Health* 2023, PMID 37469701), so here
privacy is enforced by the operating system: the only process that can open
the camera cannot write a file.

The alarm path is safety-critical and time-bound: a frame becomes a contact
closure through three processes, and the system must still raise a call when
any of them stalls. That is what a microkernel with message passing, priority
scheduling and supervised restarts is for.

## How it works

```
 camera (Sensor Framework, libcamapi)
   │ frame-ready pulse
 bw-eye  ×1 per bed      SCHED_FIFO 22   secpol bw_eye_t -> bw_eye_sealed_t   HAM heartbeat
   │  view check (dark / blocked / moved / frozen) -> YOLOX-tiny + RTMPose-t (ONNX Runtime)
   │  -> posture state machine
   │  BedReport (17 keypoints, posture, stage; no pixels)   MsgSend, 800 ms send timeout
 bw-callmux              SCHED_FIFO 70   one channel, _NTO_CHF_FIXED_PRIORITY
   │  per-bed timer_create() deadline: a silent bed -> MONITOR SILENT
   │  each eye bound to its bed and pid; staff actions only from the board's uid
   │  sensitivity, latching, ack/clear/pause, priority order
   │  relay driven from a second thread (71): a hung relay cannot hold a deadline
 bw-nursecall            SCHED_FIFO 72   resource manager /dev/nursecall/{ctl,status}
   │  one contact per bed; watchdog thread (73, 20 ms) from boot: controller silent
   │  500 ms, never seen within 5 s of start, or handler stuck -> all contacts close
   │  line-writer thread (72): each contact's level to its line, re-sent every 500 ms
 bw-contacts             SCHED_FIFO 72   resource manager /dev/bw-contacts/<bed>, "1" closed / "0" open
   │  writes from bw-nursecall's uid only; the stand-in for the relay board's GPIO lines
 ward nurse-call system / corridor dome lights

 bw-board  (SDL2, 21r)          MsgSend MSG_BOARD_GET 10 Hz, staff actions back
 HAM                             kills an eye that misses 2 one-second heartbeats (ham_action_notify_signal)
 SLM                             start order; restarts every process that ends, eyes included
```

Bed-exit stages, from the posture state machine (`src/core/posture.cpp`):
lying → sat up → legs over the edge → standing / out of bed, plus on the floor.
A bed arms once the patient has been settled in it for a second. Each bed is
set to call when the patient sits up, puts their legs over the edge, or
stands. Calls latch until staff clear them. Clearing does not disarm the bed:
it quiets only what the patient was doing when the nurse cleared it, so a
patient told "stay there" on the edge who then stands calls again. The clear
lasts until the patient settles: lying back ends it at once, sitting up only
once they have stayed sat up for 3 s (one sit-up frame between two edge frames
does not re-sound a call the nurse has just cleared). A pause for care (at
most 60 minutes) quiets getting up and can't-see calls; it never quiets a
fall or a silent monitor, and when it ends a patient who is still up calls at
once. Nobody has to switch a bed back on: it re-arms by itself when the pause
runs out (slog2 `bed N re-armed: pause ran out, nobody pressed anything`). While
it is paused, the board lists it under the calls with its re-arm clock, shows
"re-arms in m:ss" across the room (amber in the last minute) and counts it as
paused in the header; for a minute afterwards the room carries "Re-armed by
itself N s ago". On the QNX guest: paused 16:47:51.441, re-armed and calling
16:48:51.445 (`evidence/guest/features-1210/pause-bed1.txt`).

Silence and blindness are calls too:

- a bed whose eye stops reporting for 1 s is MONITOR SILENT; if the bed was
  armed and the outage lasted 3 s or more (or the eye came back unarmed), the
  call stays until a nurse has checked the patient and cleared it;
- if an armed patient last seen in bed vanishes from view for 5 s without
  being seen getting up (covers, low light, or gone unseen), the eye reports
  "can't find the patient" instead of quietly disarming;
- the camera handing over the same picture for 3 s is a frozen camera.

If the aggregator itself restarts, it reads back what the relay is doing before
it sends anything (`CallMux::adopt`, `src/core/relay_pump.cpp`): patient calls
and MONITOR SILENT stay until a nurse clears them (nobody was watching the
patient in between), a CAN'T SEE contact is held until that bed's eye reports,
and a relay that went into fail-safe is kept there until every bed has
reported again. The first-report grace is then 2 s, not the 20 s a cold boot
gives the eyes to load their models. From then on the relay driver compares
every bed's commanded contact with the call on every 100 ms cycle, and the
board shows a contact that disagrees with the call for over a second as the
call the corridor is showing, with "Clear call" to open it.

"Can't see the bed" is graded every frame (`src/vision/view_check.cpp`): too
dark, no detail (covered lens), camera moved (phase correlation against a
64x48 edge map learned at setup; the aggregator keeps it, so an eye restarted
after a knock compares against the setup view), frozen, or a person whose
pose cannot be read. The aggregator judges it over a 2 s window, so one clear
frame in ten does not hide a covered lens.

## Where the QNX work is

| Source | What it calls on QNX |
|---|---|
| `src/qnx/callmux_qnx.cpp` | `ChannelCreate(_NTO_CHF_FIXED_PRIORITY \| _NTO_CHF_DISCONNECT)` (no `_NTO_CHF_UNBLOCK`, so an eye's send timeout and HAM's kill work even when the aggregator is frozen), `dispatch_create_channel()`, `name_attach()`, `MsgReceive()` into a 64-bit `rcvid_t`, `MsgReply()` / `MsgError()`, `_msg_info` pid and scoid to bind each eye to its bed, `ConnectClientInfo()` to accept staff actions only from the board's uid, `_IO_CONNECT` handling, `_PULSE_CODE_DISCONNECT`, per-bed `timer_create()` + `SIGEV_PULSE_INIT` deadline pulses, `ConnectAttach(_NTO_SIDE_CHANNEL)`; relay calls only from the `RelayDriver` thread (`src/core/relay_driver.cpp`), because a REPLY-blocked client of the relay's `_NTO_CHF_UNBLOCK` resource-manager channel is not released by its timeout |
| `src/qnx/nursecall_resmgr.cpp` | `dispatch_create()`, `resmgr_attach()` for `/dev/nursecall/ctl` and `/dev/nursecall/status`, `iofunc_func_init()`, `iofunc_attr_init()`, `io_read` (`iofunc_read_verify`, `_IO_SET_READ_NBYTES`, one snapshot per OCB), `io_close_ocb`, `io_devctl` (`iofunc_devctl_default`, `_DEVCTL_DATA`, `_RESMGR_PTR`; every contact re-driven when fail-safe ends), watchdog on its own `pthread_create()` thread with `clock_nanosleep(TIMER_ABSTIME)` and `pthread_mutex_trylock()` so a stuck handler cannot hold it off (no watchdog thread means exit), `dispatch_block()` / `dispatch_handler()` |
| `src/qnx/contacts_stub.cpp` | bw-contacts: `resmgr_attach()` per bed under `/dev/bw-contacts/`, `io_write` (`iofunc_write_verify`, `resmgr_msgget()`, `_IO_SET_WRITE_NBYTES`) with the attr owned by bw-nursecall's uid so nobody else can move a line; bw-nursecall's line-writer thread sends each level as one `_IO_WRITE` with `MsgSendv()` under `TimerTimeout()` and reopens a line after a driver restart |
| `src/qnx/nursecall_dcmd.h` | `__DIOTF` / `__DION` / `__DIOF` devctl codes in `_DCMD_MISC` |
| `src/qnx/eye_link_qnx.cpp` | `name_open()`, `MsgSend()` under `TimerTimeout(_NTO_TIMEOUT_SEND \| _NTO_TIMEOUT_REPLY)`; relay devctls built as `io_devctl_t` and sent with `MsgSendv()` (a call TimerTimeout documents; `devctl()` is not in its list); `name_open()`/`open()` bounded by a `SIGEV_SIGNAL_THREAD` timer |
| `src/qnx/capture_camapi.cpp` | `camera_open()`, `camera_set_vf_property()`, `camera_start_viewfinder()`, `camera_enable_viewfinder_event(CAMERA_EVENTMODE_READONLY)`, `MsgReceivePulse()` with one absolute `TimerTimeout(TIMER_ABSTIME)` per frame, `camera_get_viewfinder_buffers()` (frame timestamp checked for a stuck buffer), `camera_return_buffer()`, `camera_disable_event()` |
| `src/qnx/eye_os_qnx.cpp` | `secpol_transition_type(NULL, "sealed", 0)`, `procmgr_ability()` (deny + lock spawn/fork), `ham_attach_self()` (on `EEXIST` after a restart: `ham_entity_handle()` + `ham_detach_self()` and attach again), `ham_condition(CONDHBEATMISSEDHIGH)`, `ham_action_notify_signal(SIGKILL)`, `ham_heartbeat()` |
| `src/qnx/trace.cpp`, `rt.cpp` | `TraceEvent(_NTO_TRACE_INSERTUSRSTREVENT)` at each pipeline stage, `slog2_register()` / `slog2c()`, `pthread_setschedparam(SCHED_FIFO)` |
| `system/secpol/bedwatch.secpol` | types per process, `derive_type bw_eye_t sealed bw_eye_sealed_t`, `allow_attach`, `nonroot pathspace` for the two non-root servers, channel-connect rules: only the eye reaches the camera; the sealed eye reaches no filesystem |
| `system/slm/bedwatch.slm.xml` | start order, one component per eye, `<SLM:user>`/`<SLM:type>` per process, `<SLM:priority>72f/70f/22f/21r` (contact lines, relay and aggregator above 63, the stock ceiling for unprivileged processes; eyes at 22f and the board at 21r, above the `procnto -P 20` cap of our rebuilt image, with the `priority:1-22` / `priority:1-21` abilities coming from their secpol types), `waitfor` paths, `repair restart` |
| `system/bin/bw-ham` | starts HAM in group 521 with umask 007: HAM creates each heartbeat object from its own gid and umask, and without this a non-root eye's `ham_attach_self()` fails with EACCES (found on the QEMU target) |
| `system/secpol/qsti-ward-additions.secpol`, `tools/qemu/` | the policy additions and scripts used to push bedwatch's policy on the running QNX quick-start image and run the checks there |
| `system/cti/` | Custom Target Image snippets: binaries, models, SLM component, sensor `file_camera` on unit 2 playing a real clip |
| `cmake/nto-*.cmake` | `qcc`/`q++` toolchains for x86_64 (QEMU) and aarch64le (Pi 5) |

The decisions (posture, calls, relay watchdog) are in `src/core/`, shared by
the QNX build and the host build, and unit-tested. `src/host/` is a small
Linux adapter (Unix sockets instead of channels, `timerfd` instead of pulses,
Landlock instead of the secpol seal) so the whole ward runs end to end in tests.

## Attacks we ran on QNX (QEMU x86_64, quick-start image, IFS with `-P 20`)

The image's IFS is rebuilt by `tools/qemu/vm/ward_ifs_cap20.sh`, so ordinary users are capped at
priority 19 (`pidin -p 1 arg`: `procnto-smp-instr -mr -d 022 -u 066 -F 2000 -P 20`). The attacker is
qnxuser, uid 1000, with no abilities. bedwatch's install is root-owned (`tools/qemu/qsti_close_doors.sh`).

| Attack (as uid 1000) | Result on the target | Evidence |
|---|---|---|
| Overwrite, rename, replace or append to a bedwatch binary, model, config, SLM file or log; create files in any bedwatch dir | all refused ("Permission denied") | `evidence/guest/lockdown/uid1000-writes.txt` |
| `ham_detach_name` the eyes' HAM heartbeats (`hamdet` probe) — HAM runs `0:521` umask 007, so `/proc/ham/.ctl` and the HAMHBeat objects are group-521 rw | before: in group 521, detach succeeds (hung eye never restarted). After the lockdown drops qnxuser from 521: `ham_connect`/`ham_detach_name` EPERM for all four eyes; the eyes keep gid 521 from their SLM `<user>1202:521`, so attach is unaffected, and a STOPped eye is still SIGKILLed by HAM and restarted by SLM (new pid + new HAMHBeat) | `evidence/guest/ham-detach/` |
| `on -p 63f`, `on -p 20f`, `on -p 21f bw-hog` | "Operation not permitted" | `evidence/guest/cap-P20/` |
| `on -p 19f bw-hog 8 4` (four spinners, top of the user band), eyes at 12f (first -P 20 run) | beds 2 and 4 MONITOR SILENT in 1.0 s (a call, by design); SLM restarted all four eyes | `evidence/guest/cap-P20/` |
| same, eyes 22f, camera service at its default 10-11r | eyes keep running, no MONITOR SILENT, no restart; the camera service dropped to 7.8 fps and beds 2 and 4 went CAN'T SEE BED (contact closed) for 6.5 s, until the hog ended | `evidence/guest/lockdown/attack-19f-*.txt` |
| same, eyes 22f, camera service started at 30r (`qsti_sensor.sh`) | **every bed kept reporting**: 15 fps, no CAN'T SEE, no MONITOR SILENT, no restart; beds 1 and 3 kept their calls | `evidence/guest/lockdown/attack-19f-sensor30*.txt` |

What still degrades during a 19f attack is everything outside bedwatch that sits below the cap. A root
shell's new processes (`cat`, `pidin`) stalled for the 8 s, and **ssh does not answer while the hog
runs**. It comes back when the hog ends.

The attacker must be a real unprivileged user, not root. As shipped, the quick-start image is dangerous
here: `qnxuser` is in groups `sudo` (27) **and `abuild` (2001)**, and `/etc/sudoers.d/01-abuild` grants
`%abuild ALL=(ALL:ALL) NOPASSWD: ALL` — so the login user is **passwordless root** (`sudo -n id` returns
uid 0) and could simply rewrite the root-owned install. `qsti_close_doors.sh` closes this: it removes
`qnxuser` from both groups and disables the `%sudo` / `%abuild` grants. The image's root password is
`root`, so it also locks root's password (shadow hash `*`) and leaves root reachable only by SSH key
(the operator's, used by `tools/qemu/vm/rsu.sh`). After it runs, the `qnxuser` login gets "a password is required"
from `sudo -n id` (and from `sudo -n true`); five guesses at root's password through a real pty (`root`,
`qnxuser`, `qnx`, `password`, empty) each end in "Authentication error" (before the lockdown
`root` gave uid 0: `evidence/guest/root-lock/su-probe.log`), every write to `bin/bw-*` is "Permission denied", and `on -p 20f` / `on -p 63f`
are "Operation not permitted" while `on -p 19f` (top of the user band) still runs: the exact attacker
the 19f runs above model (`evidence/guest/lockdown/deprivileged-user.txt`). No security policy is pushed in
these runs; the separate policy run is in `evidence/guest/secpol/`.

**Clear call on QNX** (`tools/qemu/qsti_clear_call.sh <bed>`, `evidence/guest/clear-call/`): after an
attack latched beds 2 and 4 at MONITOR SILENT, `bw-board -C 2` cleared bed 2 (contact open) and bed 4
stayed latched. `-C` is a test hook. It pushes the keys "2" then "r" into the board's own SDL queue, and
the board's own "r" key handler sends the same `StaffAction::Reset` IPC that the "Clear call" button
sends, through bw-callmux's uid check. This tests the keyboard path. It does not test Screen input
delivery or the button's hit-test: the VM has no input device. The same request from uid 1000 is
refused (`bw_callmux: refused a staff action`).

**Target vs host calls** (`tools/compare_calls.py`, `evidence/guest/compare/`): it diffs each bed's call
labels from the target's slog2 against `bw-ward` on the host for the same clips: 4/4 beds with
`--until-silent`, 3/4 raw (bed 4's attack-induced MONITOR SILENT has no host twin). It compares labels
in order, not timing or cause.

## Results

Measured on GMDCSA24 (MIT), real bedroom footage, split by person; full
method, counting rules, caveats and failures in
[docs/evaluation.md](docs/evaluation.md).

- Pressure pad vs bedwatch, run on the QNX guest (`tools/padrace/race_on_guest.sh`, then
  `bw-eval -R`; `evidence/guest/features-1210/pad-race-qnx.txt`). The pad's moment is the
  labelled standing onset with no pad delay, the pad at its fastest. Test-split exits at "legs
  over the edge": 4 of 4 called before the pad, median 3.43 s ahead (0.17 to 5.97 s). All 8
  exits: 7 of 8 (median 0.62 s); at "sits up" 8 of 8 (median 3.58 s). The same caveat as the
  next point applies: three of the four test-split exits start on the edge of the bed.

- Test split (thresholds tuned on dev only), "legs over edge" setting: **4 of 4 bed exits called
  before the patient stood.** Read that carefully: in 3 of the 4 the patient
  is already sitting on the edge when the clip starts, so the call is simply
  the bed arming (about 1.5 to 2.3 s in). Only one test exit (S3-ADL-03) goes
  lying, sitting, standing; there the call came 5.2 s before the patient
  stood. The whole dataset has two exits from lying or reclining.
- "Stands" setting: all 4 test exits detected, 3 by the exit rule (0.72 to
  0.86 s after the labelled standing onset) and 1 only as an "on the floor"
  call, 1.5 s after the patient went down.
- 2 posture-wrong calls after the patient was settled, in 3.8 minutes of
  in-bed test footage at "legs over edge", 0 at "stands"; plus 1 clip where
  the edge setting called while the patient was still getting into bed. That
  is far too little footage for a false-calls-per-night figure. Across the 24
  test clips of people who never get into bed, the edge setting called once.
- Falls: 15 of 29 test falls called "on the floor"; the detector often loses
  people once they are down.
- End-to-end on the host (`tests/e2e_replay.sh`): exit call about 3 s after
  start-up; a hung eye reported MONITOR SILENT about 1 s after it was
  stopped (1.0 s deadline, polled every 0.1 s); the relay failing safe 0.5 s
  after the aggregator froze; no restart counted for eyes that only
  reconnected; a killed aggregator's replacement adopting the call the relay
  still showed; the aggregator killed while a bed showed MONITOR SILENT and
  that eye then resumed: board and relay both show the call, and "Clear call"
  opens the contact; the relay stopped with requests pending: a bed whose eye
  then went silent was still marked offline about 1 s later, the board showed
  the relay fault, and every contact matched the board once the relay
  answered; a relay with no controller failing safe after its boot grace.
- Host latency, frame to contact closed: median 14 ms idle, 26 ms with 16 CPU
  hogs. Under load, frame-to-aggregator latency reached 962 ms on Linux.
  QNX 8.0 in QEMU (4 vCPU, four eyes): frame to aggregator median 23.7 ms,
  max 196.7 ms with a 4-thread CPU hog below the eyes (13 Nov, ARGB clips);
  re-run on the BGRA clips on a busy host (load ~42): median 34.4 ms, max
  1381 ms, 3 one-second deadlines fired, no report lost; with the hog above the
  eyes the aggregator still fired every bed's 1 s deadline 1000.5-1000.7 ms
  after its last report. BUILDING.md section 4, `evidence/guest/`.

Tests: 93 test cases (84 core, 9 vision) and the end-to-end replay, all
green (`ctest`; the vision tests and the replay need `models/fetch.sh` and the
GMDCSA24 clone first, without them ctest marks the replay Skipped). Adversarial probes (clear or pause with the
patient on the edge, a muted ward, a mis-numbered eye, a long outage on an
armed bed, a mostly covered lens, a lost patient, a frozen or knocked camera,
an aggregator restart with patient and system calls on the relay, a relay
that hangs mid-request, a fall during a pause, a relay with no controller)
are unit tests now (`tests/test_callmux.cpp`, `tests/test_relay_driver.cpp`).

## Privacy

- Frames exist only inside `bw-eye`. Reports carry 17 keypoints in
  bed-relative coordinates (`BedReport`, checked to be under 512 bytes). The
  only other thing that leaves the eye is the 64x48 edge map used to notice a
  moved camera, once, to the aggregator.
- After loading its models and opening the camera, the eye seals itself: on
  QNX it moves into a secpol type with no filesystem connection and loses
  spawn/fork; on the host a Landlock ruleset refuses every write
  (`tests/test_seal.cpp` checks this in a real child process, and the e2e test
  checks every running eye holds no file open for writing beyond its log and
  trace). On QNX (QEMU, policy pushed at run time) `pidin -f a_n` shows every
  eye in `bw_eye_sealed_t`, and that type was refused reading and writing a
  filesystem served in a typed domain (`evidence/guest/secpol/`). On that image
  the system's own /data is untyped, so the full seal needs an image whose
  filesystems are typed.
- Frame buffers are overwritten after each frame.
- No face recognition, no recording, no images on the board.

## Licences

Code: BSD-2-Clause (`LICENSE`). Models (fetched, not committed, `models/fetch.sh`):
RTMPose-t (OpenMMLab, Apache-2.0), YOLOX-tiny (Megvii, Apache-2.0). Fonts: Red
Hat Display/Text/Mono, SIL OFL 1.1 (`assets/fonts/OFL.txt`). Evaluation data:
GMDCSA24, MIT, fetched by the user (BUILDING.md); only derived keypoints are
committed. Vendored: doctest (MIT), stb_truetype (public domain).

Not cleared for patient use.
