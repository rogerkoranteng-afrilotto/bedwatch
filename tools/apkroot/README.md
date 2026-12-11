# tools/apkroot

`bw_apkroot.py` fills a directory with the QNX 8.0 packages bedwatch cross-compiles
against, taken from QNX's public apk repository (https://repo.oss.qnx.com): camapi
and the Sensor Framework headers for the bedside camera, ONNX Runtime 1.24.4 and
OpenCV 4.12 for the inference path, SDL2/SDL3 for the ward board, and LLVM libc++
with its headers. The libc++ is there because the apk C++ libraries use libc++ ABI v1
while the SDP's `q++` uses v2 (BUILDING.md, "Two compilers").

Python standard library only; no apk-tools, no openssl. Run it with `python3 -I`
from outside the target and cache directories:

    python3 -I tools/apkroot/bw_apkroot.py --arch x86_64 --plan
    python3 -I tools/apkroot/bw_apkroot.py --arch x86_64    --into "${QNX_SYSROOT_PREFIX:-$HOME/qnx-sysroot-}x86_64"
    python3 -I tools/apkroot/bw_apkroot.py --arch aarch64le --into "${QNX_SYSROOT_PREFIX:-$HOME/qnx-sysroot-}aarch64le"

- `--plan` resolves the package set and prints it without downloading packages.
- `--extra PKG` adds a package (repeatable). `--cache DIR` moves the download cache
  (default `~/.cache/bw-apkroot`). `QNX_SDP` (default `~/qnx800`) is only read, to
  report which `so:` dependencies the SDP already covers.
- `--into` defaults to `~/qnx-sysroot-<arch>`. It must be empty or a directory this
  tool filled before; it keeps its own record in `<dir>/.bw-apkroot/`, one file per
  package, and writes `PACKAGES.txt`, which the CMake toolchain files check for.

How it treats downloads: the repo signing key must match a pinned SHA-256; each
APKINDEX must carry a valid RSA signature from that key; each package must match
the index size and control-stream SHA-1, and its data stream must match the
`datahash` in its `.PKGINFO`. Unpacking refuses absolute paths, `..`, device nodes,
fifos and links that lead out of the directory, strips setuid bits, and never runs
package install scripts. A second run changes nothing; a package whose version
moved is removed file by file and replaced, and one no longer needed is removed.

About 620 MB per architecture. Nothing it downloads belongs in git.
