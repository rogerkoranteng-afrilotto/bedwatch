#!/bin/sh
# Make the bedwatch install on the QEMU quick-start image root-owned and read-only
# for everyone else, so an ordinary user (qnxuser, uid 1000, also in group 521)
# cannot replace a safety binary, a model or the ward config. Run as root, before
# qsti_start_ward.sh. Idempotent.
#   bin/ etc/ models/ lib/ fonts/   root:root, dirs 755, files 644 (bin/* 755)
#   log/                            root:root 755; one log file per component,
#                                   owned by that component's SLM uid, 0644
B=/data/bedwatch
chown root:root $B && chmod 755 $B
for d in bin etc models lib fonts; do
    [ -d $B/$d ] || continue
    chown -R root:root $B/$d
    find $B/$d -type d -exec chmod 755 {} +
    find $B/$d -type f -exec chmod 644 {} +
done
find $B/bin -type f -exec chmod 755 {} +
mkdir -p $B/log && chown root:root $B/log && chmod 755 $B/log
# uids from etc/bedwatch-qsti.slm.xml (make_slm_qsti.py, the policy run); BW_UNSEALED=1 for an
# --unsealed config, where the two servers run as root
if [ -n "${BW_UNSEALED:-}" ]; then CT=0; NC=0; CM=0; else CT=1204; NC=1200; CM=1201; fi
for c in bw-contacts:$CT bw-nursecall:$NC bw-callmux:$CM bw-ham:0 bw-eye1:1202 bw-eye2:1202 bw-eye3:1202 bw-eye4:1202; do
    n=${c%%:*}; u=${c##*:}
    touch $B/log/$n.log && chown $u:0 $B/log/$n.log && chmod 644 $B/log/$n.log
done
touch $B/log/slm.out && chown root:root $B/log/slm.out && chmod 644 $B/log/slm.out

# --- Close the QSTI passwordless-root hole (review 6) ---
# The quick-start image puts qnxuser (uid 1000) in groups `sudo` (27) and
# `abuild` (2001), and ships `%abuild ALL=(ALL:ALL) NOPASSWD: ALL` in
# /etc/sudoers.d/01-abuild, so the login user is passwordless root and could
# rewrite everything the ownership pass above locks down. Remove qnxuser from
# both groups and disable the two group sudo grants, leaving only root's own
# rule in /etc/sudoers. After this, `sudo -n true` and `su` fail for qnxuser.
# Idempotent.
# Strip qnxuser (and any member) from the two privileged groups. The empty
# member field is what matters; QNX sed has no \| alternation, so loop per group.
for g in sudo abuild; do
    grep -q "^$g:" /etc/group && sed -i "/^$g:/ s/^\($g:[^:]*:[0-9]*:\).*/\1/" /etc/group
done
# qnxuser also leaves `sensor` (521) (review 8 §3.2). bw-ham runs `0:521` umask 007,
# so /proc/ham/.ctl and the per-eye HAMHBeat objects are group-521 read/write; a
# uid-1000 login still in 521 could ham_detach_name() the eyes' heartbeats, and a
# hung eye would then never be restarted by HAM. The eyes keep gid 521 from their
# own SLM <user>1202:521</user> entries (a primary gid, not /etc/group membership),
# so the attach path is unaffected. Drop only qnxuser from the group; strip it
# whether it is mid-list, last, or the sole member (QNX sed, no alternation).
grep -q "^sensor:" /etc/group && sed -i '/^sensor:/ { s/\([:,]\)qnxuser,/\1/; s/,qnxuser$//; s/:qnxuser$/:/; }' /etc/group
# Disable the group sudo grants too (belt and suspenders; per file, no alternation).
[ -f /etc/sudoers.d/00-sudo ]   && sed -i 's/^%sudo[[:space:]]/#bedwatch-lockdown-disabled &/'   /etc/sudoers.d/00-sudo
[ -f /etc/sudoers.d/01-abuild ] && sed -i 's/^%abuild[[:space:]]/#bedwatch-lockdown-disabled &/' /etc/sudoers.d/01-abuild
echo "== lockdown: sudo/abuild/sensor groups + grants =="
grep -E "^(sudo|abuild|sensor):" /etc/group
grep -nE "^#?.*%(sudo|abuild)" /etc/sudoers.d/00-sudo /etc/sudoers.d/01-abuild

# --- Close QSTI hole #2 (review 7): root's password on the image is "root" ---
# so qnxuser could still `su` to root. Lock it: root's shadow hash becomes "*"
# (no password matches). Root stays reachable for the operator by SSH key only:
# root gets the same authorized_keys as qnxuser (the key serial-key.py
# installed), and an sshd drop-in read before the image's `PermitRootLogin no`
# allows key-only root login (password root login stays refused).
# tools/qemu/vm/rsu.sh uses that key once sudo is gone.
RH=$(grep '^root:' /etc/passwd | cut -d: -f6); RH=${RH:-/root}
# (the image ships root keys that are not ours: append, don't replace)
mkdir -p $RH/.ssh; touch $RH/.ssh/authorized_keys
[ -s ~qnxuser/.ssh/authorized_keys ] && while read -r k; do
    grep -qF "$k" $RH/.ssh/authorized_keys || echo "$k" >> $RH/.ssh/authorized_keys
done < ~qnxuser/.ssh/authorized_keys
[ -d $RH/.ssh ] && chown -R root:root $RH/.ssh && chmod 700 $RH/.ssh && chmod 600 $RH/.ssh/authorized_keys
if [ -d /etc/ssh/sshd_config.d ] && [ ! -f /etc/ssh/sshd_config.d/00-bedwatch-root.conf ]; then
    echo "PermitRootLogin prohibit-password" > /etc/ssh/sshd_config.d/00-bedwatch-root.conf
    chmod 444 /etc/ssh/sshd_config.d/00-bedwatch-root.conf
    slay -s HUP sshd
fi
grep -q '^root:' /etc/shadow && sed -i 's/^root:[^:]*:/root:*:/' /etc/shadow
echo "== lockdown: root shadow entry: $(grep '^root:' /etc/shadow | cut -d: -f1-2); root keys: $RH/.ssh/authorized_keys"

ls -ld $B $B/bin $B/etc $B/models $B/log; ls -l $B/bin $B/etc $B/log
