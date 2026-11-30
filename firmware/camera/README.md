# camera_01 独立相机节点

当前版本：`school-cloud-camera-20261020-r1`，配对 `helmet_01`。本次已通过编译；云端接口及实机验收结果另见修复记录。

## 云端连接

- JPEG、任务目标和心跳：`https://120.26.52.141:8081`，验证项目证书，使用设备令牌。
- MQTT：`120.26.52.141:8087`，设备账号；这是普通 TCP，不是 TLS，只用于现有部署兼容，不应传送敏感个人资料。
- 私有配置：`include/camera_secrets.h`，已同步本项目设备凭据，不要发群、截图或提交 Git。Wi-Fi 必须与实际热点一致，使用 2.4GHz。
- 订阅 `rescue/camera/camera_01/command`，支持 `CAMERA_CAPTURE`；上传结果通过 ACK 回报。
- 本地 MJPEG 仍是局域网 `http://相机IP:81/stream`；连接手机热点后，不会自动成为公网视频流。云端照片上传不要求网页和相机处于同一局域网。

## 已有端侧识别

保留现有 TFLite Micro 人/猫/狗/背景模型，输入 96×96。默认每 3 秒推理一次，置信度阈值 0.70、连续两次相同目标才触发抓拍，冷却 60 秒；每 30 秒同步任务的识别类别。本次没有重新训练模型或改变相机引脚。

## 烧录及验收

1. 使用当前目录的 `platformio.ini`，连接正确的 ESP32-S3-CAM 板，必要时按住 BOOT 后按 RESET/EN 进入下载模式。
2. 在本目录执行 `pio run -t upload`，串口按实际识别结果选择，不使用主控板串口。
3. 115200 串口确认版本、PSRAM、相机和 MQTT 初始化；观察任务同步与心跳请求是否成功。
4. 在网页“现场影像”触发拍照，核对新照片的时间、设备 ID 和 ACK；再用任务指定类别验证自动抓拍。尚未完成这些实机步骤。

编译输出：`C:/Users/ASUS/.platformio/build/juhang-camera/esp32-s3-cam/firmware.bin`。单独的应用 bin 不是整片 Flash 镜像，建议由 PlatformIO 使用项目的分区和引导文件烧录，勿在未知偏移直接写入。

相机引脚见 `include/camera_pins.h`，沿用 GOUUUU / GOOUUU ESP32-S3-CAM V1.5 OV3660 配置，以实机 Sensor PID、PSRAM 和拍照结果为准。
