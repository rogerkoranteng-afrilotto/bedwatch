#!/bin/sh
# Push bedwatch's policy on the running quick-start image, then start the ward
# under it: our SLM instance in bw_slm_t, which starts every component in its
# own type and uid (etc/bedwatch-qsti.slm.xml, make_slm_qsti.py).
# Called by qsti_start_ward.sh after the lockdown. A reboot drops the policy again.
B=/data/bedwatch
# secpolpush reads /proc/boot/secpol.bin, and other components look for the
# policy there after the push too; /proc/boot is the IFS, so add a procmgr link.
ln -sPf $B/etc/ward-policy.bin /proc/boot/secpol.bin || exit 1
secpolpush || exit 1
echo "policy pushed"
# SLM opens each component's log as that component's uid: qsti_close_doors.sh has made
# log/ root 755 with one file per component, owned by the uid it runs as.
on -T bw_slm_t slm -n /dev/slm-bedwatch -V -v $B/etc/bedwatch-qsti.slm.xml </dev/null >$B/log/slm.out 2>&1 &
