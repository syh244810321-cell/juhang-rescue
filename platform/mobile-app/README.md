# 炬航移动指挥端（uni-app）

用 **HBuilderX** 导入本目录，运行到 Android 手机或模拟器。

## V3 页面结构（底部 4 个 Tab）

| Tab | 页面 | 功能 |
|---|---|---|
| 战情 | `pages/home/home` | 混合式总览、实时指标、态势地图、生命体征、图表与快捷动作 |
| 地图 | `pages/map/map` | 全屏态势地图、设备筛选、坐标与生命体征卡片 |
| 处置 | `pages/incidents/incidents` | 事件构成、人工建卡、状态时间线与闭环处置 |
| 数据 | `pages/analytics/analytics` | 生命体征/环境趋势、事件构成和任务进度可视化 |

二级页面保留行动任务、协同通讯、现场影像、设备管理与设备配网。配网页面位于 `pages/provision/provision`，首页“快捷动作”可直接进入；旧版页面仍保留在路由中，便于逐步迁移和功能核对。

## 公共模块

- `utils/request.js`：统一请求封装（错误 toast、状态码处理），所有页面走它
- `utils/geo.js`：WGS-84 ↔ GCJ-02 坐标转换（设备上报是 WGS-84，高德地图要 GCJ-02）
- `common/config.js`：后端地址 `API_BASE`

## 登录与注册

`pages/login/login` 与网站共用后端认证接口：

- 登录：`POST /api/auth/login`
- 注册：`POST /api/auth/register`（成功返回 HTTP 204）

注册成功后不会自动登录，App 会回到登录状态，使用新账号登录即可。账号最多 64 位，密码最多 128 位；账号已存在、校验失败或后台不可用时，会直接显示后端返回的错误信息。

## 数据库

App **不保存一套孤立的本地演示数据**，而是通过 Spring Boot 使用与网站、IoT 设备相同的 MySQL 数据库。开启后端的 `mysql` 或 `teammate-mysql` profile 后，以下移动端操作都会真实持久化：

- 设备遥测、轨迹与在线状态：`telemetry_records`、`device_presence`；
- 告警及人工事件：`rescue_events`；
- 行动调度与送达回执：`dispatch_tasks`、`device_commands`；
- 远程指导消息：`guidance_messages`；
- 现场抓拍元数据：`camera_snapshots`、`camera_capture_tasks`。

因此同一条 SOS、任务或抓拍记录可在 App、网站与设备之间连续流转；图片文件存于后端目录，数据库只保存索引和访问路径。

## 现场天气

战情首页和地图页会通过后端读取心知天气当前天气、未来 24 小时逐小时预报、未来 3 天预报和气象预警，天气卡片会根据天气代码与预警给出低/中/高风险提示。App 不直接携带心知 API Key，也不在设备端运行天气请求；后端按位置缓存当前天气约 10 分钟、逐小时预报约 30 分钟、预报约 3 小时、预警约 10 分钟，断网时优先展示最近一次快照。

后端配置示例（写入运行环境，不要提交真实密钥）：

```text
SENIVERSE_API_KEY=你的心知天气Key
SENIVERSE_DEFAULT_LOCATION=温州
```

也可以使用心知的 UID + Private Key 签名模式。接口地址为 `GET /api/weather/context?deviceId=设备编号`；当设备有最近有效 GPS 时按设备位置查询，否则使用 `SENIVERSE_DEFAULT_LOCATION`。未配置 Key 时页面会明确显示“天气服务尚未配置”，不会伪造天气数据。

## 运行注意

- **不打包看界面**：在 HBuilderX 中导入本目录，选择“运行 → 运行到浏览器 → Chrome”。项目根目录已包含 uni-app Vue 3 所需的 `index.html`。
- **命令行编译检查**：`cli.exe publish --platform h5 --project <mobile-app绝对路径>`，输出目录为 `unpackage/dist/build/web`；需要通过本地 Web 服务器访问，不能直接双击 `index.html`。

- **真机不能连 localhost**：`common/config.js` 里填队友电脑的局域网 IP 或 HTTPS 公网地址；手机和电脑使用同一热点/路由器时优先填电脑局域网 IP。
- **Android 9+ 明文 HTTP**：真机自定义基座/调试可直连；若打包正式 APK 需要允许明文流量（manifest 里配 cleartext）或用 HTTPS。
- 地图坐标已做 GCJ-02 转换，设备标记不会偏移。

## 给队友的 HBuilderX 配置

1. 使用 HBuilderX 导入 `mobile-app` 文件夹，不要导入 `unpackage`。
2. 打开 `common/config.js`，将 `MOBILE_API_BASE` 改成队友后端的地址。手机和电脑同一局域网时可填 `http://电脑局域网IP:8080/api`；使用公网访问时填队友自己的 HTTPS 映射地址。
3. 将 `LIVE_ROOM_WEB_URL` 改成队友网页的 HTTPS 映射地址（网页 Vite 映射到 5173，或后端托管网页映射到 8080）。它用于 App 打开网页端 LiveKit 通话页。
4. 先启动 Spring Boot 后端，再在 HBuilderX 中运行到 Android 真机。手机和电脑不在同一局域网时，后端 API 必须能通过公网 HTTPS 访问。
5. 会议测试时，网页和 App 必须连接同一个后端和同一个 LiveKit 项目；App 不需要 ESP32 参与。网页摄像头/麦克风页面必须使用 HTTPS。

配置文件中故意保留 `YOUR_BACKEND_HTTPS_DOMAIN` 和 `YOUR_WEB_HTTPS_DOMAIN` 占位符，避免误用原电脑的映射地址。队友配置完成后再运行即可。
