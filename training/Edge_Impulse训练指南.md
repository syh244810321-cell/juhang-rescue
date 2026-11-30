# 炬航 camera_01 · Edge Impulse 训练指南（2026-08-08）

> 目标：在 Edge Impulse 上训练「人/猫/狗/背景」四分类图像模型，导出 Arduino 库 zip 交给固件集成。
> 数据集已由 `prepare_dataset.py` 准备好，在 `upload/` 目录，4 个文件夹：`person/` `cat/` `dog/` `background/`（各 200-300 张，320×240 4:3 JPEG）。

---

## 第 0 步：注册账号

1. 打开 <https://studio.edgeimpulse.com>，用邮箱/Google 注册（免费 **Developer Plan**：3 个私有项目，够用）。
2. 登录后点 **Create new project** → 命名如 `juhang-human-animal` → 选 **image** 类项目。

## 第 1 步：上传数据

1. 进入项目 → 左侧 **Data acquisition**。
2. 右上角 **Upload data** → 选 **image** → **choose files** 选文件夹（或直接拖 `upload/` 下的 4 个文件夹进去）。
   - Edge Impulse 会**自动从文件夹名识别标签**（person / cat / dog / background）。
3. 确认 **train/test split** 保持默认 **80/20**，点上传。

> ⚠️ 上传后点开 **Data** 标签页，**扫一眼每类缩略图**：背景类可能混进有人/猫/狗的图（Commons 是主题分类不是标注），看到明显不对的删掉几张。每类保持 ≥150 张即可。

## 第 2 步：设计 Impulse

1. 左侧 **Impulse design** → **Create impulse**：
   - **Image** block：输入尺寸填 **96 × 96**，RGB。
   - 后面选 **Transfer Learning**（迁移学习，数据量少也稳）。
2. **Generate features**：处理特征，等它跑完。

## 第 3 步：训练（int8 + EON）

1. 左侧 **Transfer learning**：
   - 神经网络选 **MobileNetV2**，**alpha 0.1**（板端跑得动，96×96 约 200ms/帧）。
   - 训练轮数默认 60，目标 <10% 即可。
   - **Output features 选 "Floating point" 就行**（训练时），训练完成后再量化。
2. 点 **Start training**（免费额度单次 60 分钟 GPU，这个模型几分钟就跑完）。
3. 训练完看 **accuracy**，目标是 >90% 且 background 类别不虚高（防止背景被当成目标）。

## 第 4 步：量化 + 部署（EON 编译器）

1. 左侧 **Deployment**：
   - 目标选 **Arduino library**。
   - 打开 **Quantized (int8)**（板端省内存省 Flash）。
   - 打开 **EON compiler**（比标准 TFLite 省 25-65% RAM）。
2. 点 **Build** → 下载得到 `juhang-human-animal-arduino-xxx.zip`。

## 第 5 步：把 zip 交给固件

- 把下载的 **zip 文件**发我（放到项目里即可），我负责：
  1. 挂进 `camera-node` 的 PlatformIO（`lib_deps`）。
  2. 写推理循环：JPEG 抓帧 → `fmt2rgb888` → `image_resize_linear` 到 96×96 → `run_classifier`。
  3. 检测到 person/cat/dog（置信度 ≥0.7）→ 抓拍上传 → MQTT 发 `rescue/camera/camera_01/event` → 后端建"疑似受困"事件 → 地图标点。
  4. 处理 ESP-NN `persistent buffer` 坑（改导出库 `tflite_learn_*_compiled.cpp` 的 `kTensorArenaSize`）。

---

## 常见问题

- **训练精度上不去 / background 误判高**：每类图片太少（补到 200+）或 background 里混了目标（去删）。
- **报错 persistent buffer**：这是固件集成阶段的坑，导出库由我调，你不用管。
- **想更稳的实机效果**：比赛前用 camera_01 对着实际场地拍 10-20 张（站远点、背景不同），临时加进 background 类重新训一次（几分钟），能大幅降低误判——非必需，有时间再做。

## 版权说明（竞赛展示）

- person：COCO 2017 person 子集（Flickr 各 CC 许可），展示注明"COCO 数据集子集"。
- cat/dog：Microsoft Dogs vs Cats（Kaggle 经典，教学广泛使用）。
- background：Wikimedia Commons（CC BY/CC BY-SA/公有领域），保留出处。
- 均非商用 + 不重新分发，展示时注明来源即可。
