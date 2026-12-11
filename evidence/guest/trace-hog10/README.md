`on -p 45r sh tools/qemu/qsti_latency_load.sh 10 4 30`: one process with four
spinning threads at 10r (tools/qemu/probe/hog.c) while the ward runs (eyes
12f, aggregator 50f, relay 55f); 30 s of tracelogger at 40r. The trace's
thread events show the four hog threads running (about 3,300 dispatches each);
`trace_check` shows no lost user events.

Discarded earlier attempts, for the record: tracelogger at its default 10r
lost user events next to the hogs (false 2.1 s report gaps; the aggregator's
deadline never fired); shell busy loops (`while [ $SECONDS -lt ... ]`) ended
early, so fewer hogs ran than were started.
