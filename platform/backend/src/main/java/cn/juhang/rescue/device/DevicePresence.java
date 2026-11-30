package cn.juhang.rescue.device;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "device_presence")
public class DevicePresence {
    @Id @Column(name = "设备编号", length = 64) private String deviceId;
    @Column(name = "最后在线时间", nullable = false) private OffsetDateTime lastSeenAt;
    @Column(name = "状态", nullable = false, length = 16) private String status;
    @Column(name = "设备类型", length = 16) private String deviceType;
    protected DevicePresence() {}
    DevicePresence(String deviceId, OffsetDateTime lastSeenAt, String status) { this.deviceId=deviceId; this.lastSeenAt=lastSeenAt; this.status=status; }
    void touch(OffsetDateTime now) { lastSeenAt=now; status="ONLINE"; }
    void offline() { status="OFFLINE"; }
    public String getDeviceId() { return deviceId; }
    public OffsetDateTime getLastSeenAt() { return lastSeenAt; }
    public String getStatus() { return status; }
    public String getDeviceType() { return deviceType; }
}
