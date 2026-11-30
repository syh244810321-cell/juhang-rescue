package cn.juhang.rescue.camera;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "camera_snapshots", indexes = @Index(name = "idx_snapshot_helmet_time", columnList = "helmet_id,captured_at"))
public class CameraSnapshot {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY) private Long id;
    @Column(nullable = false, length = 64) private String cameraId;
    @Column(nullable = false, length = 64) private String helmetId;
    @Column(length = 64) private String requestId;
    @Column(length = 64) private String eventId;
    @Column(nullable = false, length = 255) private String mediaPath;
    @Column(nullable = false, length = 64) private String contentType;
    @Column(nullable = false) private long bytes;
    @Column(nullable = false) private OffsetDateTime capturedAt;
    @Column(nullable = false) private OffsetDateTime receivedAt;
    protected CameraSnapshot() { }
    CameraSnapshot(String cameraId, String helmetId, String requestId, String eventId, String mediaPath, String contentType, long bytes, OffsetDateTime capturedAt) {
        this.cameraId = cameraId; this.helmetId = helmetId; this.requestId = requestId; this.eventId = eventId; this.mediaPath = mediaPath; this.contentType = contentType;
        this.bytes = bytes; this.capturedAt = capturedAt; receivedAt = OffsetDateTime.now();
    }
    public Long getId() { return id; }
    public String getCameraId() { return cameraId; }
    public String getHelmetId() { return helmetId; }
    public String getRequestId() { return requestId; }
    public String getEventId() { return eventId; }
    public String getMediaPath() { return mediaPath; }
    public String getContentType() { return contentType; }
    public long getBytes() { return bytes; }
    public OffsetDateTime getCapturedAt() { return capturedAt; }
    public OffsetDateTime getReceivedAt() { return receivedAt; }
    public String getImageUrl() { return "/media/camera/" + mediaPath; }
}
