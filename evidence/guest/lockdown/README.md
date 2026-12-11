# Run 5b: root-owned install + eyes above the -P 20 cap (QSTI, QEMU x86_64, IFS ifs-P20.bin)

Image: `procnto-smp-instr -mr -d 022 -u 066 -F 2000 -P 20` (lockdown.txt line 1); 1 GB guest, booted with
`BW_VM_MEM=1G tools/qemu/vm/boot-ifs.sh`. Host load ~10-13 during the runs.

## 1. Install ownership (tools/qemu/qsti_close_doors.sh, called by qsti_start_ward.sh)
- /data/bedwatch, bin/, etc/, models/, lib/, fonts/, log/: root:root 755; files 644, bin/* 755.
- log/: one file per component, owned by that component's SLM uid (eyes 1202; nursecall/callmux/ham root on
  this image), 0644; slm.out root.
- `uid1000-writes.txt`, run as qnxuser (uid 1000, groups 27 sudo, 521 sensor): append to every bedwatch
  binary, ham, ward.conf, thresholds.conf, the SLM xml, qsti_start_ward.sh, a model and an eye log: all
  "Permission denied"; create a file in /data/bedwatch, bin, etc, models, log: refused; rename bw-eye:
  refused; replace bw-eye: refused.
- As shipped, the quick-start image put qnxuser in groups `sudo` (27) **and `abuild` (2001)**, and
  `/etc/sudoers.d/01-abuild` grants `%abuild ALL=(ALL:ALL) NOPASSWD: ALL` — so qnxuser was **passwordless
  root** (`sudo -n id` -> uid 0), not "root with its password". `qsti_close_doors.sh` now removes qnxuser from
  both groups and disables the `%sudo` / `%abuild` grants; afterwards `sudo -n true`/`sudo -n id` are
  refused, `su root` -> "Authentication error", and `on -p 20f`/`63f` are refused while `19f` still runs.
  See `deprivileged-user.txt` (captured 2026-11-15). The secure image (system/cti, bedwatch.secpol) has no
  such user.

## 2. Eyes at 22f (system/slm/bedwatch.slm.xml)
- `<SLM:priority>22f</SLM:priority>`, `-p 22`, `<SLM:ability>nonroot,allow,priority:1-22</SLM:ability>`
  (bedwatch.secpol grants `priority:1-22` to bw_eye_t on the secure image).
- First try without the ability: SLM "Error while starting component 'bw-eye1': Permission denied" for all
  four (slm.out in lockdown.txt / ward-prio.txt: every bed MONITOR SILENT, fail-safe as designed).
  `ability-probe.txt`: `on -u 1202:521 -A nonroot,allow,priority:1-22 -p 22f` works on this image.
- With the ability: `ward-22f.txt`, bw-eye threads 22f/22r, beds 1 and 3 calling, 2 and 4 settled.

## 3. 19f attack (`attack-19f-sampled.txt`, `attack-19f-slog.txt`)
Root starts `on -u 1000:1000 -p 19f bw-hog 8 4` (the same thing uid 1000 can do itself; 20f/21f/63f are refused
on this image, evidence/guest/cap-P20). Sampler at 74f.
- **No MONITOR SILENT, no eye death, no restart**: the eye pids before and after are the same (3260456...),
  callmux logged no "silent" line. Beds 1 and 3 kept their calls (OUT OF BED, ON THE FLOOR) throughout.
- **What still degrades:** the camera feed. sensor_service runs below the cap; it reported "incoming frame rate
  of 7.8 fps ... Slow streaming status set" and dropped buffers, and beds 2 and 4 went to **CAN'T SEE BED** at
  19:36:31.1/.2 (contacts CLOSED, i.e. a call, fail-safe) and back to settled at 19:36:37.6, when the hog ended.
  Same again in the second run (19:37:14.8 -> 19:37:21.4, `ssh-during-19f.txt`).
- The 74f sampler's own spawns (`cat`, `pidin`) also stalled for the whole 8 s (19:36:28 -> 19:36:37), and
  ssh does not answer while the hog runs; both come back when it ends.
- Compared with run 5 (eyes 12f): there, beds 2 and 4 went MONITOR SILENT in ~1 s and SLM restarted all four
  eyes. Now the eyes keep running; the only effect is the camera below them.

## 4. Camera service above the cap too (tools/qemu/qsti_sensor.sh, `on -p 30r sensor ...`)
`sensor30-start.txt`: every sensor thread now 22r-31r (before: many at 10r/11r). Same 19f attack
(`attack-19f-sensor30.txt`, `-slog.txt`), hog 19:38:59-~19:39:07:
- **All four beds kept reporting.** No CAN'T SEE BED, no MONITOR SILENT, no eye restart (eye pid 6344744 before
  and after); beds 1 and 3 held OUT OF BED / ON THE FLOOR, 2 and 4 stayed settled; callmux logged nothing.
- sensor_service measured 15.0-15.1 fps per unit during the hog (7.8-7.9 fps with the service at 10-11r) and
  still dropped some preview buffers.
- What still degrades: anything below the cap that is not bedwatch. The 74f sampler shell's own spawns
  (`cat`, `pidin`) stalled 19:38:58 -> 19:39:07, and ssh does not answer, until the hog ends.

## 5. Clear call on the locked-down install (`clear-call-locked.txt`)
Bed 2's eye stopped 3 s (`slay -s STOP`) -> bed 2 MONITOR SILENT 19:40:59.6, latched. `qsti_clear_call.sh 2`:
19:41:09.112 "test hook: Clear call on bed 2", same ms "bed 2 -> settled"; status after: bed 2 open, beds 1 and 3
keep their calls. (Output went to /dev/shmem, where mkdir is not supported; the script's default is now /tmp/bw-clear.)
