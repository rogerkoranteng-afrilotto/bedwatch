#!/bin/sh
# The contact lines on the target, under the policy (run as root after qsti_start_ward.sh):
#   1. every line reads what /dev/nursecall/status says;
#   2. bw-contacts killed: SLM restarts it alone (the relay and the aggregator keep
#      their pids and their latched calls) and the lines are back in step within 0.5 s;
#   3. bw-contacts stopped (SIGSTOP) for 3 s: the relay's watchdog and status stay
#      live, a bed that calls meanwhile reaches its line once the driver runs again.
st() { grep '^bed' /dev/nursecall/status; }
lines() { for b in 1 2 3 4; do printf "line %d=%s " $b "$(cat /dev/bw-contacts/$b)"; done; echo; }
pid() { pidin -p $1 -F "%a" | tail -1; }
echo "$(date +%T) 1. status and lines"; st; lines
cpid=$(pid bw-contacts); npid=$(pid bw-nursecall); mpid=$(pid bw-callmux)
echo "$(date +%T) 2. kill -9 bw-contacts ($cpid); nursecall $npid, callmux $mpid"
kill -9 $cpid
i=0
while [ $i -lt 30 ]; do
    [ -e /dev/bw-contacts/4 ] && [ "$(pid bw-contacts)" != "$cpid" ] && break
    sleep 0.1; i=$((i+1))
done
echo "$(date +%T) new bw-contacts $(pid bw-contacts) after ${i}x100 ms; right after:"; lines
sleep 0.6
echo "$(date +%T) +0.6 s:"; lines; st
echo "nursecall now $(pid bw-nursecall) (was $npid), callmux now $(pid bw-callmux) (was $mpid)"
cpid=$(pid bw-contacts)
echo "$(date +%T) 3. SIGSTOP bw-contacts ($cpid) for 3 s"
kill -STOP $cpid
sleep 1; echo "$(date +%T) relay while the line driver is stopped:"; head -1 /dev/nursecall/status; st
sleep 2; kill -CONT $cpid; sleep 0.6
echo "$(date +%T) CONT +0.6 s:"; lines; st
slog2info | grep -E "bw_contacts|contact [0-9] line|slm: \[(DEATH|START)\] Component 'bw-(contacts|nursecall|callmux)'" | tail -14
