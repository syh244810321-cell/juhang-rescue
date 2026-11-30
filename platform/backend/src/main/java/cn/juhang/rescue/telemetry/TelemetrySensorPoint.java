package cn.juhang.rescue.telemetry;
import java.time.OffsetDateTime;
// 近时段体征/环境时序点，供前端趋势图使用（仅取绘图所需字段，避免整行遥测冗余）。
public record TelemetrySensorPoint(String deviceId, OffsetDateTime reportedAt, Integer heartRate, Integer spo2, Double temperature, Double humidity, Double heading, Boolean lightOn, Integer battery, String weatherText) {}


