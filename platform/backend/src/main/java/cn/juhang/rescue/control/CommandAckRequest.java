package cn.juhang.rescue.control;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;
import java.time.OffsetDateTime;
public record CommandAckRequest(@NotBlank String requestId, @NotBlank String command, @NotBlank String status, @NotNull OffsetDateTime executedAt, String error) {}
