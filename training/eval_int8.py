#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""评估 int8 TFLite 模型在验证集上的准确率（模拟板端：喂原始 uint8 像素）。"""
import os
import numpy as np
import tensorflow as tf
from tensorflow import keras

BASE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(BASE, "upload")
MODEL = os.path.join(BASE, "model", "model_int8.tflite")
IMG_SIZE = 96
BATCH = 32

# 与训练一致的 val split（seed 42, 0.2）
val_ds = keras.utils.image_dataset_from_directory(
    DATA, validation_split=0.2, subset="validation", seed=42,
    image_size=(IMG_SIZE, IMG_SIZE), batch_size=BATCH, label_mode="int")

with open(MODEL, "rb") as f:
    model_bytes = f.read()
interp = tf.lite.Interpreter(model_content=model_bytes)  # 绕开中文路径
interp.allocate_tensors()
inp = interp.get_input_details()[0]
out = interp.get_output_details()[0]
print("输入:", inp["dtype"], inp["shape"], "scale", inp["quantization"])
print("输出:", out["dtype"], out["shape"])

correct = total = 0
confusion = np.zeros((4, 4), dtype=int)
names = ["person", "cat", "dog", "background"]
for imgs, labels in val_ds:
    for img, lab in zip(imgs.numpy(), labels.numpy()):
        # 板端输入：原始 uint8（0-255），int8 模型已内嵌缩放
        x = img.astype(np.uint8)[np.newaxis, ...]
        interp.set_tensor(inp["index"], x)
        interp.invoke()
        pred = interp.get_tensor(out["index"]).reshape(-1)
        total += 1
        p = int(np.argmax(pred))
        correct += (p == lab)
        confusion[lab][p] += 1

print(f"\nint8 模型验证准确率: {correct / total:.3f}  ({correct}/{total})")
print("\n混淆矩阵 (行=真实, 列=预测):")
print("        " + "  ".join(f"{n:>9}" for n in names))
for i, row in enumerate(confusion):
    print(f"{names[i]:>9} " + "  ".join(f"{v:>9}" for v in row))
