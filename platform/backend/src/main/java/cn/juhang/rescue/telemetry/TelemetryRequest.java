package cn.juhang.rescue.telemetry;
import jakarta.validation.constraints.*;
import java.time.OffsetDateTime;
public record TelemetryRequest(@NotBlank String deviceId, @NotNull OffsetDateTime timestamp, @NotNull @Min(-90) @Max(90) Double latitude, @NotNull @Min(-180) @Max(180) Double longitude, @Min(-180) @Max(360) Double heading, @Min(0) @Max(240) Integer heartRate, @Min(0) @Max(100) Integer spo2, Double temperature, @Min(0) @Max(100) Double humidity,
    Boolean lightOn, @Min(0) @Max(100) Integer battery) {}
