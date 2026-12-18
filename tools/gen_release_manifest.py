#!/usr/bin/env python3
"""生成更新通道 manifest.json（AList /firmware/manifest.json）。

此前 manifest 靠手写，size/sha256 抄错就会让 App 校验失败或误判版本。
本脚本从实际文件计算 size 与 sha256，字段与 App 侧
FirmwareReleaseRepository 的 FirmwareManifest 严格对应：
- firmwares[] 每型号一项（model 必填，App fail-closed 按型号选取）；
- firmware 单节点指向 C01，兼容只认单节点的旧 App；
- app 节点为 APK，versionCode 对应 App versionCode。

用法示例：
    python tools/gen_release_manifest.py \
        --fw-version 0.1.132 --fw-version-code 2607252 \
        --firmware C01=fw/ColorLamp-S3-C01-ota.bin \
        --firmware G01=fw/ColorLamp-C3-G01-ota.bin \
        --app-version 8.1.0-test63 --app-version-code 170 \
        --app app/app-release.apk \
        --notes "更新说明" --out manifest.json

--firmware/--app 的值是本地路径；manifest 里 file 字段写通道相对路径：
固件默认 fw/<文件名>，App 默认 app/<文件名>，可用 MODEL=本地路径:通道路径 覆盖。
上传顺序提醒：先传 APK 与固件并核对服务器 size，最后传 manifest。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from datetime import datetime, timezone


def sha256_of(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def entry(version: str, version_code: int, local: str, channel_file: str,
          notes: str, published_at: str, model: str | None = None) -> dict:
    if not os.path.isfile(local):
        raise SystemExit(f"文件不存在: {local}")
    size = os.path.getsize(local)
    if size == 0:
        raise SystemExit(f"文件为空: {local}")
    item: dict = {"version": version, "versionCode": version_code}
    if model is not None:
        item["model"] = model
    item.update({
        "file": channel_file,
        "size": size,
        "sha256": sha256_of(local),
        "notes": notes,
        "publishedAt": published_at,
    })
    return item


def split_local_channel(rest: str, default_dir: str) -> tuple[str, str]:
    """拆 本地路径[:通道路径]，兼容 Windows 盘符冒号（C:\\...）。"""
    start = 2 if len(rest) >= 3 and rest[1] == ":" and rest[2] in "\\/" else 0
    colon = rest.find(":", start)
    if colon == -1:
        local, channel = rest, ""
    else:
        local, channel = rest[:colon], rest[colon + 1:]
    if not channel:
        channel = f"{default_dir}/{os.path.basename(local.replace(chr(92), '/'))}"
    return local, channel


def parse_firmware(spec: str) -> tuple[str, str, str]:
    model, sep, rest = spec.partition("=")
    if not sep or not model.strip() or not rest.strip():
        raise SystemExit(f"--firmware 格式应为 MODEL=本地路径[:通道路径]，收到: {spec}")
    local, channel = split_local_channel(rest, "fw")
    return model.strip().upper(), local, channel


def main() -> int:
    ap = argparse.ArgumentParser(description="生成更新通道 manifest.json")
    ap.add_argument("--fw-version", required=True)
    ap.add_argument("--fw-version-code", required=True, type=int)
    ap.add_argument("--firmware", action="append", required=True,
                    help="MODEL=本地路径[:通道相对路径]，可重复")
    ap.add_argument("--app-version")
    ap.add_argument("--app-version-code", type=int)
    ap.add_argument("--app", help="APK 本地路径[:通道相对路径]")
    ap.add_argument("--notes", default="")
    ap.add_argument("--channel", default="stable")
    ap.add_argument("--out", default="manifest.json")
    args = ap.parse_args()

    if args.fw_version_code <= 0:
        raise SystemExit("--fw-version-code 必须为正整数")
    if args.app and (args.app_version_code is None or args.app_version_code <= 0):
        raise SystemExit("--app-version-code 必须为正整数")
    if bool(args.app) != bool(args.app_version and args.app_version_code):
        raise SystemExit("--app 必须与 --app-version/--app-version-code 同时给出")

    now = datetime.now(timezone.utc).astimezone()
    published_at = now.isoformat(timespec="seconds")

    firmwares = []
    seen_models = set()
    for spec in args.firmware:
        model, local, channel = parse_firmware(spec)
        if model in seen_models:
            raise SystemExit(f"型号重复: {model}")
        seen_models.add(model)
        firmwares.append(entry(args.fw_version, args.fw_version_code, local,
                               channel, args.notes, published_at, model=model))

    # 单节点兼容旧 App：固定指向 C01；没有 C01 时拒绝生成，避免旧 App 误刷。
    single = next((f for f in firmwares if f["model"] == "C01"), None)
    if single is None:
        raise SystemExit("必须包含 C01 固件（firmware 单节点兼容旧 App）")

    manifest: dict = {
        "schema": 1,
        "channel": args.channel,
        "updatedAt": now.date().isoformat(),
        "firmware": single,
        "firmwares": firmwares,
    }
    if args.app:
        local, channel = split_local_channel(args.app, "app")
        manifest["app"] = entry(args.app_version, args.app_version_code, local,
                                channel, args.notes, published_at)

    with open(args.out, "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, ensure_ascii=False, indent=2)
        fh.write("\n")
    print(f"已生成 {args.out}：固件 {args.fw_version}（{args.fw_version_code}）"
          f"型号 {sorted(seen_models)}" + (f"，App {args.app_version}" if args.app else ""))
    print("提醒：先上传 APK 与固件并核对服务器 size，最后上传 manifest。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
