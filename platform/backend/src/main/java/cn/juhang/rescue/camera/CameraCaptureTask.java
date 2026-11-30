package cn.juhang.rescue.camera;

import cn.juhang.rescue.control.CommandAckRequest;
import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "camera_capture_tasks")
public class CameraCaptureTask {
    @Id @Column(length = 64) private String requestId;
    @Column(nullable = false, length = 64) private String cameraId;
    @Column(nullable = false, length = 64) private String helmetId;
    @Column(length = 64) private String eventId;
    @Column(nullable = false, length = 64) private String reason;
    @Column(nullable = false, length = 16) private String status;
    @Column(nullable = false) private OffsetDateTime createdAt;
    private OffsetDateTime executedAt;
    @Column(length = 255) private String error;
    protected CameraCaptureTask() { }
    CameraCaptureTask(String requestId, String cameraId, String helmetId, CameraCaptureRequest request) {
        this.requestId = requestId; this.cameraId = cameraId; this.helmetId = helmetId; this.eventId = request.eventId(); this.reason = request.reason();
        status = "PENDING"; createdAt = OffsetDateTime.now();
    }
    void acknowledge(CommandAckRequest ack) { status = ack.status(); executedAt = ack.executedAt() == null ? OffsetDateTime.now() : ack.executedAt(); error = ack.error(); }
    void timeout() { status = "TIMEOUT"; }
    public String getRequestId() { return requestId; }
    public String getCameraId() { return cameraId; }
    public String getHelmetId() { return helmetId; }
    public String getEventId() { return eventId; }
    public String getReason() { return reason; }
    public String getStatus() { return status; }
    public OffsetDateTime getCreatedAt() { return createdAt; }
    public OffsetDateTime getExecutedAt() { return executedAt; }
    public String getError() { return error; }
}
