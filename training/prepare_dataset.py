#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
炬航 camera_01 Edge Impulse 训练数据集准备脚本（2026-08-08）
来源全部免账号（代理已实测 HTTP 可用）：
  cat/dog    -> Microsoft Dogs vs Cats zip（787MB，各 12500 张）
  person     -> HuggingFace Hamdy20002/COCO_Person rows API（40000 张）
  background -> Wikimedia Commons（Interiors/Landscapes/Offices/Parks/Office buildings）
统一预处理成相机格式 320x240（4:3）JPEG，按 4 类分文件夹输出到 upload/。

用法：
  python prepare_dataset.py person       # 只下人
  python prepare_dataset.py background   # 只下背景
  python prepare_dataset.py catdog       # 下 787MB zip + 采样猫狗
  python prepare_dataset.py all          # 全部
"""
import argparse
import io
import os
import random
import sys
import time
import urllib.parse
import zipfile

import requests
from PIL import Image

BASE = os.path.dirname(os.path.abspath(__file__))
RAW = os.path.join(BASE, "raw")
UPLOAD = os.path.join(BASE, "upload")
MS_ZIP = os.path.join(RAW, "dogs-vs-cats.zip")
TARGET_W, TARGET_H = 320, 240
CATDOG_PER_CLASS = 200
PERSON_COUNT = 300
BACKGROUND_COUNT = 300

random.seed(20260808)
HEADERS = {"User-Agent": "JuhangRescueDatasetPrep/1.0 (competition demo)"}


def ensure(d):
    os.makedirs(d, exist_ok=True)


def http_get(url, timeout=120, stream=False):
    """requests.get 带 SSL 兜底：download.microsoft.com 等站在本地 CA 库/
    网络代理下会验证失败，公共数据集下载时降级为不校验证书（数据损坏会在
    解压/图像解码时暴露，风险可接受）。"""
    try:
        return requests.get(url, headers=HEADERS, timeout=timeout, stream=stream)
    except requests.exceptions.SSLError:
        print(f"  [warn] SSL 验证失败，降级不校验证书: {url[:80]}")
        return requests.get(url, headers=HEADERS, timeout=timeout, stream=stream, verify=False)


def download(url, path, timeout=120):
    """流式下载到文件，失败抛异常。"""
    ensure(os.path.dirname(path))
    with http_get(url, timeout=timeout, stream=True) as r:
        r.raise_for_status()
        with open(path, "wb") as f:
            for chunk in r.iter_content(chunk_size=65536):
                if chunk:
                    f.write(chunk)
    print(f"  已下载 {os.path.basename(path)} ({os.path.getsize(path)//1024//1024}MB)")


def center_crop_4x3(im, size=(TARGET_W, TARGET_H)):
    """居中裁剪到 4:3，再缩放到目标尺寸（模拟相机 4:3 画面构图）。"""
    w, h = im.size
    ratio = w / h
    target = size[0] / size[1]
    if ratio > target:
        new_w = int(h * target)
        left = (w - new_w) // 2
        im = im.crop((left, 0, left + new_w, h))
    else:
        new_h = int(w / target)
        top = (h - new_h) // 2
        im = im.crop((0, top, w, top + new_h))
    return im.resize(size, Image.LANCZOS)


def fetch_person(count=PERSON_COUNT):
    out = os.path.join(UPLOAD, "person")
    ensure(out)
    urls = []
    offset = 0
    api = ("https://datasets-server.huggingface.co/rows"
           "?dataset=Hamdy20002/COCO_Person&config=default&split=train&offset={}&length=100")
    while len(urls) < count:
        try:
            data = requests.get(api.format(offset), headers=HEADERS, timeout=60).json()
        except Exception as e:
            print("  HF rows API 失败:", e)
            break
        rows = data.get("rows", [])
        if not rows:
            break
        for row in rows:
            src = (row.get("row") or {}).get("image", {}).get("src")
            if src:
                urls.append(src)
        offset += len(rows)
        if offset > 20000:  # 保险丝
            break
    random.shuffle(urls)
    saved = 0
    for url in urls[:count]:
        try:
            r = http_get(url, timeout=60)
            r.raise_for_status()
            im = Image.open(io.BytesIO(r.content)).convert("RGB")
            im = center_crop_4x3(im)
            im.save(os.path.join(out, f"person_{saved:04d}.jpg"), "JPEG", quality=88)
            saved += 1
        except Exception:
            pass
        if saved % 50 == 0:
            print(f"  person 进度 {saved}/{count}")
    print(f"[person] 完成 {saved} 张 -> {out}")


def fetch_background(count=BACKGROUND_COUNT):
    # 2026-08-08 换 HF 源：Andron00e/Places365-custom（标准室内外场景，
    # rows API 600+ 张直链不限流；原 Commons 源被 429 限流打废）。
    out = os.path.join(UPLOAD, "background")
    ensure(out)
    urls = []
    offset = 0
    api = ("https://datasets-server.huggingface.co/rows"
           "?dataset=Andron00e/Places365-custom&config=default"
           "&split=train&offset={}&length=100")
    while len(urls) < count * 2:
        try:
            data = requests.get(api.format(offset), headers=HEADERS, timeout=60).json()
        except Exception as e:
            print("  HF Places365 rows API 失败:", e)
            break
        rows = data.get("rows", [])
        if not rows:
            break
        for row in rows:
            img = (row.get("row") or {}).get("image")
            # HF rows 的 image 可能是字符串直链或 {src,height,width} 字典
            if isinstance(img, dict):
                img = img.get("src")
            if isinstance(img, str):
                urls.append(img)
        offset += len(rows)
        if offset > 12000:  # 保险丝
            break
    random.shuffle(urls)
    saved = 0
    for url in urls:
        if saved >= count:
            break
        try:
            r = http_get(url, timeout=60)
            r.raise_for_status()
            im = Image.open(io.BytesIO(r.content)).convert("RGB")
            im = center_crop_4x3(im)
            im.save(os.path.join(out, f"bg_{saved:04d}.jpg"), "JPEG", quality=88)
            saved += 1
        except Exception:
            continue
        if saved % 50 == 0:
            print(f"  background 进度 {saved}/{count}")
    print(f"[background] 完成 {saved} 张 -> {out}")


def sample_zip_member(zf, prefix, count, label, out_dir):
    names = [n for n in zf.namelist()
             if n.startswith(prefix) and n.lower().endswith((".jpg", ".jpeg", ".png"))]
    random.shuffle(names)
    saved = 0
    for name in names:
        if saved >= count:
            break
        try:
            im = Image.open(io.BytesIO(zf.read(name))).convert("RGB")
            im = center_crop_4x3(im)
            im.save(os.path.join(out_dir, f"{label}_{saved:04d}.jpg"), "JPEG", quality=88)
            saved += 1
        except Exception:
            continue
    return saved


def fetch_catdog(per_class=CATDOG_PER_CLASS):
    if not os.path.exists(MS_ZIP):
        print(f"[catdog] 下载 MS zip (787MB)... 首次约需几分钟")
        download("https://download.microsoft.com/download/3/E/1/"
                 "3E1C3F21-ECDB-4869-8368-6DEBA77B919F/kagglecatsanddogs_5340.zip", MS_ZIP, timeout=3600)
    out_cat = os.path.join(UPLOAD, "cat")
    out_dog = os.path.join(UPLOAD, "dog")
    ensure(out_cat)
    ensure(out_dog)
    with zipfile.ZipFile(MS_ZIP) as zf:
        n_cat = sample_zip_member(zf, "PetImages/Cat/", per_class, "cat", out_cat)
        n_dog = sample_zip_member(zf, "PetImages/Dog/", per_class, "dog", out_dog)
    print(f"[catdog] cat {n_cat} 张 -> {out_cat} ; dog {n_dog} 张 -> {out_dog}")


def summarize():
    print("\n=== 数据集汇总 ===")
    total = 0
    for label in ("person", "cat", "dog", "background"):
        d = os.path.join(UPLOAD, label)
        n = len([f for f in os.listdir(d)]) if os.path.isdir(d) else 0
        total += n
        print(f"  {label:10s}: {n} 张")
    print(f"  合计 {total} 张（目标约 1000+）。目录: {UPLOAD}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("part", choices=["person", "background", "catdog", "all"])
    args = ap.parse_args()
    if args.part in ("person", "all"):
        fetch_person()
    if args.part in ("background", "all"):
        fetch_background()
    if args.part in ("catdog", "all"):
        fetch_catdog()
    summarize()


if __name__ == "__main__":
    main()
