package cn.juhang.rescue.userdata;

import jakarta.persistence.*;
import java.time.LocalDateTime;

/**
 * 设备状态/上报记录（统一设备状态表）。映射到 MySQL jyy 库的 `zt` 表。
 * 原本只承载天气/温度/湿度/跌倒/固件/照度，现已合并原 telemetry_records 的全部遥测字段，
 * 成为设备状态、轨迹来源、体征曲线的唯一数据源（中文列名）。
 * 注：温度/环境湿度沿用用户的原设计存 varchar（带单位字符串，如 "23.5°C" / "65%"），
 * 曲线绘制时由 TelemetryService 解析为数值。
 */
@Entity
@Table(name = "zt")
public class StatusReport {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    @Column(name = "设备名称", length = 64, nullable = false)
    private String deviceName;

    @Column(name = "时间", nullable = false)
    private LocalDateTime recordedAt;

    @Column(name = "天气", length = 255)
    private String weather;

    @Column(name = "温度", length = 64)
    private String temperature;

    @Column(name = "环境温度", length = 64)
    private String ambientTemperature;

    @Column(name = "环境湿度", length = 64)
    private String ambientHumidity;

    @Column(name = "跌倒状态", length = 255)
    private String fallStatus;

    @Column(name = "固件状态", length = 255)
    private String firmwareStatus;

    @Column(name = "环境照度", length = 255)
    private String ambientLight;

    @Column(name = "经度")
    private Double longitude;

    @Column(name = "纬度")
    private Double latitude;

    @Column(name = "航向")
    private Double heading;

    @Column(name = "心率")
    private Integer heartRate;

    @Column(name = "血氧")
    private Integer spo2;

    @Column(name = "电量")
    private Integer battery;

    @Column(name = "警示灯")
    private Boolean lightOn;

    @Column(name = "天气低温")
    private Double weatherLow;

    @Column(name = "天气高温")
    private Double weatherHigh;

    @Column(name = "风向", length = 16)
    private String windDir;

    @Column(name = "风力", length = 8)
    private String windScale;

    protected StatusReport() {}

    public StatusReport(String deviceName, LocalDateTime recordedAt, String weather,
                        String temperature, String ambientTemperature, String ambientHumidity,
                        Double longitude, Double latitude, Double heading,
                        Integer heartRate, Integer spo2, Integer battery, Boolean lightOn,
                        Double weatherLow, Double weatherHigh, String windDir, String windScale,
                        String fallStatus, String firmwareStatus, String ambientLight) {
        this.deviceName = deviceName;
        this.recordedAt = recordedAt;
        this.weather = weather;
        this.temperature = temperature;
        this.ambientTemperature = ambientTemperature;
        this.ambientHumidity = ambientHumidity;
        this.longitude = longitude;
        this.latitude = latitude;
        this.heading = heading;
        this.heartRate = heartRate;
        this.spo2 = spo2;
        this.battery = battery;
        this.lightOn = lightOn;
        this.weatherLow = weatherLow;
        this.weatherHigh = weatherHigh;
        this.windDir = windDir;
        this.windScale = windScale;
        this.fallStatus = fallStatus;
        this.firmwareStatus = firmwareStatus;
        this.ambientLight = ambientLight;
    }

    public Long getId() { return id; }
    public String getDeviceName() { return deviceName; }
    public LocalDateTime getRecordedAt() { return recordedAt; }
    public String getWeather() { return weather; }
    public String getTemperature() { return temperature; }
    public String getAmbientTemperature() { return ambientTemperature; }
    public String getAmbientHumidity() { return ambientHumidity; }
    public String getFallStatus() { return fallStatus; }
    public String getFirmwareStatus() { return firmwareStatus; }
    public String getAmbientLight() { return ambientLight; }
    public Double getLongitude() { return longitude; }
    public Double getLatitude() { return latitude; }
    public Double getHeading() { return heading; }
    public Integer getHeartRate() { return heartRate; }
    public Integer getSpo2() { return spo2; }
    public Integer getBattery() { return battery; }
    public Boolean getLightOn() { return lightOn; }
    public Double getWeatherLow() { return weatherLow; }
    public Double getWeatherHigh() { return weatherHigh; }
    public String getWindDir() { return windDir; }
    public String getWindScale() { return windScale; }

    public void setDeviceName(String v) { deviceName = v; }
    public void setRecordedAt(LocalDateTime v) { recordedAt = v; }
    public void setWeather(String v) { weather = v; }
    public void setTemperature(String v) { temperature = v; }
    public void setAmbientTemperature(String v) { ambientTemperature = v; }
    public void setAmbientHumidity(String v) { ambientHumidity = v; }
    public void setFallStatus(String v) { fallStatus = v; }
    public void setFirmwareStatus(String v) { firmwareStatus = v; }
    public void setAmbientLight(String v) { ambientLight = v; }
    public void setLongitude(Double v) { longitude = v; }
    public void setLatitude(Double v) { latitude = v; }
    public void setHeading(Double v) { heading = v; }
    public void setHeartRate(Integer v) { heartRate = v; }
    public void setSpo2(Integer v) { spo2 = v; }
    public void setBattery(Integer v) { battery = v; }
    public void setLightOn(Boolean v) { lightOn = v; }
    public void setWeatherLow(Double v) { weatherLow = v; }
    public void setWeatherHigh(Double v) { weatherHigh = v; }
    public void setWindDir(String v) { windDir = v; }
    public void setWindScale(String v) { windScale = v; }
}
