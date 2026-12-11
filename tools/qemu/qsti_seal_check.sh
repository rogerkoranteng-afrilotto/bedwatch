#!/bin/sh
# Checks with bedwatch's policy pushed and the ward running under it
# (qsti_secpol_start.sh). Run as root from /data/bedwatch.
B=/data/bedwatch; export LD_LIBRARY_PATH=$B/lib
try() { label=$1; shift; out=$("$@" 2>&1); rc=$?; echo "[$label] rc=$rc ${out:-}"; }
echo "=== types and uids"
pidin -f a_n | grep -E "bw-|ham|slm" | sort -u
for p in $(pidin -f an | awk '/bw-|bedwatch\/bin\/ham/ {print $1}' | sort -u); do pidin -p $p -f "aUV" | tail -1; done
echo "=== who may talk to the relay and the aggregator"
try "root shell, untyped: cat status"        cat /dev/nursecall/status
try "bw_board_t uid 1203: cat status"        on -T bw_board_t -u 1203:1203 cat /dev/nursecall/status
try "bw_board_t uid 1203: write ctl"         on -T bw_board_t -u 1203:1203 sh -c 'echo x > /dev/nursecall/ctl'
try "bw_eye_sealed_t: cat status"            on -T bw_eye_sealed_t -u 1202:521 cat /dev/nursecall/status
try "bw_eye_t: cat status"                   on -T bw_eye_t -u 1202:521 cat /dev/nursecall/status
try "root shell, untyped: ls callmux name"   ls -l /dev/name/local/bedwatch-callmux
echo "=== storage seal: a QNX6 volume served in type qnx6fs_t"
mkdir -p $B/vault
on -T qnx6fs_t devb-loopback loopback fd=$B/etc/vault.img </dev/null >/dev/null 2>&1 &
lo=$!
waitfor /dev/lo0 5 && mount -t qnx6 /dev/lo0 $B/vault && ls -l $B/vault
try "bw_eye_t: write vault"                  on -T bw_eye_t -u 1202:521 sh -c "echo frame > $B/vault/incoming/from-eye"
try "bw_eye_sealed_t: write vault"           on -T bw_eye_sealed_t -u 1202:521 sh -c "echo frame > $B/vault/incoming/from-sealed"
try "bw_eye_sealed_t: read vault"            on -T bw_eye_sealed_t -u 1202:521 cat $B/vault/README
ls -l $B/vault/incoming
# the volume and its server go again (about 23 MB on a 1 GB guest that the ward needs)
umount $B/vault; kill $lo
echo "=== sealed eyes in slog2"
slog2info | grep -E "sealed|could not seal|refus" | tail -8
