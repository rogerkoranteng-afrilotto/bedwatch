#!/bin/sh
# Start the bedwatch ward by hand on the QNX 8.0 QEMU quick-start image, in the
# order the SLM file uses: HAM, relay resource manager, aggregator, four eyes, board.
# Run as root from /data/bedwatch (layout: bin/ lib/ etc/ models/ fonts/).
#   sh run_ward_qsti.sh [beds]      logs: /data/bedwatch/log/*.log
# The quick-start image boots without a security policy (OPT_SECPOL=no), so the
# eyes run with -U (no secpol seal; see BUILDING.md).
B=/data/bedwatch; L=$B/log; N=${1:-4}
cd $B || exit 1
mkdir -p $L
export LD_LIBRARY_PATH=$B/lib
[ -e /proc/ham ] || { $B/bin/ham > $L/ham.log 2>&1 & waitfor /proc/ham 5; }
$B/bin/bw-nursecall -n 4 -w 500 -g 5000 -u 0 > $L/nursecall.log 2>&1 &
waitfor /dev/nursecall/ctl 5 || echo "no /dev/nursecall/ctl"
$B/bin/bw-callmux -w $B/etc/ward.conf > $L/callmux.log 2>&1 &
waitfor /dev/name/local/bedwatch-callmux 5 || echo "no bedwatch-callmux name"
b=1
while [ $b -le $N ]; do
  $B/bin/bw-eye -w $B/etc/ward.conf -b $b -m $B/models -U > $L/eye$b.log 2>&1 &
  b=$((b+1))
done
echo started
