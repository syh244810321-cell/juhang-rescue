package cn.juhang.rescue.events;

import jakarta.persistence.*;
import java.time.OffsetDateTime;
import java.util.UUID;

@Entity
@Table(name = "rescue_events", indexes = @Index(name = "idx_event_device_time", columnList = "设备编号,发生时间"))
public class RescueEvent {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY) private Long id;
    @Column(name = "外部事件编号", nullable = false, unique = true, length = 64) private String externalEventId;
    @Column(name = "设备编号", nullable = false, length = 64) private String deviceId;
    @Column(name = "类型", nullable = false, length = 32) private String type;
    @Column(name = "来源", nullable = false, length = 32) private String source;
    @Column(name = "状态", nullable = false, length = 32) private String status;
    @Column(name = "发生时间", nullable = false) private OffsetDateTime occurredAt;
    @Column(name = "严重程度", length = 16) private String severity;
    @Column(name = "摘要", length = 200) private String summary;
    @Column(name = "纬度") private Double latitude;
    @Column(name = "经度") private Double longitude;
    @Column(name = "更新时间", nullable = false) private OffsetDateTime updatedAt;

    protected RescueEvent() {}
    public RescueEvent(SosEventRequest request) {
        externalEventId=request.eventId(); deviceId=request.deviceId(); type="SOS"; source=request.source(); status="OPEN";
        severity="CRITICAL"; summary="设备 SOS 求救"; occurredAt=request.timestamp(); updatedAt=OffsetDateTime.now();
    }
    public RescueEvent(RescueEventCreateRequest request) {
        externalEventId=UUID.randomUUID().toString(); deviceId=request.deviceId(); type=request.type(); source="COMMAND_CENTER"; status="OPEN";
        severity=request.severity(); summary=request.summary(); latitude=request.latitude(); longitude=request.longitude(); occurredAt=OffsetDateTime.now(); updatedAt=occurredAt;
    }
    public RescueEvent(String deviceId, String type, String source, String severity,
                       String summary, Double latitude, Double longitude, OffsetDateTime occurredAt) {
        externalEventId=UUID.randomUUID().toString(); this.deviceId=deviceId; this.type=type;
        this.source=source; status="OPEN"; this.severity=severity; this.summary=summary;
        this.latitude=latitude; this.longitude=longitude; this.occurredAt=occurredAt;
        updatedAt=occurredAt;
    }
    /** 保留外部摄像头事件号，才能对固件重传做真正的幂等去重。 */
    public static RescueEvent vision(String externalEventId, String deviceId, String severity,
                                     String summary, Double latitude, Double longitude, OffsetDateTime occurredAt) {
        RescueEvent event = new RescueEvent(deviceId, "VISION", "CAMERA_AI", severity,
                summary, latitude, longitude, occurredAt);
        event.externalEventId = externalEventId;
        return event;
    }
    public void transitionTo(RescueEventStatus target) {
        RescueEventStatus current = RescueEventStatus.valueOf(status);
        if (!current.canTransitionTo(target)) throw new InvalidStatusTransitionException(current, target);
        if (current == target) return;
        status=target.name(); updatedAt=OffsetDateTime.now();
    }
    public Long getId() { return id; } public String getExternalEventId() { return externalEventId; } public String getDeviceId() { return deviceId; }
    public String getType() { return type; } public String getSource() { return source; } public String getStatus() { return status; }
    public OffsetDateTime getOccurredAt() { return occurredAt; } public String getSeverity() { return severity; } public String getSummary() { return summary; }
    public Double getLatitude() { return latitude; } public Double getLongitude() { return longitude; } public OffsetDateTime getUpdatedAt() { return updatedAt; }
}
