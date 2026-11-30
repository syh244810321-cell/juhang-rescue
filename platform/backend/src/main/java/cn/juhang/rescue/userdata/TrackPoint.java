package cn.juhang.rescue.userdata;

import jakarta.persistence.*;
import java.time.LocalDateTime;

/**
 * 设备轨迹点。映射到 MySQL jyy 库的 `gj` 表：
 *   列：id PK | 设备名称 varchar(64) | 经度 decimal(10,6) | 纬度 decimal(10,6) | 时间 DATETIME
 * 固件每 10s 上报一次遥测时同步写入（位置部分）。
 */
@Entity
@Table(name = "gj")
public class TrackPoint {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    @Column(name = "设备名称", length = 64, nullable = false)
    private String deviceName;

    @Column(name = "经度", nullable = false)
    private java.lang.Double longitude;

    @Column(name = "纬度", nullable = false)
    private java.lang.Double latitude;

    @Column(name = "时间", nullable = false)
    private LocalDateTime recordedAt;

    protected TrackPoint() {}

    public TrackPoint(String deviceName, Double longitude, Double latitude, LocalDateTime recordedAt) {
        this.deviceName = deviceName;
        this.longitude = longitude;
        this.latitude = latitude;
        this.recordedAt = recordedAt;
    }

    public Long getId() { return id; }
    public String getDeviceName() { return deviceName; }
    public Double getLongitude() { return longitude; }
    public Double getLatitude() { return latitude; }
    public LocalDateTime getRecordedAt() { return recordedAt; }
}