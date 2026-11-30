# 升级与恢复说明

适用版本：`team-primary-final-closeout-software-20261002`。本说明不是已部署记录；本轮未连接/升级阿里云、真实数据库或 broker。

## 1. 升级前门槛

先在隔离测试环境备份并恢复一次：现有程序、前端、App 配置、MySQL 数据/表结构和服务器私密配置分别保留。备份不是仅复制源码。不得把密码、Token 或证书写进本文/截图。

核对网站、后端、App、头盔版本及网络。App 当前 API 为 `https://juhangrescue.duckdns.org:8443/api`，不代表远端已运行本版。不要直接将本轮 dist 覆盖线上；先完成 MySQL/broker、旧 HTTP 调用方 Token、原生 App 与真实设备验收。

## 2. 数据库变更（人工预检，未执行）

新版 `jy` 新增下列可空列，保留原中文业务列：

| 列 | MySQL 类型 | 用途 |
| --- | --- | --- |
| navigation_request_id | VARCHAR(64)，唯一索引 | 稳定请求 ID；历史 NULL 可共存 |
| navigation_command | VARCHAR(24) | NAVIGATE/NAV_CANCEL |
| delivery_status | VARCHAR(16) | 独立传输状态 |
| navigation_issued_at | BIGINT | 下发顺序时间，毫秒 |
| navigation_sent_at | DATETIME | 最近一次发送时间 |
| navigation_acked_at | DATETIME | 成功回执时间 |
| navigation_error | VARCHAR(255) | 错误原因 |

`rw` 新增可空 `navigation_request_id VARCHAR(64)`，用于把搜救记录和导航请求关联。

DBA 在备份/测试库先检查 `SHOW CREATE TABLE jy`、`SHOW CREATE TABLE rw` 及 `SHOW INDEX FROM jy`，只补缺失列/约束；Hibernate 可能已更新结构，不能盲目重复 ADD。本轮未引入 Flyway 或保证所有 MySQL 版本自动迁移。旧行没有回执元数据时显示 UNVERIFIED，不回填假 ACK；旧 rw 没有关联 ID 时，办结不能取消设备的新目标。

## 3. 目的地协议与确认含义

网站传入 GCJ-02 目标，后端持久化后向 `rescue/helmet/<id>/command` 或现有 vest 路由发布。字段：`protocolVersion:1`、`requestId`、`command`（NAVIGATE/NAV_CANCEL）、`name`、`latitude`、`longitude`、`coordinateSystem:"GCJ-02"`、`issuedAt`（毫秒）。下发/重试使用同一 requestId；取消生成新的较晚请求。

设备经现有 command ACK 通道回传同一 requestId/command 和 SUCCESS 或失败信息。只有与当前设备、当前请求和命令相符的回执才改变状态；历史/别设备 ACK 不确认新目标。

状态：PENDING 未发、QUEUED 离线待发、SENT 已发布未回执、ACKED 已接收、FAILED 失败、TIMEOUT 发送后超时、UNVERIFIED 旧记录不明确。定时检查约 5 秒，SENT 超过 15 秒转 TIMEOUT；失败/超时可人工重试，不无限伪造新任务。

头盔先校验/保存 NVS 再 ACK，同一请求去重；旧 issuedAt 不覆盖新目标。重启读出的缓存目标等待后端核对；定位超过 60 秒不展示方向。GCJ-02 转 WGS-84 后算直线距离/真北方位，它不是罗盘相对转向、避险路线或到达证明。旧固件没有该分支，必须真实验证或如实标为未确认，不允许模拟回执。

## 4. 账号/App 与媒体兼容

- FIELD 不能获得全局调度修改权，只可通过 `POST /api/dispatches/{id}/feedback` 反馈绑定设备的 ACKED 任务。人员装备绑定需由有权账号设置；前端隐藏按钮不是鉴权。
- 旧 `/api/telemetry`、`/api/commands/ack`、`/api/commands/pending/{deviceId}`、`/api/sheb` 调用必须携带匹配的 `X-Device-Token`，先排查再升级。
- PCM 传话新增会话：先 POST `/api/edge-media/devices/{id}/downlink/session` 获取 sessionId，上传帧/停止 DELETE 携带 `X-Edge-Session`，网站登录仍必需；FIELD 不能传话。旧网页不兼容此会话约束，要与后端一起升级。设备 GET 下行仍使用 `X-Edge-Device-Token`。
- 队列帧有效期约 3 秒，旧会话帧拒绝；这是抑制迟到语音，不是可靠离线补传或已测延迟。停止失败不能凭空表示设备扬声器已静音。
- HTTPS 网站无法直接加载未受信的 HTTP 流；浏览器/摄像头/服务器各自可达性、跨域和可信证书要在目标网络验证。不能靠关闭鉴权或绕过证书解决。
- 人员 LiveKit 会议是另一套链路，不能用其通过证明 ESP32 媒体通过。局域网可用不等于跨公网可用。

## 5. 构建与恢复

网页正式构建关闭 `VITE_DEMO_DATA`、`VITE_DEMO_AUTH`，配置正确后台与地图 Key，再运行 `npm run build`。`start-demo.ps1 -Build` 生成的是隔离演示构建，不用于正式发布。后端先 `mvn -o test`，App 在 HBuilderX 真正生成原生包，头盔 PlatformIO 编译后仍须确认设备/串口再刷写。

升级失败时停止新程序，以已备份的对应前端/后端/App 配置恢复；新列先保留，不为回退删除历史数据。不要混用旧网页与新媒体后端。新请求不再发送前确认没有活跃传话/导航；恢复后设备缓存须与后台当前目标核对，不能默认恢复旧方向。数据库恢复操作有丢失新数据风险，必须由负责人按备份与维护窗口决定，本文不自动执行。
