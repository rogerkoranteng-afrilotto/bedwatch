#!/bin/sh
# Stop bedwatch's own SLM instance and everything it started, by pid only.
# Never "slay slm": that name also matches the system SLM (/dev/slm-init).
for p in $(pidin -f an | awk '/slm/ {print $1}' | sort -u); do
  pidin -p $p arg | grep -q slm-bedwatch && kill -9 $p
done
for n in bw-board bw-eye bw-callmux bw-nursecall bw-contacts ham; do
  for p in $(pidin -f an | awk -v n="$n" 'index($2, "data/bedwatch/bin/" n) > 0 {print $1}' | sort -u); do
    kill -9 $p
  done
done
sleep 1
pidin -f an | grep -E "bedwatch|slm" || true
