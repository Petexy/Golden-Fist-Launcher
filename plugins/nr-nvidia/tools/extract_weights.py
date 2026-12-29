#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Extract the WEIGHTS_HT resource from a user-supplied nvngx_dlssnr.dll
into an OpenDLSS-NR model directory (manifest.json + model/stage0.bin).

No NVIDIA files or weights are included in this repository.
"""
import argparse
import hashlib
import json
import pathlib
import re
import struct


def take(buf: bytes, off: int, size: int) -> bytes:
    """buf[off:off+size], refusing what a plain slice would silently cut short."""
    if off < 0 or size < 0 or off + size > len(buf):
        raise ValueError(f"truncated or corrupt file: {size} bytes at {off} of {len(buf)}")
    return buf[off : off + size]


def find_pe_resource(data: bytes, target_name: str) -> bytes:
    if take(data, 0, 2) != b"MZ":
        raise ValueError("not a valid PE file")
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_off : pe_off + 4] != b"PE\x00\x00":
        raise ValueError("not a valid PE file")
    num_sec = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_size = struct.unpack_from("<H", data, pe_off + 20)[0]
    sec_off = pe_off + 24 + opt_size
    rsrc_raw = rsrc_va = 0
    for i in range(num_sec):
        s = sec_off + i * 40
        if data[s : s + 8].rstrip(b"\x00") == b".rsrc":
            _, rsrc_va, _, rsrc_raw = struct.unpack_from("<IIII", data, s + 8)
            break
    if not rsrc_raw:
        raise ValueError("no .rsrc section found")

    def read_name(off: int) -> str:
        ln = struct.unpack_from("<H", data, rsrc_raw + off)[0]
        return data[rsrc_raw + off + 2 : rsrc_raw + off + 2 + ln * 2].decode("utf-16le")

    hits = []

    def walk(dir_off: int, path: str = "", depth: int = 0) -> None:
        if depth > 4:
            raise ValueError("corrupt resource directory")
        named, ided = struct.unpack_from("<HH", data, rsrc_raw + dir_off + 12)
        for i in range(named + ided):
            nid, od = struct.unpack_from("<II", data, rsrc_raw + dir_off + 16 + i * 8)
            label = read_name(nid & 0x7FFFFFFF) if (nid & 0x80000000) else str(nid)
            cur = f"{path}/{label}"
            if od & 0x80000000:
                walk(od & 0x7FFFFFFF, cur, depth + 1)
            elif target_name in cur:
                rva, size, _, _ = struct.unpack_from("<IIII", data, rsrc_raw + od)
                foff = rsrc_raw + (rva - rsrc_va)
                hits.append(take(data, foff, size))

    walk(0)
    if len(hits) != 1:
        raise ValueError(f"expected 1 resource matching {target_name!r}, found {len(hits)}")
    return hits[0]


def replace(path: pathlib.Path, content: bytes) -> None:
    tmp = path.with_name(path.name + ".tmp")
    try:
        tmp.write_bytes(content)
        tmp.replace(path)
    finally:
        tmp.unlink(missing_ok=True)


def extract_weights_ht(dll_path: pathlib.Path, out_dir: pathlib.Path) -> None:
    data = dll_path.read_bytes()
    blob = find_pe_resource(data, "WEIGHTS_HT")
    total_sz = struct.unpack_from("<Q", blob, 0)[0]
    if total_sz != len(blob):
        raise ValueError(f"header size {total_sz} != resource length {len(blob)}")

    stage_bytes = bytearray()
    names = set()
    tensors = []
    off = 8
    while off < len(blob):
        name_len = struct.unpack_from("<Q", blob, off)[0]
        name = take(blob, off + 8, name_len).decode("ascii")
        if name in names:
            raise ValueError(f"duplicate tensor: {name}")
        names.add(name)
        s1, s2, s3 = struct.unpack_from("<QQQ", blob, off + 8 + name_len)
        if s1 != s2 or s1 - s3 != 40:
            raise ValueError(f"unexpected record framing for {name}: s1={s1} s2={s2} s3={s3}")
        payload_start = off + 8 + name_len + 28
        if blob[payload_start - 4 : payload_start] != b"\x01\x00\x00\x00":
            raise ValueError(f"unexpected tag for {name}")
        payload = take(blob, payload_start, s3)
        stage_offset = len(stage_bytes)
        stage_bytes.extend(payload)
        m = re.match(r"^block(\d+)\.layer(\d+)\.(.+)$", name)
        if not m:
            raise ValueError(f"unexpected tensor name: {name}")
        tensors.append({
            "name": name,
            "block": int(m.group(1)),
            "layer": int(m.group(2)),
            "parameter": m.group(3),
            "stage": "stage0",
            "stageOffset": stage_offset,
            "byteLength": s3,
        })
        off = off + 8 + name_len + 8 + s1

    if off != len(blob):
        raise ValueError(f"trailing bytes: parsed {off} / {len(blob)}")

    if not tensors:
        raise ValueError("resource holds no tensors")
    model_dir = out_dir / "model"
    model_dir.mkdir(parents=True, exist_ok=True)
    # The manifest goes first and comes last: an interrupted run never leaves a usable-looking pair.
    (out_dir / "manifest.json").unlink(missing_ok=True)
    replace(model_dir / "stage0.bin", stage_bytes)
    digest = hashlib.sha256(stage_bytes).hexdigest()
    blocks = len({t["block"] for t in tensors})
    manifest = {
        "totals": {"blockCount": blocks, "tensorCount": len(tensors)},
        "stages": [{
            "id": "stage0",
            "file": "stage0.bin",
            "packedByteLength": len(stage_bytes),
            "sha256": digest,
        }],
        "tensors": tensors,
    }
    replace(out_dir / "manifest.json", json.dumps(manifest, indent=2).encode())
    print(f"Extracted {blocks} blocks, {len(tensors)} tensors ({len(stage_bytes)} bytes) -> {out_dir}")
    print(f"stage0.bin sha256: {digest}")


def main() -> None:
    ap = argparse.ArgumentParser(description="Extract WEIGHTS_HT from nvngx_dlssnr.dll for OpenDLSS-NR")
    ap.add_argument("--dll", type=pathlib.Path, required=True, help="Path to user-supplied nvngx_dlssnr.dll")
    ap.add_argument("--out", type=pathlib.Path, required=True, help="Output model directory")
    args = ap.parse_args()
    try:
        extract_weights_ht(args.dll, args.out)
    except (OSError, ValueError, struct.error) as err:
        ap.exit(1, f"error: {err}\n")


if __name__ == "__main__":
    main()
