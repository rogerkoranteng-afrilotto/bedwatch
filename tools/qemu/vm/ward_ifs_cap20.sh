#!/bin/bash
# Rebuild the quick-start IFS with procnto -P 20 (unprivileged threads capped at 19).
#   tools/qemu/vm/ward_ifs_cap20.sh <qsti qemu dir> <out dir>
# The vendor's ifs.build points at their build tree, so the IFS's own files are
# extracted with dumpifs into a flat dir, the versioned .so names get their
# unversioned links back (dumpifs drops links), and bin/ lib/ lib/dll/ pci/ usr/*
# are made to resolve to that flat dir. startup/procnto come from the SDK.
# Every step is checked and the script stops at the first one that goes wrong:
# a half-extracted IFS builds an image that does not boot, with no error.
# Boot: tools/qemu/vm/boot-ifs.sh <out>/ifs-P20.bin   (or BW_IFS=...; port and paths from ward-env.sh)
set -euo pipefail
die() { echo "ward_ifs_cap20: $*" >&2; exit 1; }
[ $# -eq 2 ] || die "usage: ward_ifs_cap20.sh <qsti qemu dir> <out dir>"
Q=$1; O=$(mkdir -p "$2" && cd "$2" && pwd)
IFS_IN=$Q/output/ifs.bin; BUILD_IN=$Q/output/build/ifs.build
[ -f "$IFS_IN" ] || die "no $IFS_IN (run tools/qemu/vm/extract-qsti.py first)"
[ -f "$BUILD_IN" ] || die "no $BUILD_IN"
source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh" >/dev/null
# Fresh trees every time: files left over from an earlier, different image would
# be picked up by the [search=] path without anyone noticing.
X=$(mktemp -d "$O/x.XXXXXX"); F=$(mktemp -d "$O/flat.XXXXXX")

# 1. Extract. dumpifs's own exit status and messages are kept, not hidden.
if ! (cd "$X" && dumpifs -x -b "$IFS_IN" -d "$X" >"$O/dumpifs-extract.log" 2>&1); then
    cat "$O/dumpifs-extract.log" >&2; die "dumpifs could not extract $IFS_IN"
fi
n=$(find "$X" -maxdepth 1 -type f | wc -l)
[ "$n" -ge 50 ] || die "dumpifs extracted only $n files from $IFS_IN"
for f in startup-script ldqnx-64.so.2 libc.so.6; do
    [ -e "$X/$f" ] || die "extracted IFS has no $f"
done
find "$X" -maxdepth 1 -type f -exec cp -p {} "$F/" \;

# 2. A flat search dir where the build file's paths resolve.
(
    cd "$F"
    for f in *.so.*; do b=${f%%.so.*}.so; [ -e "$b" ] || ln -s "$f" "$b"; done
    for d in bin sbin lib dll pci; do ln -sfn . $d; done
    mkdir -p usr; for d in bin sbin lib libexec; do ln -sfn .. usr/$d; done
)

# 3. The build file: the [search=] line and the procnto line, matched by content.
[ "$(grep -c '^\[search=' "$BUILD_IN")" -eq 1 ] || die "expected one [search=] line in $BUILD_IN"
PROCNTO='procnto-smp-instr -mr -d 022 -u 066  -F 2000'
[ "$(grep -c -- "$PROCNTO\$" "$BUILD_IN")" -eq 1 ] || die "expected one '$PROCNTO' line in $BUILD_IN"
sed -e "s#^\[search=.*\]\$#[search=$QNX_TARGET/x86_64/boot/sys:$F]#" \
    -e "s/$PROCNTO\$/& -P 20/" "$BUILD_IN" > "$O/ifs-P20.build"
grep -q "^\[search=$QNX_TARGET/x86_64/boot/sys:$F\]\$" "$O/ifs-P20.build" || die "search line not rewritten"
grep -q -- "$PROCNTO -P 20\$" "$O/ifs-P20.build" || die "procnto line not rewritten"

# 4. Build, then read the new image back.
(cd "$Q" && mkifs "$O/ifs-P20.build" "$O/ifs-P20.bin.new") || die "mkifs failed"
dumpifs "$O/ifs-P20.bin.new" >"$O/dumpifs-check.log" 2>&1 || { cat "$O/dumpifs-check.log" >&2; die "dumpifs cannot read the new image"; }
grep -q 'proc/boot/procnto-smp-instr' "$O/dumpifs-check.log" || die "new image has no procnto"
python3 -I - "$O/ifs-P20.bin.new" <<'EOF' || die "new image's procnto command line has no -P 20"
import sys
b = open(sys.argv[1], "rb").read()
sys.exit(0 if b"procnto-smp-instr\x00-mr\x00-d\x00022\x00-u\x00066\x00-F\x002000\x00-P\x0020\x00" in b else 1)
EOF
mv "$O/ifs-P20.bin.new" "$O/ifs-P20.bin"
rm -rf "$X"
echo "ok: $O/ifs-P20.bin (procnto ... -F 2000 -P 20; search dir $F)"
