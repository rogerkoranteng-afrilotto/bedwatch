#!/usr/bin/env python3
"""Write the CTI snippet system/cti/snippets/slm.~70.custom.bedwatch from
system/slm/bedwatch.slm.xml: the components and the module, without the
<SLM:system> wrapper (the image's SLM file supplies it).

  python3 tools/slm_to_cti.py            rewrite the snippet
  python3 tools/slm_to_cti.py --check    exit 1 if the snippet is out of date (ctest: cti_snippet)
"""
import pathlib, re, sys

root = pathlib.Path(__file__).resolve().parent.parent
xml = (root / "system/slm/bedwatch.slm.xml").read_text()
snippet = root / "system/cti/snippets/slm.~70.custom.bedwatch"

body = re.search(r"<SLM:system>\n(.*)</SLM:system>", xml, re.S).group(1)
want = ("<!-- slm.~70.custom.bedwatch: bedwatch components, generated from system/slm/bedwatch.slm.xml\n"
        "     by tools/slm_to_cti.py; edit the xml, not this file. -->\n\n" + body)

if "--check" in sys.argv[1:]:
    if snippet.read_text() != want:
        print(f"{snippet.relative_to(root)} is out of date: run python3 tools/slm_to_cti.py", file=sys.stderr)
        sys.exit(1)
    print("cti snippet matches the SLM xml")
else:
    snippet.write_text(want)
