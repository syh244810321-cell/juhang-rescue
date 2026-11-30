package cn.juhang.rescue.telemetry;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "telemetry_records", indexes = @Index(name = "idx_telemetry_device_time", columnList = "device_id,reported_at"))
public class TelemetryRecord {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;
    @Column(nullable = false, length = 64)
    private String deviceId;
    @Column(nullable = false)
    private OffsetDateTime reportedAt;
    private double latitude;
    private double longitude;
    private Double heading;
    private Integer heartRate;
    private Integer spo2;
    private Double temperature;
    private Double humidity;
    private Integer battery;

    protected TelemetryRecord() {}

    public TelemetryRecord(TelemetryRequest r) {
        deviceId = r.deviceId(); reportedAt = r.timestamp(); latitude = r.latitude(); longitude = r.longitude();
        heading = r.heading(); heartRate = r.heartRate(); spo2 = r.spo2(); temperature = r.temperature(); humidity = r.humidity(); battery = r.battery();
    }
    public String getDeviceId() { return deviceId; }
    public OffsetDateTime getReportedAt() { return reportedAt; }
    public double getLatitude() { return latitude; }
    public double getLongitude() { return longitude; }
    public Double getHeading() { return heading; }
    public Integer getHeartRate() { return heartRate; }
    public Integer getSpo2() { return spo2; }
    public Double getTemperature() { return temperature; }
    public Double getHumidity() { return humidity; }
    public Integer getBattery() { return battery; }
}
