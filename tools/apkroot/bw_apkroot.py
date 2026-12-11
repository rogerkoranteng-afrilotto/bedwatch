#!/usr/bin/env python3
"""bw_apkroot: fetch the QNX 8.0 libraries bedwatch links against into a local root.

bedwatch's bedside and ward-board processes cross-compile against camapi, the
Sensor Framework headers, ONNX Runtime, OpenCV, SDL2 and LLVM libc++. QNX
publishes all of them as apk packages; this tool pulls them straight from that
repository with nothing but the Python standard library.

  python3 -I tools/apkroot/bw_apkroot.py --arch x86_64 --plan
  python3 -I tools/apkroot/bw_apkroot.py --arch x86_64    --into ~/qnx-sysroot-x86_64
  python3 -I tools/apkroot/bw_apkroot.py --arch aarch64le --into ~/qnx-sysroot-aarch64le
  python3 -I tools/apkroot/bw_apkroot.py --arch x86_64 --into DIR --extra sdl2-image-dev

Downloads are treated as hostile input: the signing key is pinned, every index
must carry a valid RSA signature from it, every package is checked against the
signed index before a single byte of it is unpacked, and package scripts are
never run. Always start it with `python3 -I` from outside the root and cache.
"""
import argparse
import base64
import hashlib
import io
import json
import os
import re
import shutil
import sys
import tarfile
import tempfile
import urllib.error
import urllib.request
import zlib

REPO_HOST = "https://repo.oss.qnx.com"
SIGNER = "qnxosd.rsa.pub"
# Pinned when we first pulled the key (2026-11-13). QNX only serves it from the
# repo host, so the pin is what stops a swapped key from being trusted later.
SIGNER_SHA256 = "f197bdaea749ff9f4d3705aeb4d8155d303190bf840f99de7514988054e41aa0"

# Searched in this order; on an exact version tie the earlier repo wins.
# 8.0.5 has ONNX Runtime and the Sensor Framework, 8.0.3 has OpenCV and SDL.
REPOS = (
    "8.0.5/qnx-extra", "8.0.5/extra", "8.0.5/core",
    "8.0.3/qnx-extra", "8.0.3/extra", "8.0.3/core",
)

# What the bedside camera path, the inference path and the ward board need.
WANTED = (
    "qnx-sf-camapi", "qnx-sf-sensor-dev", "qnx-sf-base-dev",
    "opencv-dev",
    "onnxruntime", "onnxruntime-dev",
    "sdl2-compat", "sdl2-compat-dev", "sdl3-dev",
    "sdl2-compat-static",   # SDL2's CMake config refuses to load without the .a files
    # OpenCV and ONNX Runtime were built against LLVM libc++ v1, not the SDP's v2.
    "libc++-dev", "liblocale-shim-dev", "libunwind-dev",
)

# --arch value -> directory name the repo uses for it
REPO_ARCH = {"x86_64": "x86_64", "aarch64le": "aarch64"}

LEDGER_DIR = ".bw-apkroot"
DEFAULT_CACHE = "~/.cache/bw-apkroot"
AGENT = "bw-apkroot/1"


class Refused(Exception):
    """Something about the download or the target dir is not acceptable."""


def say(text):
    print(text, flush=True)


# ---- apk version strings ---------------------------------------------------

_PIECE = re.compile(r"(\d+)|([a-z]+)|(_[a-z]+\d*)|(-r\d+)", re.I)
_PRERELEASE = {"alpha", "beta", "pre", "rc"}


def version_rank(version):
    """A sortable tuple that orders apk versions the way apk does, near enough."""
    rank = []
    for digits, word, suffix, release in _PIECE.findall(version):
        if digits:
            rank.append((2, int(digits), ""))
        elif word:
            rank.append((1, 0, word))
        elif suffix:
            stem = suffix[1:].rstrip("0123456789")
            # 1.0_rc1 comes before 1.0; 1.0_p1 / 1.0_git comes after it
            rank.append((0 if stem in _PRERELEASE else 3, 0, suffix))
        else:
            rank.append((4, int(release[2:]), ""))
    return tuple(rank)


def meets(version, op, bound):
    if not op:
        return True
    a, b = version_rank(version), version_rank(bound)
    if op in ("~", "~="):
        return (version == bound or version.startswith(bound + ".")
                or version.startswith(bound + "-") or a == b)
    checks = {"=": a == b, ">=": a >= b, "<=": a <= b, ">": a > b, "<": a < b}
    return checks.get(op, True)


class Need:
    """One dependency string from an index, e.g. `so:libc.so.6` or `foo>=1.2`."""
    _FORM = re.compile(r"^(!?)([^=<>~]+)(?:(>=|<=|~=|=|>|<|~)(.+))?$")

    def __init__(self, text):
        m = self._FORM.match(text)
        if not m:
            raise Refused(f"unreadable dependency {text!r}")
        self.text = text
        self.conflict = m.group(1) == "!"
        self.name, self.op, self.bound = m.group(2), m.group(3), m.group(4)

    @property
    def pinned(self):
        return self.op == "="


# ---- gzip streams and RSA ----------------------------------------------------

def gzip_parts(blob):
    """An apk is several gzip streams glued together; return each one's raw bytes."""
    parts, at = [], 0
    while at < len(blob):
        z = zlib.decompressobj(16 + zlib.MAX_WBITS)
        z.decompress(blob[at:])
        if not z.eof:
            raise Refused("gzip stream cut short")
        stop = len(blob) - len(z.unused_data)
        parts.append(blob[at:stop])
        at = stop
    return parts


def open_tar(gz_bytes):
    return tarfile.open(fileobj=io.BytesIO(zlib.decompress(gz_bytes, 16 + zlib.MAX_WBITS)), mode="r:")


def _der_take(buf, at, tag):
    """Read one DER element with the given tag at offset `at`; return (body, next offset)."""
    if buf[at] != tag:
        raise Refused("signing key is not an RSA public key we can read")
    size, at = buf[at + 1], at + 2
    if size & 0x80:
        count = size & 0x7F
        size, at = int.from_bytes(buf[at:at + count], "big"), at + count
    return buf[at:at + size], at + size


def rsa_numbers(pem_text):
    """(modulus, exponent) from a PEM SubjectPublicKeyInfo."""
    body = "".join(ln for ln in pem_text.splitlines() if ln and not ln.startswith("-----"))
    der = base64.b64decode(body)
    spki, _ = _der_take(der, 0, 0x30)
    _, at = _der_take(spki, 0, 0x30)          # algorithm identifier
    bits, _ = _der_take(spki, at, 0x03)
    pair, _ = _der_take(bits[1:], 0, 0x30)    # skip the unused-bits byte
    n, at = _der_take(pair, 0, 0x02)
    e, _ = _der_take(pair, at, 0x02)
    return int.from_bytes(n, "big"), int.from_bytes(e, "big")


_DIGEST_INFO = {
    "sha1": bytes.fromhex("3021300906052b0e03021a05000414"),
    "sha256": bytes.fromhex("3031300d060960864801650304020105000420"),
}


def rsa_ok(key, algo, signature, message):
    """PKCS#1 v1.5 check, done by hand so we need neither openssl nor a crypto package."""
    n, e = key
    width = (n.bit_length() + 7) // 8
    if len(signature) != width:
        return False
    tail = _DIGEST_INFO[algo] + hashlib.new(algo, message).digest()
    expect = b"\x00\x01" + b"\xff" * (width - len(tail) - 3) + b"\x00" + tail
    got = pow(int.from_bytes(signature, "big"), e, n).to_bytes(width, "big")
    return got == expect


# ---- the repository ---------------------------------------------------------

class Repo:
    """Talks to the QNX repo host and keeps a download cache."""

    def __init__(self, cache, arch):
        self.cache = cache
        self.arch = REPO_ARCH[arch]
        os.makedirs(cache, exist_ok=True)

    def get(self, url, timeout=120):
        req = urllib.request.Request(url, headers={"User-Agent": AGENT})
        try:
            with urllib.request.urlopen(req, timeout=timeout) as resp:
                return resp.read()
        except urllib.error.HTTPError as err:
            raise Refused(f"{url} answered HTTP {err.code}") from None
        except urllib.error.URLError as err:
            raise Refused(f"could not reach {url}: {err.reason}") from None

    def signer(self):
        keep = os.path.join(self.cache, SIGNER)
        if not os.path.exists(keep):
            raw = self.get(f"{REPO_HOST}/keys/{SIGNER}")
            if hashlib.sha256(raw).hexdigest() != SIGNER_SHA256:
                raise Refused(f"the repo now serves a different {SIGNER}; not trusting it "
                              "until someone checks why")
            with tempfile.NamedTemporaryFile(dir=self.cache, delete=False) as tmp:
                tmp.write(raw)
            os.replace(tmp.name, keep)
        with open(keep, "rb") as fh:
            raw = fh.read()
        if hashlib.sha256(raw).hexdigest() != SIGNER_SHA256:
            raise Refused(f"{keep} has been altered since it was pinned")
        return rsa_numbers(raw.decode("ascii"))

    def signed_body(self, blob, label, key):
        """Return the gzip parts of a signed blob after checking part 0 signs part 1."""
        parts = gzip_parts(blob)
        if len(parts) < 2:
            raise Refused(f"{label} carries no signature")
        with open_tar(parts[0]) as tar:
            sig = next((m for m in tar.getmembers() if m.name.startswith(".SIGN.")), None)
            if sig is None:
                raise Refused(f"{label}: signature stream has no .SIGN entry")
            sig_bytes = tar.extractfile(sig).read()
        for prefix, algo in ((".SIGN.RSA256.", "sha256"), (".SIGN.RSA.", "sha1")):
            if sig.name.startswith(prefix):
                signer = sig.name[len(prefix):]
                break
        else:
            raise Refused(f"{label}: signature kind {sig.name} is not supported")
        if signer != SIGNER:
            raise Refused(f"{label}: signed by {signer}, expected {SIGNER}")
        if not rsa_ok(key, algo, sig_bytes, parts[1]):
            raise Refused(f"{label}: signature check failed")
        return parts

    def package_url(self, build):
        return f"{REPO_HOST}/{build.repo}/{self.arch}/{build.filename}"

    def package_payload(self, build):
        """The checked data stream of one package, from cache or freshly downloaded."""
        shelf = os.path.join(self.cache, "pkgs", build.repo.replace("/", "_"), self.arch)
        os.makedirs(shelf, exist_ok=True)
        keep = os.path.join(shelf, build.filename)
        if os.path.exists(keep):
            with open(keep, "rb") as fh:
                try:
                    return build.unwrap(fh.read())
                except Refused as why:
                    say(f"    cached file rejected ({why}), fetching again")
            os.remove(keep)
        raw = self.get(self.package_url(build), timeout=600)
        payload = build.unwrap(raw)
        with tempfile.NamedTemporaryFile(dir=shelf, prefix=".part-", delete=False) as tmp:
            tmp.write(raw)
        os.replace(tmp.name, keep)
        return payload


class Build:
    """One package version as the signed index describes it."""

    def __init__(self, fields, repo, order):
        self.name, self.version, self.checksum = fields["P"], fields["V"], fields["C"]
        self.repo, self.order = repo, order
        self.size = int(fields.get("S") or 0)
        self.depends = fields.get("D", "").split()
        self.provides = fields.get("p", "").split()

    @property
    def filename(self):
        return f"{self.name}-{self.version}.apk"

    def unwrap(self, raw):
        """Check a downloaded .apk against the index; return its data stream."""
        what = self.filename
        if self.size and len(raw) != self.size:
            raise Refused(f"{what} is {len(raw)} bytes, index says {self.size}")
        parts = gzip_parts(raw)
        if len(parts) != 3:
            raise Refused(f"{what} has {len(parts)} gzip streams, expected 3")
        _, control, payload = parts
        if not self.checksum.startswith("Q1"):
            raise Refused(f"{what}: index checksum {self.checksum[:4]}... is not a Q1 SHA-1")
        seen = "Q1" + base64.b64encode(hashlib.sha1(control).digest()).decode()
        if seen != self.checksum:
            raise Refused(f"{what}: control stream is {seen}, signed index says {self.checksum}")
        with open_tar(control) as tar:
            pkginfo = tar.extractfile(".PKGINFO").read().decode("utf-8", "replace")
        found = re.search(r"^datahash = ([0-9a-f]{64})$", pkginfo, re.M)
        if not found:
            raise Refused(f"{what}: .PKGINFO lists no datahash")
        if hashlib.sha256(payload).hexdigest() != found.group(1):
            raise Refused(f"{what}: data stream does not match its datahash")
        return payload


class Catalogue:
    """Every package version from every repo index, plus who provides what."""

    def __init__(self, repo, key, repos=REPOS):
        self.by_name, self.by_provide = {}, {}
        for order, name in enumerate(repos):
            label = f"{name}/{repo.arch}/APKINDEX"
            try:
                blob = repo.get(f"{REPO_HOST}/{name}/{repo.arch}/APKINDEX.tar.gz")
            except Refused as why:
                say(f"  note: leaving out {name}: {why}")
                continue
            parts = repo.signed_body(blob, label, key)
            with open_tar(parts[1]) as tar:
                text = tar.extractfile("APKINDEX").read().decode("utf-8", "replace")
            count = 0
            for build in self._records(text, name, order):
                self._add(build)
                count += 1
            say(f"  {label}: {count} packages, signature good")
        if not self.by_name:
            raise Refused("not one repository index could be read")

    @staticmethod
    def _records(text, repo_name, order):
        for record in text.strip().split("\n\n"):
            fields = {}
            for line in record.splitlines():
                if len(line) > 2 and line[1] == ":":
                    fields.setdefault(line[0], line[2:])
            if {"P", "V", "C"} <= fields.keys():
                yield Build(fields, repo_name, order)

    def _add(self, build):
        self.by_name.setdefault(build.name, []).append(build)
        for item in build.provides:
            self.by_provide.setdefault(item.split("=")[0], []).append(build)

    def knows(self, name):
        return name in self.by_name or name in self.by_provide

    def choose(self, need):
        """Newest build that fits; earlier repo wins a tie. None when nothing fits."""
        if need.name in self.by_name:
            pool = [b for b in self.by_name[need.name] if meets(b.version, need.op, need.bound)]
        else:
            pool = list(self.by_provide.get(need.name, ()))   # virtual names: no constraint
        if not pool:
            return None
        return max(pool, key=lambda b: (version_rank(b.version), -b.order))


# ---- working out the package set --------------------------------------------

def _follow(build, dep_name):
    """A -dev package's -dev/-headers/build-tool deps are not needed to link."""
    if not build.name.endswith("-dev"):
        return True
    return not (dep_name.endswith("-dev") or dep_name.endswith("-headers")
                or dep_name in ("pkgconfig", "openjpeg-tools"))


class Plan:
    def __init__(self, catalogue, wanted):
        self.picked = {}       # name -> Build
        self.reason = {}       # name -> (requested by, was it an exact pin)
        self.gaps = {}         # dependency text -> set of packages asking for it
        queue = [(w, "(requested)") for w in wanted]
        while queue:
            text, asker = queue.pop(0)
            need = Need(text)
            if need.conflict or need.name.startswith("/"):
                continue
            build = catalogue.choose(need) if catalogue.knows(need.name) else None
            if build is None:
                self.gaps.setdefault(text, set()).add(asker)
                continue
            if build.name.startswith("python3"):
                continue
            if not self._take(build, need, asker):
                continue
            queue.extend((d, build.name) for d in build.depends if _follow(build, Need(d).name))

    def _take(self, build, need, asker):
        held = self.picked.get(build.name)
        if held is not None:
            if held.version == build.version or not need.pinned:
                return False
            if meets(held.version, need.op, need.bound):
                return False
            if self.reason[build.name][1]:
                raise Refused(f"two exact pins on {build.name}: {held.version} and "
                              f"{need.bound} (the second from {asker})")
            # an exact pin beats whatever an unpinned request picked earlier
        self.picked[build.name] = build
        self.reason[build.name] = (asker, need.pinned)
        return True


def sdp_lib(sdp, qnx_arch, soname):
    base = os.path.join(sdp, "target", "qnx", qnx_arch)
    return any(os.path.exists(os.path.join(base, d, soname)) for d in ("lib", "usr/lib"))


# ---- writing into the root --------------------------------------------------

def within(root, path):
    top, real = os.path.realpath(root), os.path.realpath(path)
    return real == top or real.startswith(top + os.sep)


class Root:
    """The target directory plus a per-package ledger of what we put there."""
    _SAFE_NAME = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._+-]*$")

    def __init__(self, path):
        self.path = path
        self.ledger = os.path.join(path, LEDGER_DIR)

    def _entry(self, name):
        if not self._SAFE_NAME.match(name):
            raise Refused(f"package name {name!r} is not safe as a file name")
        return os.path.join(self.ledger, name + ".json")

    def installed(self):
        found = {}
        if os.path.isdir(self.ledger):
            for fn in os.listdir(self.ledger):
                if fn.endswith(".json"):
                    with open(os.path.join(self.ledger, fn)) as fh:
                        rec = json.load(fh)
                    found[rec["name"]] = rec
        return found

    def open_for_writing(self):
        others = [x for x in os.listdir(self.path) if x != LEDGER_DIR]
        if others and not self.installed():
            raise Refused(f"{self.path} already has files that bw_apkroot did not put there; "
                          "use an empty or new directory")
        os.makedirs(self.ledger, exist_ok=True)

    def note(self, build, files):
        rec = {"name": build.name, "version": build.version, "repo": build.repo,
               "checksum": build.checksum, "files": files}
        dest = self._entry(build.name)
        with tempfile.NamedTemporaryFile("w", dir=self.ledger, delete=False) as tmp:
            json.dump(rec, tmp, indent=1)
        os.replace(tmp.name, dest)

    def forget(self, rec):
        for rel in sorted(rec["files"], reverse=True):
            spot = os.path.join(self.path, rel)
            if within(self.path, os.path.dirname(spot)) and (os.path.islink(spot) or os.path.isfile(spot)):
                os.remove(spot)
        os.remove(self._entry(rec["name"]))

    # -- unpacking

    def _vet(self, member):
        """Raise on anything that could write outside the root; False to skip quietly."""
        name = member.name
        if "/" not in name and name.startswith("."):
            return False                       # .PKGINFO, .SIGN.*, install scripts
        if member.type in (tarfile.XHDTYPE, tarfile.XGLTYPE):
            return False
        if name.startswith("/") or os.path.isabs(name):
            raise Refused(f"package wants an absolute path: {name}")
        if ".." in name.split("/"):
            raise Refused(f"package path climbs out with '..': {name}")
        if member.isdev() or member.ischr() or member.isblk() or member.isfifo():
            raise Refused(f"package contains a device or fifo: {name}")
        spot = os.path.join(self.path, name)
        if member.issym():
            link = member.linkname
            aim = (os.path.join(self.path, link.lstrip("/")) if os.path.isabs(link)
                   else os.path.join(os.path.dirname(spot), link))
            if not within(self.path, os.path.normpath(aim)):
                raise Refused(f"symlink points out of the root: {name} -> {link}")
        elif member.islnk():
            if member.linkname.startswith("/") or ".." in member.linkname.split("/"):
                raise Refused(f"hard link points out of the root: {name} -> {member.linkname}")
        elif not (member.isfile() or member.isdir()):
            raise Refused(f"tar entry type {member.type!r} not handled: {name}")
        if not within(self.path, os.path.normpath(os.path.dirname(spot))):
            raise Refused(f"{name} would land outside the root via a symlink")
        return True

    def unpack(self, payload):
        """Write a package's data stream into the root. Returns the paths written."""
        written = []
        with open_tar(payload) as tar:
            members = [m for m in tar.getmembers() if self._vet(m)]
            for m in members:
                spot = os.path.join(self.path, m.name)
                # the tree changes as we write, so check the real parent again now
                if not within(self.path, os.path.dirname(spot)):
                    raise Refused(f"{m.name} would land outside the root via a symlink")
                if m.isdir():
                    os.makedirs(spot, exist_ok=True)
                    continue
                os.makedirs(os.path.dirname(spot), exist_ok=True)
                if os.path.lexists(spot) and not os.path.isdir(spot):
                    os.remove(spot)
                if m.issym():
                    link = m.linkname
                    if os.path.isabs(link):     # make it relative so the root can move
                        link = os.path.relpath(os.path.join(self.path, link.lstrip("/")),
                                               os.path.dirname(spot))
                    os.symlink(link, spot)
                    if not within(self.path, spot):
                        os.remove(spot)
                        raise Refused(f"symlink ends up outside the root: {m.name} -> {m.linkname}")
                elif m.islnk():
                    origin = os.path.join(self.path, m.linkname)
                    if not os.path.isfile(origin):
                        raise Refused(f"hard link to a file that is not there: {m.name}")
                    shutil.copy2(origin, spot)
                else:
                    with tar.extractfile(m) as src, open(spot, "wb") as out:
                        shutil.copyfileobj(src, out)
                    # plain data: no setuid/setgid/sticky, owner can always read and write
                    os.chmod(spot, (m.mode & 0o755) | 0o600)
                written.append(m.name)
        return written

    def write_package_list(self, arch, plan_gaps):
        # The CMake toolchain files look for this file to know the root is there.
        recs = self.installed()
        lines = [f"# bw_apkroot {arch}: {len(recs)} packages from {REPO_HOST} ({' '.join(REPOS)})"]
        lines += [f"{n} {recs[n]['version']} {recs[n]['repo']}" for n in sorted(recs)]
        lines += [f"# needs from the SDP or target image: {t} <- {', '.join(a)}" for t, a in plan_gaps]
        text = "\n".join(lines) + "\n"
        dest = os.path.join(self.path, "PACKAGES.txt")
        if os.path.exists(dest):
            with open(dest) as fh:
                if fh.read() == text:
                    return              # leave the mtime alone so builds see no change
        with open(dest, "w") as out:
            out.write(text)


# ---- command line -----------------------------------------------------------

def main(argv=None):
    ap = argparse.ArgumentParser(prog="bw_apkroot.py", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--arch", required=True, choices=sorted(REPO_ARCH), help="QNX target")
    ap.add_argument("--into", metavar="DIR", help="root to fill (default ~/qnx-sysroot-ARCH)")
    ap.add_argument("--cache", metavar="DIR", default=DEFAULT_CACHE,
                    help=f"where downloads are kept (default {DEFAULT_CACHE})")
    ap.add_argument("--plan", action="store_true", help="show what would be installed and stop")
    ap.add_argument("--extra", metavar="PKG", action="append", default=[],
                    help="install this package too (repeat as needed)")
    opts = ap.parse_args(argv)

    into = os.path.abspath(os.path.expanduser(opts.into or f"~/qnx-sysroot-{opts.arch}"))
    cache = os.path.abspath(os.path.expanduser(opts.cache))
    if within(into, cache) or within(cache, into):
        raise Refused("--into and --cache must not contain one another")
    here = os.getcwd()
    if within(into, here) or within(cache, here):
        raise Refused("run this from outside the root and the cache")
    sdp = os.path.expanduser(os.environ.get("QNX_SDP", "~/qnx800"))

    say(f"bw_apkroot: {opts.arch} -> {into} (cache {cache})")
    repo = Repo(cache, opts.arch)
    catalogue = Catalogue(repo, repo.signer())
    wanted = list(WANTED) + opts.extra
    unknown = [w for w in wanted if not catalogue.knows(Need(w).name)]
    plan = Plan(catalogue, wanted)

    from_sdp, gaps = set(), []
    for text in sorted(plan.gaps):
        name = Need(text).name
        if name.startswith("so:") and sdp_lib(sdp, opts.arch, name[3:]):
            from_sdp.add(name)
        else:
            gaps.append((text, sorted(plan.gaps[text])))

    say(f"plan: {len(plan.picked)} packages")
    for name in sorted(plan.picked):
        b = plan.picked[name]
        say(f"  {name:44s} {b.version:18s} {b.repo:16s} for {plan.reason[name][0]}")
    if unknown:
        say("asked for but in no repo: " + ", ".join(unknown))
    if from_sdp:
        say(f"found in the SDP ({sdp}): " + " ".join(sorted(from_sdp)))
    if gaps:
        say("left for the SDP or the target image to supply:")
        for text, askers in gaps:
            say(f"  {text:40s} <- {', '.join(askers)}")
    if opts.plan:
        return 0

    os.makedirs(into, exist_ok=True)
    root = Root(into)
    root.open_for_writing()
    have = root.installed()
    for name in sorted(set(have) - set(plan.picked)):
        say(f"  dropping {name} {have[name]['version']}")
        root.forget(have.pop(name))

    changed = 0
    for step, name in enumerate(sorted(plan.picked), 1):
        b = plan.picked[name]
        old = have.get(name)
        if old and old["checksum"] == b.checksum:
            continue
        tag = f"[{step}/{len(plan.picked)}]"
        if old:
            say(f"  {tag} {name}: {old['version']} -> {b.version}")
            root.forget(old)
        else:
            say(f"  {tag} {name} {b.version} from {b.repo} ({b.size // 1024} KiB)")
        files = root.unpack(repo.package_payload(b))
        root.note(b, files)
        changed += 1

    root.write_package_list(opts.arch, gaps)
    say(f"ready: {len(plan.picked)} packages in {into}"
        + ("" if changed else " (already up to date, nothing changed)"))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Refused as why:
        print(f"bw_apkroot: {why}", file=sys.stderr)
        sys.exit(2)
    except KeyboardInterrupt:
        sys.exit(130)
