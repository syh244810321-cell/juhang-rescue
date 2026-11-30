package cn.juhang.rescue.device;

import java.time.OffsetDateTime;
import java.util.List;
import java.util.Map;

/** 面向指挥端的单一设备运行视图；在线、遥测新鲜度和模块健康相互独立。 */
public record DeviceOperationalSummary(
        String deviceId,
        String deviceType,
        String connectivityStatus,
        String dataFreshness,
        OffsetDateTime lastSeenAt,
        OffsetDateTime lastTelemetryAt,
        long telemetryAgeSeconds,
        Double latitude,
        Double longitude,
        Double heading,
        Integer heartRate,
        Integer spo2,
        Double temperature,
        Double humidity,
        Integer battery,
        String powerStatus,
        String moduleHealth,
        OffsetDateTime lastSelfCheckAt,
        Map<String, String> moduleStates,
        String wearerAccount,
        String boundDeviceId,
        List<DeviceOperationalTask> activeTasks) { }
