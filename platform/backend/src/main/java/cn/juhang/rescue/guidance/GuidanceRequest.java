package cn.juhang.rescue.guidance;
import jakarta.validation.constraints.*;
public record GuidanceRequest(@NotBlank @Size(max=64) String deviceId, @NotBlank @Size(max=200) String content,
                              Long eventId) {}
