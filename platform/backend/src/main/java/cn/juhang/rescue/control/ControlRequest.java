package cn.juhang.rescue.control;
import jakarta.validation.constraints.NotBlank;
public record ControlRequest(@NotBlank String deviceId, @NotBlank String command) {}
