#!/usr/bin/env python3
"""Muse 用：上传一张 240x240 JPG 并更新 images/manifest.json。
用法: OSS_ACCESS_KEY_ID=.. OSS_ACCESS_KEY_SECRET=.. OSS_BUCKET=.. \
      OSS_ENDPOINT=oss-cn-hangzhou.aliyuncs.com OSS_PREFIX=rei-frame \
      OSS_BASE_URL=https://bucket.oss-cn-hangzhou.aliyuncs.com/rei-frame \
      python tools/publish_image.py path/to/image.jpg [keep=30]
清单保留最近 keep 张，旧图从清单移除（OSS 上文件靠生命周期规则清理）。"""
import hashlib
import json
import os
import sys
from datetime import datetime, timezone

import oss2


def main() -> int:
    path = sys.argv[1]
    keep = int(sys.argv[2]) if len(sys.argv) > 2 else 30
    data = open(path, "rb").read()
    prefix = os.environ.get("OSS_PREFIX", "rei-frame").strip("/")
    base = os.environ["OSS_BASE_URL"].rstrip("/")

    auth = oss2.Auth(os.environ["OSS_ACCESS_KEY_ID"], os.environ["OSS_ACCESS_KEY_SECRET"])
    bucket = oss2.Bucket(auth, "https://" + os.environ["OSS_ENDPOINT"], os.environ["OSS_BUCKET"])

    name = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S") + ".jpg"
    bucket.put_object(f"{prefix}/images/{name}", data,
                      headers={"Content-Type": "image/jpeg"})

    manifest_key = f"{prefix}/images/manifest.json"
    try:
        manifest = json.loads(bucket.get_object(manifest_key).read())
    except oss2.exceptions.NoSuchKey:
        manifest = {"images": []}
    manifest["images"].append({
        "file": name,
        "url": f"{base}/images/{name}",
        "sha256": hashlib.sha256(data).hexdigest(),
        "size": len(data),
    })
    manifest["images"] = manifest["images"][-keep:]
    manifest["updated"] = datetime.now(timezone.utc).isoformat()
    bucket.put_object(manifest_key, json.dumps(manifest).encode(),
                      headers={"Content-Type": "application/json", "Cache-Control": "no-cache"})
    print("published", name, "total", len(manifest["images"]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
