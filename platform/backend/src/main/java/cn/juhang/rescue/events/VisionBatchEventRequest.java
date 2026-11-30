package cn.juhang.rescue.events;

import jakarta.validation.Valid;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotEmpty;
import jakarta.validation.constraints.NotNull;
import jakarta.validation.constraints.Size;
import java.time.OffsetDateTime;
import java.util.List;

/**
 * 批量视觉消息：同一摄像头快照可上报多个类别/框。
 * 单目标固件仍使用 VisionEventRequest；MQTT 桥按 detections 字段自动选择本协议。
 */
public record VisionBatchEventRequest(
        @NotBlank @Size(max = 64) String deviceId,
        @NotBlank @Size(max = 64) String helmetId,
        @NotBlank @Size(max = 64) String eventId,
        @NotNull OffsetDateTime timestamp,
        @Size(max = 96) String snapshotId,
        @Size(max = 96) String modelVersion,
        @NotEmpty List<@Valid VisionDetectionRequest> detections) { }
