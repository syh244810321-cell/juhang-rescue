package cn.juhang.rescue.dispatch;
import jakarta.validation.constraints.Pattern;
public record DispatchStatusRequest(@Pattern(regexp="PENDING|IN_PROGRESS|DONE|CANCELLED") String status) {}
