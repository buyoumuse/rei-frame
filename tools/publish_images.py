#!/usr/bin/env python3
"""把图片发布到 rei-frame 仓库的 content 分支（孤儿分支，单提交快照）。

设备每小时拉 raw 地址的 images/manifest.json，按 SHA256 下载 JPG 到
LittleFS 缓存轮播。content 分支每次整分支强推一个新提交，仓库体积
不随发图次数膨胀。

用法：
  python3 tools/publish_images.py img1.jpg img2.jpg ...
  python3 tools/publish_images.py --dir ./images
  python3 tools/publish_images.py --dry-run img1.jpg   # 只生成清单不推送

图片应为 240x240 JPG。推送用本机 git 凭据（gh auth setup-git）。
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

REPO = "https://github.com/buyoumuse/rei-frame.git"
BRANCH = "content"


def build_manifest(files):
    images = []
    for path in files:
        data = open(path, "rb").read()
        images.append({
            "file": os.path.basename(path),
            "sha256": hashlib.sha256(data).hexdigest(),
            "size": len(data),
        })
    return {"images": images}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("images", nargs="*", help="240x240 JPG 文件")
    ap.add_argument("--dir", help="包含 JPG 的目录")
    ap.add_argument("--dry-run", action="store_true", help="只打印清单，不推送")
    args = ap.parse_args()

    files = list(args.images)
    if args.dir:
        files += sorted(
            os.path.join(args.dir, f) for f in os.listdir(args.dir)
            if f.lower().endswith((".jpg", ".jpeg"))
        )
    files = [f for f in files if os.path.isfile(f)]
    if not files:
        ap.error("no image files given")
    names = [os.path.basename(f) for f in files]
    if len(set(names)) != len(names):
        ap.error("duplicate file names")

    manifest = build_manifest(files)
    total = sum(i["size"] for i in manifest["images"])
    print(f"{len(files)} images, {total} bytes total")
    if total > 900 * 1024:
        print("warning: exceeds device LittleFS cache (~960KB)", file=sys.stderr)
    if args.dry_run:
        print(json.dumps(manifest, indent=2))
        return 0

    with tempfile.TemporaryDirectory() as td:
        img_dir = os.path.join(td, "images")
        os.makedirs(img_dir)
        for f in files:
            shutil.copy(f, os.path.join(img_dir, os.path.basename(f)))
        with open(os.path.join(img_dir, "manifest.json"), "w") as fh:
            json.dump(manifest, fh, indent=2)
            fh.write("\n")

        def git(*a):
            subprocess.run(["git", "-C", td, *a], check=True)

        git("init", "-q", "-b", BRANCH)
        git("add", "-A")
        git("-c", "user.name=buyoumuse",
            "-c", "user.email=buyoumuse@users.noreply.github.com",
            "commit", "-q", "-m", f"content: {len(files)} images")
        git("remote", "add", "origin", REPO)
        git("push", "-q", "--force", "origin", BRANCH)
    print(f"pushed {BRANCH} branch: "
          f"https://raw.githubusercontent.com/buyoumuse/rei-frame/{BRANCH}/images/manifest.json")
    return 0


if __name__ == "__main__":
    sys.exit(main())
