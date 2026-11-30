package cn.juhang.rescue.events;

import jakarta.validation.constraints.DecimalMax;
import jakarta.validation.constraints.DecimalMin;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;

/** 一张快照中的一个模型目标；框坐标保持 JSON，避免固化某个模型供应商的字段格式。 */
public record VisionDetectionRequest(
        @NotBlank @Size(max = 48) String detectedClass,
        @DecimalMin("0.0") @DecimalMax("1.0") double confidence,
        @Size(max = 4000) String boxesJson) { }
