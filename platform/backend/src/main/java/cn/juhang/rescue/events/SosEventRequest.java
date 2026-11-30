package cn.juhang.rescue.events;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;
import java.time.OffsetDateTime;

public record SosEventRequest(@NotBlank String deviceId, @NotBlank String eventId, @NotNull OffsetDateTime timestamp, @NotBlank String source) {}
