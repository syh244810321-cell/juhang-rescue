package cn.juhang.rescue.events;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "event_evidence", indexes = {
        @Index(name = "idx_event_evidence_event_time", columnList = "event_id,captured_at"),
        @Index(name = "idx_event_evidence_snapshot", columnList = "snapshot_ref"),
        @Index(name = "idx_event_evidence_camera_snapshot", columnList = "camera_snapshot_id"),
        @Index(name = "idx_event_evidence_dedupe", columnList = "device_id,detected_class,captured_at")
})
public class EventEvidence {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY) private Long id;
    @Column(name = "event_id", nullable = false) private Long eventId;
    @Column(name = "snapshot_ref", length = 96) private String snapshotRef;
    @Column(name = "camera_snapshot_id") private Long cameraSnapshotId;
    @Column(name = "snapshot_url", length = 255) private String snapshotUrl;
    @Column(name = "device_id", nullable = false, length = 64) private String deviceId;
    @Column(name = "latitude") private Double latitude;
    @Column(name = "longitude") private Double longitude;
    @Column(name = "source", nullable = false, length = 32) private String source;
    @Column(name = "detected_class", nullable = false, length = 48) private String detectedClass;
    @Column(name = "confidence") private Double confidence;
    @Column(name = "model_version", length = 96) private String modelVersion;
    @Column(name = "boxes_json", length = 4000) private String boxesJson;
    @Enumerated(EnumType.STRING) @Column(name = "review_status", nullable = false, length = 32) private EventEvidenceReviewStatus reviewStatus;
    @Column(name = "reviewed_class", length = 48) private String reviewedClass;
    @Column(name = "review_note", length = 500) private String reviewNote;
    @Column(name = "reviewed_by", length = 96) private String reviewedBy;
    @Column(name = "reviewed_at") private OffsetDateTime reviewedAt;
    @Column(name = "captured_at", nullable = false) private OffsetDateTime capturedAt;
    @Column(name = "created_at", nullable = false) private OffsetDateTime createdAt;

    protected EventEvidence() { }
    EventEvidence(Long eventId, String snapshotRef, Long cameraSnapshotId, String snapshotUrl, String deviceId,
                  Double latitude, Double longitude, String source, String detectedClass, Double confidence,
                  String modelVersion, String boxesJson, OffsetDateTime capturedAt) {
        this.eventId = eventId; this.snapshotRef = blank(snapshotRef); this.source = source;
        this.cameraSnapshotId = cameraSnapshotId; this.snapshotUrl = blank(snapshotUrl);
        this.deviceId = deviceId; this.latitude = latitude; this.longitude = longitude;
        this.detectedClass = detectedClass; this.confidence = confidence; this.modelVersion = blank(modelVersion);
        this.boxesJson = blank(boxesJson); this.reviewStatus = EventEvidenceReviewStatus.PENDING;
        this.capturedAt = capturedAt == null ? OffsetDateTime.now() : capturedAt; this.createdAt = OffsetDateTime.now();
    }
    void review(EventEvidenceReviewStatus status, String reviewedClass, String note, String actor) {
        this.reviewStatus = status; this.reviewedClass = blank(reviewedClass); this.reviewNote = clip(note, 500);
        this.reviewedBy = blank(actor); this.reviewedAt = OffsetDateTime.now();
    }
    private static String blank(String value) { return value == null || value.isBlank() ? null : value.trim(); }
    private static String clip(String value, int max) { String normalized = blank(value); return normalized == null ? null : normalized.substring(0, Math.min(normalized.length(), max)); }
    public Long getId() { return id; } public Long getEventId() { return eventId; } public String getSnapshotRef() { return snapshotRef; }
    public Long getCameraSnapshotId() { return cameraSnapshotId; } public String getSnapshotUrl() { return snapshotUrl; }
    public String getDeviceId() { return deviceId; } public Double getLatitude() { return latitude; } public Double getLongitude() { return longitude; }
    public String getSource() { return source; } public String getDetectedClass() { return detectedClass; } public Double getConfidence() { return confidence; }
    public String getModelVersion() { return modelVersion; } public String getBoxesJson() { return boxesJson; } public EventEvidenceReviewStatus getReviewStatus() { return reviewStatus; }
    public String getReviewedClass() { return reviewedClass; } public String getReviewNote() { return reviewNote; } public String getReviewedBy() { return reviewedBy; }
    public OffsetDateTime getReviewedAt() { return reviewedAt; } public OffsetDateTime getCapturedAt() { return capturedAt; } public OffsetDateTime getCreatedAt() { return createdAt; }
}
