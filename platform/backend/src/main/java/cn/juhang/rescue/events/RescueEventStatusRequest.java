package cn.juhang.rescue.events;
import jakarta.validation.constraints.NotNull;
import jakarta.validation.constraints.Size;
public record RescueEventStatusRequest(@NotNull RescueEventStatus status, @Size(max=200) String note) {
    public RescueEventStatusRequest(RescueEventStatus status) { this(status, null); }
}
