#!/usr/bin/env python3
"""生成签名固件清单 stable.json（release workflow 用）。

签名覆盖规范化字符串（与设备端 src/main.cpp 的 verifyManifest 必须一致）：
    rei-frame-v1\n<seq>\n<version>\n<board>\n<url>\n<size>\n<sha256>\n<key_id>
ECDSA P-256 + SHA256，签名为 raw r||s 的 base64。

私钥从环境变量 SIGNING_KEY_PEM 读取（GitHub release Environment Secret）。
缺失时直接失败：发布步骤不允许无签名降级。
本地自测：python3 tools/sign_manifest.py --selftest
"""
import argparse
import base64
import hashlib
import json
import os
import sys

BOARD_ID = "esp32s3-supermini-st7789"
KEY_ID = 1


def canonical(seq, version, board, url, size, sha256, key_id):
    return "\n".join(
        ["rei-frame-v1", str(seq), version, board, url, str(size), sha256, str(key_id)]
    ).encode()


def sign(private_key, payload: bytes) -> bytes:
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec, utils

    der = private_key.sign(payload, ec.ECDSA(hashes.SHA256()))
    r, s = utils.decode_dss_signature(der)
    return r.to_bytes(32, "big") + s.to_bytes(32, "big")


def build_manifest(private_key, firmware_path, seq, version, url):
    data = open(firmware_path, "rb").read()
    sha256 = hashlib.sha256(data).hexdigest()
    payload = canonical(seq, version, BOARD_ID, url, len(data), sha256, KEY_ID)
    return {
        "seq": seq,
        "version": version,
        "board": BOARD_ID,
        "url": url,
        "size": len(data),
        "sha256": sha256,
        "key_id": KEY_ID,
        "sig": base64.b64encode(sign(private_key, payload)).decode(),
    }


def selftest():
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec, utils
    from cryptography.exceptions import InvalidSignature

    key = ec.generate_private_key(ec.SECP256R1())
    payload = canonical(7, "20261229.abc1234", BOARD_ID,
                        "https://example.com/firmware.bin", 123456, "ab" * 32, KEY_ID)
    raw = sign(key, payload)
    assert len(raw) == 64
    r = int.from_bytes(raw[:32], "big")
    s = int.from_bytes(raw[32:], "big")
    der = utils.encode_dss_signature(r, s)
    key.public_key().verify(der, payload, ec.ECDSA(hashes.SHA256()))
    try:
        key.public_key().verify(der, payload + b"x", ec.ECDSA(hashes.SHA256()))
        raise AssertionError("tampered payload must not verify")
    except InvalidSignature:
        pass
    print("selftest ok")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--firmware")
    ap.add_argument("--seq", type=int)
    ap.add_argument("--version")
    ap.add_argument("--url")
    ap.add_argument("--out", default="stable.json")
    args = ap.parse_args()

    if args.selftest:
        selftest()
        return 0

    pem = os.environ.get("SIGNING_KEY_PEM", "")
    if not pem:
        print("SIGNING_KEY_PEM is not set; refusing to publish unsigned manifest",
              file=sys.stderr)
        return 1
    if not (args.firmware and args.seq and args.version and args.url):
        ap.error("--firmware, --seq, --version and --url are required")

    from cryptography.hazmat.primitives import serialization

    key = serialization.load_pem_private_key(pem.encode(), password=None)
    manifest = build_manifest(key, args.firmware, args.seq, args.version, args.url)
    with open(args.out, "w") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    print(f"wrote {args.out}: seq={manifest['seq']} version={manifest['version']} "
          f"size={manifest['size']} sha256={manifest['sha256'][:12]}...")
    return 0


if __name__ == "__main__":
    sys.exit(main())
