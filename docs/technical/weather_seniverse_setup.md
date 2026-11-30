# 心知天气接入说明

## 配置

天气由 Spring Boot 后端调用，App 不直接请求心知天气，也不保存心知私钥。

开发环境可以只配置 API Key：

```powershell
$env:SENIVERSE_API_KEY = "REPLACE_ME"
```

正式环境建议配置签名方式：

```powershell
$env:SENIVERSE_UID = "你的 UID"
$env:SENIVERSE_PRIVATE_KEY = "你的私钥"
```

可选配置：

```text
SENIVERSE_DEFAULT_LOCATION=温州
SENIVERSE_CURRENT_TTL=10m
SENIVERSE_FORECAST_TTL=3h
SENIVERSE_HOURLY_TTL=30m
SENIVERSE_ALARM_TTL=10m
SENIVERSE_REQUEST_TIMEOUT=8s
```

## 接口

```http
GET /api/weather/context?deviceId=helmet_01
```

后端会优先使用该设备最近一次有效 GPS；没有设备坐标时使用 `SENIVERSE_DEFAULT_LOCATION`。返回当前天气、未来 3 天预报、未来 24 小时逐小时预报、气象预警、天气风险提示、数据更新时间和是否为缓存数据。

## 数据与缓存

- `weather_snapshots` 保存每个位置的最新天气快照和预报 JSON。
- 当前天气默认 10 分钟刷新一次，预报默认 3 小时刷新一次。
- 逐小时预报默认 30 分钟刷新一次，气象预警默认 10 分钟刷新一次；预警接口失败不会阻断当前天气展示。
- 天气不写入每条 ESP32 遥测记录，避免重复数据和硬件端额外请求。
- App 断网时继续展示本地缓存，并标记数据更新时间。

## 运行检查

未配置 Key 时，接口返回 `configured=false` 和“天气服务尚未配置”，不会伪造天气数据。配置 Key 后启动后端，再访问接口即可检查实际数据链路。
