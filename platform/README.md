# 炬航救援｜队友主版整合交付

本包以队友最新版为主：

- `web-admin/`：保留队友网页的页面结构和视觉基线，补充现场人员装备编组、设备与网站媒体、事件闭环与账号权限。
- `backend/`：保留队友后端基线，补充设备绑定、边缘音频桥接、事件证据/时间线与调度回执；设备间临时对讲已停用。
- `mobile-app/`：保留队友四个 Tab 和既有扩展页面，同步事件终态、遥测新鲜度、事件关联派遣及轻量证据详情，不移植另一套 App。

当前网站版本：`team-primary-final-gis-v3.1-places-camera-20261003`；App 保留队友主版，业务同步版本为 `team-primary-final-closeout-software-20261002`（manifest 0.2.0 / 200）。最新交接说明见 [HANDOFF_20261003.md](HANDOFF_20261003.md)，地图说明见 [GIS_TASK_REGION_V3.md](GIS_TASK_REGION_V3.md)。[CLOSEOUT_REPORT.md](CLOSEOUT_REPORT.md) 是增加新 GIS 前的历史收尾记录，其中“未迁移 GIS”不再描述当前网站。实机按用户要求暂缓，未宣称整机验收完成。

## 网页补回的能力

1. **设备管理 → 现场人员装备编组**：一个人员账号对应主头盔、独立摄像头和手环；支持保存、调整与解除关系。
2. **音视频会议 → 现场设备通信**：网页可向头盔发送 PCM 音频、收听头盔上行声音，并填写局域网摄像头流地址查看现场画面。
3. **音视频会议 → 人员网页 / App 会议**：保留队友的 LiveKit 会议能力，并在同一个工作台内组织人员会议。

设备间音视频通话不再提供正式入口，后端新建/接听返回 `410 DEVICE_INTERCOM_RETIRED`，活动呼叫失效且设备音频不再转发给另一设备。设备 Token 校验及队友 SOS 联动保留。网站收听设备声音、网站向设备传话仍保留，但实际音频和实时摄像头流需要在演示网络实测，不能把接口测试当作通话通过。

任务表单的识别目标、情景和区域现在同步到摄像头读取的**全局**配置，并非每台设备独立配置。空目标列表表示不识别，未提供表示沿用原配置。该配置仍在内存中，重启后须重新保存。目的地下发增加持久化 requestId、发送/回执/超时状态与当前目标保护；旧无回执记录仍为 `UNVERIFIED`。头盔接收、NVS 保存、取消和距离/真北方位显示已编译，尚未连接实机；`ACKED` 不等于到达，也不代表安全路线。

## 本地演示

若只需要截图或演示网页，不要启动后端和数据库。在 `web-admin/` 下执行：

```powershell
.\scripts\start-demo.ps1
```

脚本固定显示网站版本 `team-primary-final-gis-v3.1-places-camera-20261003`，使用隔离演示业务数据，并显示带版本号的地址。演示业务不会写入数据库，也不会向 ESP32、MQTT 或真实设备发送指令；任务范围修改只保存到浏览器 sessionStorage。地图默认不联网，手动同意后仍会向公开 DEM/配置的底图服务请求视窗瓦片。下面只验证**演示构建**，不要把其产物部署为正式入口：

```powershell
.\scripts\start-demo.ps1 -Build
```

正式生产构建先移除演示环境变量，设 `VITE_DEMO_DATA=false`、`VITE_DEMO_AUTH=false`，再执行 `npm run build`。完整演示步骤见 `DEMO_RUNBOOK.md`；升级与回退见 `UPGRADE_RUNBOOK.md`。

## 部署前必须配置

不要把密钥、数据库密码或证书提交进代码仓库。请在阿里云服务器以环境变量或服务器侧私密配置提供：

- `SERVER_SSL_KEYSTORE_PASSWORD`、`RESCUE_WEB_PASSWORD`
- `RESCUE_WEB_LOGIN_IP_MAX_FAILED_ATTEMPTS`、`RESCUE_WEB_LOGIN_IP_WINDOW`（可选，默认 `30` / `1m`）
- `SPRING_DATASOURCE_*`
- `MQTT_*`
- `LIVEKIT_*`
- `DASHSCOPE_API_KEY`
- `EDGE_MEDIA_DEVICE_TOKEN`（边缘媒体、相机快照/任务情景读取 Token，并与设备固件保持一致；停用对讲的历史接口也保留鉴权）
- `RELAY_DEVICE_TOKEN`（设备语音、事件及旧 HTTP 遥测/命令/自检接口的 Token，并与调用设备保持一致）

本地代码已将旧 HTTP 设备接口改为强制校验 `X-Device-Token`。部署到阿里云前，需核对现场旧固件或外部服务是否仍调用 `/api/telemetry`、`/api/commands/ack`、`/api/commands/pending/{deviceId}`、`/api/sheb`；这些调用方必须先补发匹配的 Token 并完成联调。

后端默认 HTTPS 端口为 `8443`。将可信证书的 keystore 放在服务器侧后，再启动 `backend/start-aliyun.ps1` 或按服务器的启动方式运行 Spring Boot。

## App

在 HBuilderX 中导入 `mobile-app/`。该目录保留队友原来的功能和页面布局，API 已指向：

`https://juhangrescue.duckdns.org:8443/api`

若阿里云正式入口或端口发生变化，只修改 `mobile-app/common/config.js` 中的 `API_BASE`。

App 同步了角色入口与受限现场反馈：FIELD 只能反馈本人绑定设备、已有真实 ACK 的任务，不能全局创建/重试调度或修改事件状态。指挥员保留指导和控制；账号管理与删除快照等管理操作受后端权限限制。规则、请求和组件检查通过；HBuilderX 原生构建及真机流程未验证。

## 本轮回归

2026-10-03 交接前复核：后端 `mvn -o test` 共 85 项通过，0 失败/错误/跳过；网页六组 `check:terrain / region / gis / coordinates / closeout / media` 通过（包含 32 个网页/App Vue 组件）；关闭演示与本机地图凭据的 Vite 构建通过。数据库测试使用 H2，媒体生命周期使用模拟浏览器 API，不代表 MySQL、broker、手机或实机已通过。头盔本次不在网站/App 交接包中。
