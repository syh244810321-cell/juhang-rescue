package cn.juhang.rescue.events;
import jakarta.validation.constraints.*;
public record RescueEventCreateRequest(@NotBlank @Size(max=64) String deviceId, @NotBlank @Size(max=32) String type, @NotBlank @Size(max=16) String severity, @NotBlank @Size(max=200) String summary, Double latitude, Double longitude) {}
