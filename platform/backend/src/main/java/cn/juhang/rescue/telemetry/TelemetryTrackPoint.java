package cn.juhang.rescue.telemetry;
import java.time.OffsetDateTime;
public record TelemetryTrackPoint(String deviceId, OffsetDateTime reportedAt, double latitude, double longitude, Double heading) {}
