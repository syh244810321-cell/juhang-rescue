#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
person 类过滤：用 OpenCV HOG 行人检测器剔除"检测不到人"的图。
被剔除的图移到 quarantine_person/（不删除），可人工复查。
用法: python filter_person.py [--threshold 0.3]
"""
import argparse
import os
import shutil

import cv2
import numpy as np

BASE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(BASE, "upload", "person")
QUAR = os.path.join(BASE, "quarantine_person")

hog = cv2.HOGDescriptor()
hog.setSVMDetector(cv2.HOGDescriptor_getDefaultPeopleDetector())


def imread_unicode(path):
    """cv2.imread 在 Windows 对中文路径读不了，用 numpy 读字节再解码。"""
    data = np.fromfile(path, dtype=np.uint8)
    img = cv2.imdecode(data, cv2.IMREAD_COLOR)
    if img is None:
        raise ValueError("imdecode failed")
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--threshold", type=float, default=0.3,
                    help="HOG 检测置信度下限（默认 0.3，越高越严格）")
    args = ap.parse_args()

    if not os.path.isdir(SRC):
        print(f"person 目录不存在: {SRC}")
        return
    files = sorted(f for f in os.listdir(SRC) if f.lower().endswith(".jpg"))
    os.makedirs(QUAR, exist_ok=True)
    kept = removed = 0
    for name in files:
        p = os.path.join(SRC, name)
        try:
            img = imread_unicode(p)
        except Exception:
            removed += 1
            shutil.move(p, os.path.join(QUAR, name))
            continue
        rects, weights = hog.detectMultiScale(img, winStride=(8, 8),
                                              padding=(4, 4), scale=1.05)
        best = max(weights, default=float("-inf"))
        if best < args.threshold:
            removed += 1
            shutil.move(p, os.path.join(QUAR, name))
        else:
            kept += 1
        if (kept + removed) % 50 == 0:
            print(f"  处理 {kept + removed}/{len(files)}：保留 {kept}，剔除 {removed}")
    print(f"[person 过滤] 保留 {kept}，剔除 {removed}（隔离区: {QUAR}）")


if __name__ == "__main__":
    main()
