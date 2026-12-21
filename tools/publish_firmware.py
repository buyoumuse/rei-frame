#!/usr/bin/env python3
"""CI 用：把 firmware.bin 上传 OSS，并更新 firmware/firmware.json 清单。
先传固件、后传清单，设备不会读到指向不存在文件的清单。"""
import hashlib
import json
import os
import sys

def main() -> int:
    required = ["OSS_ACCESS_KEY_ID", "OSS_ACCESS_KEY_SECRET",
                "OSS_BUCKET", "OSS_ENDPOINT", "OSS_BASE_URL", "FW_VERSION"]
    missing = [k for k in required if not os.environ.get(k)]
    if missing:
        print("OSS not configured, skipping publish. Missing:", ", ".join(missing))
        return 0
    import oss2

    path = sys.argv[1]
    data = open(path, "rb").read()
    version = os.environ["FW_VERSION"]
    prefix = os.environ.get("OSS_PREFIX", "rei-frame").strip("/")
    base = os.environ["OSS_BASE_URL"].rstrip("/")

    auth = oss2.Auth(os.environ["OSS_ACCESS_KEY_ID"], os.environ["OSS_ACCESS_KEY_SECRET"])
    bucket = oss2.Bucket(auth, "https://" + os.environ["OSS_ENDPOINT"], os.environ["OSS_BUCKET"])

    fw_key = f"{prefix}/firmware/firmware-{version}.bin"
    bucket.put_object(fw_key, data)

    manifest = {
        "version": version,
        "url": f"{base}/firmware/firmware-{version}.bin",
        "sha256": hashlib.sha256(data).hexdigest(),
        "size": len(data),
    }
    bucket.put_object(
        f"{prefix}/firmware/firmware.json",
        json.dumps(manifest).encode(),
        headers={"Content-Type": "application/json", "Cache-Control": "no-cache"},
    )
    print("published", manifest)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
