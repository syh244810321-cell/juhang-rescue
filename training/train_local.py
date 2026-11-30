#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
炬航 camera_01 本地训练脚本（2026-08-08，替代 Edge Impulse 平台训练）
- 数据：upload/{person,cat,dog,background}（320x240 JPEG，自动缩放 96x96）
- 模型：MobileNetV2 alpha=0.35，冻结骨干 + 全连接头（4 分类）
- 输出：model_int8.tflite（int8 量化，供 ESP32-S3 TFLite Micro）+ labels.txt
用法：venv-train\\Scripts\\python.exe train_local.py
"""
import os
import sys

os.environ["TF_CPP_MIN_LOG_LEVEL"] = "2"

import tensorflow as tf
from tensorflow import keras
from tensorflow.keras import layers
from tensorflow.keras.applications.mobilenet_v2 import preprocess_input

BASE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(BASE, "upload")
OUT = os.path.join(BASE, "model")
IMG_SIZE = 96
BATCH = 32
EPOCHS = 30
ALPHA = 0.35  # Keras MobileNetV2 最小 alpha

CLASSES = ["person", "cat", "dog", "background"]


def main():
    os.makedirs(OUT, exist_ok=True)

    # ---- 1. 数据 ----
    train_ds = keras.utils.image_dataset_from_directory(
        DATA, validation_split=0.2, subset="training", seed=42,
        image_size=(IMG_SIZE, IMG_SIZE), batch_size=BATCH, label_mode="categorical")
    val_ds = keras.utils.image_dataset_from_directory(
        DATA, validation_split=0.2, subset="validation", seed=42,
        image_size=(IMG_SIZE, IMG_SIZE), batch_size=BATCH, label_mode="categorical")

    def pipe(imgs, labels):
        imgs = preprocess_input(tf.cast(imgs, tf.float32))
        return imgs, labels

    train_ds = train_ds.map(pipe).cache().prefetch(tf.data.AUTOTUNE)
    val_ds = val_ds.map(pipe).cache().prefetch(tf.data.AUTOTUNE)

    # ---- 2. 模型：MobileNetV2 冻结骨干 ----
    base = keras.applications.MobileNetV2(
        input_shape=(IMG_SIZE, IMG_SIZE, 3), include_top=False,
        weights="imagenet", alpha=ALPHA)
    base.trainable = False

    inputs = keras.Input((IMG_SIZE, IMG_SIZE, 3))
    x = layers.RandomFlip("horizontal")(inputs)
    x = layers.RandomRotation(0.08)(x)
    x = layers.RandomZoom(0.1)(x)
    x = base(x, training=False)
    x = layers.GlobalAveragePooling2D()(x)
    x = layers.Dropout(0.2)(x)
    outputs = layers.Dense(len(CLASSES), activation="softmax")(x)
    model = keras.Model(inputs, outputs)
    model.compile(optimizer=keras.optimizers.Adam(1e-3),
                  loss="categorical_crossentropy", metrics=["accuracy"])

    model.summary()

    # ---- 3. 训练 ----
    callbacks = [
        keras.callbacks.EarlyStopping(monitor="val_accuracy", patience=6,
                                      restore_best_weights=True),
        keras.callbacks.ReduceLROnPlateau(monitor="val_loss", factor=0.5, patience=3),
    ]
    model.fit(train_ds, validation_data=val_ds, epochs=EPOCHS, callbacks=callbacks)

    loss, acc = model.evaluate(val_ds, verbose=0)
    print(f"\n验证准确率: {acc:.3f}  loss: {loss:.3f}")

    # ---- 4. int8 TFLite 导出 ----
    def rep():
        for imgs, _ in train_ds.take(100):
            yield [imgs]  # 与训练一致：preprocess_input 后 [-1,1]

    converter = tf.lite.TFLiteConverter.from_keras_model(model)
    converter.optimizations = [tf.lite.Optimize.DEFAULT]
    converter.representative_dataset = rep
    converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
    converter.inference_input_type = tf.uint8
    converter.inference_output_type = tf.uint8
    tflite_model = converter.convert()

    tflite_path = os.path.join(OUT, "model_int8.tflite")
    with open(tflite_path, "wb") as f:
        f.write(tflite_model)

    with open(os.path.join(OUT, "labels.txt"), "w") as f:
        f.write("\n".join(CLASSES))

    size_kb = len(tflite_model) / 1024
    print(f"\n已导出: {tflite_path} ({size_kb:.1f} KB)")

    # ---- 5. 导出 C 数组（固件直接 include） ----
    c_path = os.path.join(OUT, "model_int8_data.h")
    with open(tflite_path, "rb") as f:
        data = f.read()
    lines = ["// 自动生成，勿手改", "// 炬航 camera_01 四分类模型（int8, 96x96）", "",
             f"const unsigned int model_tflite_len = {len(data)};",
             "const unsigned char model_tflite[] __attribute__((aligned(16))) = {"]
    for i in range(0, len(data), 12):
        chunk = data[i:i + 12]
        lines.append("  " + ",".join(f"0x{b:02x}" for b in chunk) + ",")
    lines.append("};")
    with open(c_path, "w") as f:
        f.write("\n".join(lines))
    print(f"已导出 C 数组: {c_path}")


if __name__ == "__main__":
    main()
