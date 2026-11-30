package cn.juhang.rescue.events;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.DecimalMax;
import jakarta.validation.constraints.DecimalMin;
import jakarta.validation.constraints.NotNull;
import jakarta.validation.constraints.Size;
import java.time.OffsetDateTime;

/**
 * 摄像头 AI 识别事件（camera_01 通过 MQTT rescue/camera/+/event 上报）。
 * deviceId 是上报的相机；helmetId 是相机所在头盔（位置与归属都取它）。
 */
public record VisionEventRequest(
        @NotBlank String deviceId,
        @NotBlank String helmetId,
        @NotBlank String detectedClass,
        @DecimalMin("0.0") @DecimalMax("1.0") double confidence,
        @NotBlank String eventId,
        @NotNull OffsetDateTime timestamp,
        @Size(max = 96) String snapshotId,
        @Size(max = 96) String modelVersion,
        @Size(max = 4000) String boxesJson,
        @Size(max = 64) String snapshotEventId) {}
