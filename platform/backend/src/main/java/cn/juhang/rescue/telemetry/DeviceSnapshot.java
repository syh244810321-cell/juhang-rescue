package cn.juhang.rescue.telemetry;
import java.time.OffsetDateTime;
import java.util.List;
public record DeviceSnapshot(String deviceId, OffsetDateTime timestamp, double latitude, double longitude, Double heading, Integer heartRate, Integer spo2, Double temperature, Double humidity, Integer battery, List<String> alerts) {}
