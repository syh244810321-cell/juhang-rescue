package cn.juhang.rescue.sheb;

import jakarta.validation.constraints.NotBlank;
import java.time.OffsetDateTime;

/**
 * 设备端（固件）开机自检后上报的模块启动状态。
 * JSON 字段用英文（与平台其他接口一致），落到数据库时映射为 sheb 表的中文列名。
 * 每个模块字段取值建议为 "OK" / "FAIL"（缺省或空视为未上报）。
 */
public record SelfCheckDto(
    @NotBlank String deviceId,
    String tempHumiditySensor,
    String heartRateSpo2Sensor,
    String batteryModule,
    String gps,
    String compass,
    String camera,
    String gyroscope,
    String lightSensor,
    String warningLight,
    OffsetDateTime recordTime
) { }
