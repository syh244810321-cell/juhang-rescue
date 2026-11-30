package cn.juhang.rescue.dispatch;
import jakarta.validation.constraints.*;
public record DispatchTaskRequest(@NotBlank @Size(max=100) String title, @Size(max=500) String details, @Pattern(regexp="LOW|NORMAL|HIGH|CRITICAL") String priority, @Size(max=64) String assignedDeviceId, Long eventId) {}
