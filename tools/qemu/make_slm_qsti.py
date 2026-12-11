#!/usr/bin/env python3
"""Turn system/slm/bedwatch.slm.xml into the variant run on the QEMU quick-start
image, where bedwatch lives in /data/bedwatch instead of the image's /system:

  * paths: /system/bin, /system/etc/bedwatch, /system/share/bedwatch -> /data/bedwatch/...
  * HAM: the SDP's ham binary copied to /data/bedwatch/bin (the image has none)
  * LD_LIBRARY_PATH for the apk libraries the image lacks, stderr to /data/bedwatch/log
  * bw-board is left out: it needs the Screen group, so qsti_board.sh starts it
Types, uids, priorities, abilities, order, waitfor and restart are unchanged. The
policy that names the types (system/secpol/*.secpol, tools/qemu/qsti_policy_blob.sh)
is pushed by qsti_start_ward.sh before our SLM instance starts in bw_slm_t.

  python3 tools/qemu/make_slm_qsti.py system/slm/bedwatch.slm.xml out/bedwatch-qsti.slm.xml

--unsealed (development only, no policy pushed): no <SLM:type>, the eyes get -U
(no seal) and an <SLM:ability> for their priority, and bw-nursecall/bw-callmux
run as root, because registering a path as non-root needs the "pathspace"
ability, which only the policy grants.
"""
import re, sys

src, dst = sys.argv[1], sys.argv[2]
secpol = "--unsealed" not in sys.argv[3:]
s = open(src).read()
s = s.replace("/system/bin/", "/data/bedwatch/bin/").replace("/system/etc/bedwatch/", "/data/bedwatch/etc/")
s = s.replace("/system/share/bedwatch/models", "/data/bedwatch/models").replace("/system/share/bedwatch/fonts", "/data/bedwatch/fonts")
s = s.replace("/proc/boot/ham", "/data/bedwatch/bin/ham")  # bw-ham's argument
if not secpol:
    s = re.sub(r"\n\s*<SLM:type>[^<]*</SLM:type>", "", s)
    # No type to carry the eyes' and the board's priority ability: SLM grants it.
    for name, top in (("bw-eye", 22), ("bw-board", 21)):
        s = re.sub(r'(<SLM:component name="%s\d*">.*?<SLM:user>[^<]*</SLM:user>)' % name,
                   r"\1\n    <SLM:ability>nonroot,allow,priority:1-%d</SLM:ability>" % top, s, flags=re.S)
    s = re.sub(r"(<SLM:args>-w /data/bedwatch/etc/ward.conf -b \d+ [^<]*)</SLM:args>", r"\1 -U</SLM:args>", s)

def add_env(m):
    name = m.group(1)
    return (m.group(0) + f'\n    <SLM:envvar>LD_LIBRARY_PATH=/data/bedwatch/lib</SLM:envvar>'
            f'\n    <SLM:stderr>/data/bedwatch/log/{name}.log</SLM:stderr>'
            f'\n    <SLM:stdout>/data/bedwatch/log/{name}.log</SLM:stdout>')
s = re.sub(r'<SLM:component name="([^"]+)">', add_env, s)
# Without the policy nothing grants "pathspace" (the image locks abilities,
# OPT_ABLELOCK=yes, so <SLM:ability> for it fails with EINVAL, tried on the
# target): unsealed runs start the two servers as root.
for name in ("bw-contacts", "bw-nursecall", "bw-callmux") if not secpol else ():
    s = re.sub(r'(<SLM:component name="%s">.*?)\n\s*<SLM:user>[^<]*</SLM:user>' % name, r"\1", s, flags=re.S)
# The board runs separately on the quick-start image (qsti_board.sh: Screen needs
# the screen group), so it is left out here.
s = re.sub(r'\n  <SLM:component name="bw-board">.*?</SLM:component>\n', "\n", s, flags=re.S)
open(dst, "w").write(s)
