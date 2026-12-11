# Board state line on two lines (2026-12-10)

bw-board built with `tools/build_qnx.sh x86_64` (0 warning lines), run on the test VM in bw_board_t at 21r
with `-s wrap.bmp -t 2` while bed 2 was latched MONITOR SILENT after a restart: the line
"Monitor off 17 s while armed: check patient, then clear / monitor restarted 1x" now breaks at the
separator and stays inside its card. Host: tests/test_board.cpp "a state line wider than its card...".
