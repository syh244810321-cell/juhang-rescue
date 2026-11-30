package cn.juhang.rescue.camera;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;

public record CameraCaptureRequest(
        @Size(max = 64) String eventId,
        @NotBlank @Size(max = 64) String reason) { }
