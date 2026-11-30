package cn.juhang.rescue.sheb;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

/**
 * 设备上电/上线后各传感器与模块的自检结果。
 * 每一行对应某台设备「一次上线」时各模块是否成功启动。
 */
@Entity
@Table(name = "sheb")
public class Sheb {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY) private Long id;
    @Column(name = "`设备编号`", nullable = false, length = 64) private String deviceId;
    @Column(name = "`温湿度传感器`", length = 32) private String tempHumiditySensor;
    @Column(name = "`心率血氧传感器`", length = 32) private String heartRateSpo2Sensor;
    @Column(name = "`电量检测模块`", length = 32) private String batteryModule;
    @Column(name = "`GPS`", length = 32) private String gps;
    @Column(name = "`指南针`", length = 32) private String compass;
    @Column(name = "`摄像头`", length = 32) private String camera;
    @Column(name = "`陀螺仪`", length = 32) private String gyroscope;
    @Column(name = "`光敏传感器`", length = 32) private String lightSensor;
    @Column(name = "`警示灯`", length = 32) private String warningLight;
    @Column(name = "`时间`", nullable = false) private OffsetDateTime recordTime;

    protected Sheb() { }

    public Sheb(String deviceId, OffsetDateTime recordTime) {
        this.deviceId = deviceId;
        this.recordTime = recordTime == null ? OffsetDateTime.now() : recordTime;
    }

    public Long getId() { return id; }
    public String getDeviceId() { return deviceId; }
    public void setDeviceId(String deviceId) { this.deviceId = deviceId; }
    public String getTempHumiditySensor() { return tempHumiditySensor; }
    public void setTempHumiditySensor(String v) { this.tempHumiditySensor = v; }
    public String getHeartRateSpo2Sensor() { return heartRateSpo2Sensor; }
    public void setHeartRateSpo2Sensor(String v) { this.heartRateSpo2Sensor = v; }
    public String getBatteryModule() { return batteryModule; }
    public void setBatteryModule(String v) { this.batteryModule = v; }
    public String getGps() { return gps; }
    public void setGps(String v) { this.gps = v; }
    public String getCompass() { return compass; }
    public void setCompass(String v) { this.compass = v; }
    public String getCamera() { return camera; }
    public void setCamera(String v) { this.camera = v; }
    public String getGyroscope() { return gyroscope; }
    public void setGyroscope(String v) { this.gyroscope = v; }
    public String getLightSensor() { return lightSensor; }
    public void setLightSensor(String v) { this.lightSensor = v; }
    public String getWarningLight() { return warningLight; }
    public void setWarningLight(String v) { this.warningLight = v; }
    public OffsetDateTime getRecordTime() { return recordTime; }
    public void setRecordTime(OffsetDateTime recordTime) { this.recordTime = recordTime; }
}
