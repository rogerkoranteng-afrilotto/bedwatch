#!/bin/sh
# Restart the Sensor Framework service on the QEMU quick-start image with
# bedwatch's camera config: units 2-5 = file_cameras playing the four bed clips
# (/data/share/sensor/bedwatch-bed{1..4}.mov, made by tools/make_mov.sh).
# Same command line as the image's post_start.~30.sensor_framework, other -c.
# Run as root. Started at BW_SENSOR_PRIO (default 30r) so threads that inherit it sit above the
# procnto -P 20 user cap (threads the service sets explicitly keep their own priority).
slay -f sensor >/dev/null 2>&1
sleep 1
on -p ${BW_SENSOR_PRIO:-30}r sensor -U 521:521 -r /data/share/sensor -c /data/bedwatch/etc/sensor_bedwatch.conf </dev/null >/dev/null 2>&1
for u in 1 2 3 4 5; do waitfor /dev/sensor/camera$u 10 || echo "no camera$u"; done
ls /dev/sensor
