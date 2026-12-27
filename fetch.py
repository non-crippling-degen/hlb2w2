"""Fetches chosen files of one commit from a git server, without git: version 2 of its protocol over HTTPS.

A first request brings the commit and its directories alone, a second the contents of the files that are wanted. Every
object is found by the hash of its own bytes, starting from the commit's, so what arrives is what the commit holds.
"""
import hashlib
import re
import ssl
import struct
import urllib.request
import zlib
from pathlib import Path

KINDS = {1: b"commit", 2: b"tree", 3: b"blob", 4: b"tag"}
# Where systems keep the certificates they trust, for a Python that was built elsewhere
CERTIFICATES = ["/etc/ssl/cert.pem", "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
                "/etc/ssl/ca-bundle.pem"]


def packet(line: str) -> bytes:
    return b"%04x" % (len(line) + 4) + line.encode()


def ask(url: str, body: bytes = None, headers: dict = {}):
    """A server's answer, over a connection whose certificate was checked."""
    context = ssl.create_default_context()
    if not context.get_ca_certs():
        for path in CERTIFICATES:
            if Path(path).is_file():
                context.load_verify_locations(path)
                break
    return urllib.request.urlopen(urllib.request.Request(url, body, headers), timeout=60, context=context)


def request(url: str, wants: list, log) -> dict:
    """The objects a server sends for these, by hash."""
    body = (packet("command=fetch") + packet("object-format=sha1") + b"0001" + packet("no-progress") +
            packet("ofs-delta") + packet("deepen 1") + packet("filter blob:none") +
            b"".join(packet("want " + want) for want in wants) + packet("done") + b"0000")
    headers = {"Git-Protocol": "version=2", "Content-Type": "application/x-git-upload-pack-request",
               "Accept": "application/x-git-upload-pack-result", "User-Agent": "git/2.0 (hlb2w2)"}
    pack = bytearray()
    told = 0
    with ask(url + "/git-upload-pack", body, headers) as answer:
        in_pack = False
        while size := answer.read(4):
            size = int(size, 16)
            if size <= 4:
                continue
            line = answer.read(size - 4)
            if len(line) != size - 4:
                raise OSError("the connection was cut off")
            if not in_pack:
                in_pack = line.strip() == b"packfile"
                if line.startswith(b"ERR "):
                    raise OSError(line[4:].decode(errors="replace").strip())
            elif line[0] == 1:
                pack += line[1:]
                if len(pack) - told >= 5_000_000:
                    told = len(pack)
                    log(f"{told // 1_000_000} MB")
            elif line[0] == 3:
                raise OSError(line[1:].decode(errors="replace").strip())
    return unpack(bytes(pack))


def unpack(pack: bytes) -> dict:
    if len(pack) < 32 or pack[:4] != b"PACK" or hashlib.sha1(pack[:-20]).digest() != pack[-20:]:
        raise OSError("the server's answer is damaged")
    at, by_place, by_hash = 12, {}, {}
    for _ in range(struct.unpack_from(">I", pack, 8)[0]):
        place = at
        byte = pack[at]
        kind = byte >> 4 & 7
        at += 1
        while byte & 0x80:
            byte = pack[at]
            at += 1
        base = None
        if kind == 6:
            byte = pack[at]
            back = byte & 0x7F
            at += 1
            while byte & 0x80:
                byte = pack[at]
                back = (back + 1) << 7 | byte & 0x7F
                at += 1
            base = by_place[place - back]
        elif kind == 7:
            base = by_hash[pack[at:at + 20].hex()]
            at += 20
        inflate = zlib.decompressobj()
        parts = []
        while not inflate.eof:
            chunk = pack[at:at + 65536]
            if not chunk:
                raise OSError("the server's answer is damaged")
            parts.append(inflate.decompress(chunk))
            at += len(chunk) - len(inflate.unused_data)
        data = b"".join(parts)
        name = KINDS.get(kind) or base[0]
        entry = (name, patch(base[1], data) if base else data)
        by_place[place] = entry
        by_hash[hashlib.sha1(b"%s %d\0" % (name, len(entry[1])) + entry[1]).hexdigest()] = entry
    return by_hash


def patch(base: bytes, delta: bytes) -> bytes:
    at, out = 0, []
    for _ in range(2):  # the lengths of both, which the hash checks better
        while delta[at] & 0x80:
            at += 1
        at += 1
    while at < len(delta):
        op = delta[at]
        at += 1
        if not op & 0x80:
            out.append(delta[at:at + op])
            at += op
            continue
        numbers = []
        for first, count in ((0, 4), (4, 3)):
            value = 0
            for i in range(count):
                if op >> (first + i) & 1:
                    value |= delta[at] << 8 * i
                    at += 1
            numbers.append(value)
        start, size = numbers[0], numbers[1] or 0x10000
        out.append(base[start:start + size])
    return b"".join(out)


def checkout(url: str, commit: str, wanted, folder: Path, log):
    """Writes the files of a commit whose paths wanted() accepts."""
    objects = request(url, [commit], log)

    def content(name: str) -> bytes:
        if name not in objects:
            raise OSError(f"the server did not send {name}")
        return objects[name][1]

    files = {}

    def walk(tree: str, path: str):
        for mode, name, digest in re.findall(rb"(\d+) ([^\0]+)\0(.{20})", content(tree), re.S):
            name = name.decode()
            if name in (".", "..", ".git") or "/" in name or "\\" in name:
                raise OSError(f"bad file name {name!r}")
            if mode == b"40000":
                walk(digest.hex(), f"{path}{name}/")
            elif mode.startswith(b"100") and wanted(path + name):
                files[path + name] = digest.hex()

    walk(re.match(rb"tree ([0-9a-f]{40})", content(commit))[1].decode(), "")
    objects.update(request(url, sorted(set(files.values())), log))
    for path, name in files.items():
        target = folder / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content(name))
