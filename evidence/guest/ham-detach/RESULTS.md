# HAM-detach lockdown (review 8 §3.2)

Own VM ~/ward-vm, ssh port 2235, ifs-P20, 15:36-15:39 GMT 2026-11-15.
Fix: `tools/qemu/qsti_close_doors.sh` drops qnxuser from group 521 (sensor). The eyes
keep gid 521 from their SLM `<user>1202:521` (a primary gid, not /etc/group), so
their `ham_attach_self()` still works; qnxuser loses its write path to HAM.

- 00-before-group.txt         qnxuser re-added to sensor (521) for the baseline.
- 01-detach-before-lockdown.txt  in 521: ham_connect ok, ham_detach_name(bw-eye1-hb)=0 (attack works).
- 02-lockdown-run.txt          qsti_close_doors.sh: `sensor::521:` (qnxuser removed).
- 03-detach-after-lockdown.txt all four eyes: ham_connect / ham_detach_name = EPERM (Permission denied).
- 04-hung-eye-restarted.txt    STOP eye pid 2666533 -> gone; new eye pid 4108325, new bw-eye3-hb object:
                               HAM SIGKILLed the hung eye, SLM restarted it. Recovery intact after the fix.
- 05-attack-19f-short.txt / 05b-hog-qnxuser.txt  qnxuser `on -p 19f bw-hog 7 4` 15:39:10-18; root observer
                               15:39:18-29: 10/10 samples "4 beds ... controller alive"; no MONITOR SILENT
                               in that window. 19f attack still passes after the lockdown.
