package cn.juhang.rescue.dispatch;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;
import java.time.OffsetDateTime;
public record DispatchAckRequest(@NotBlank String requestId, @NotBlank String status, @NotNull OffsetDateTime executedAt, String error) {}
