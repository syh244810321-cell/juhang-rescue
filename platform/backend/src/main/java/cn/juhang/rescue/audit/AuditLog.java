package cn.juhang.rescue.audit;

import jakarta.persistence.Column;
import jakarta.persistence.Entity;
import jakarta.persistence.GeneratedValue;
import jakarta.persistence.GenerationType;
import jakarta.persistence.Id;
import jakarta.persistence.Table;
import java.time.OffsetDateTime;

/** Immutable record of a business action that needs later review. */
@Entity
@Table(name = "audit_logs")
public class AuditLog {
    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    @Column(nullable = false, length = 64)
    private String actor;

    @Column(nullable = false, length = 64)
    private String action;

    @Column(nullable = false, length = 32)
    private String targetType;

    @Column(length = 64)
    private String targetId;

    @Column(nullable = false, length = 16)
    private String result;

    @Column(columnDefinition = "TEXT")
    private String detail;

    @Column(nullable = false)
    private OffsetDateTime createdAt;

    protected AuditLog() { }

    public AuditLog(String actor, String action, String targetType, String targetId,
                    String result, String detail) {
        this.actor = normalize(actor, "SYSTEM", 64);
        this.action = normalize(action, "UNKNOWN", 64);
        this.targetType = normalize(targetType, "UNKNOWN", 32);
        this.targetId = truncate(targetId, 64);
        this.result = normalize(result, "SUCCESS", 16);
        this.detail = truncate(detail, 4000);
        this.createdAt = OffsetDateTime.now();
    }

    private static String normalize(String value, String fallback, int maxLength) {
        String normalized = value == null || value.isBlank() ? fallback : value.trim();
        return truncate(normalized, maxLength);
    }

    private static String truncate(String value, int maxLength) {
        if (value == null) return null;
        String normalized = value.trim();
        return normalized.length() <= maxLength ? normalized : normalized.substring(0, maxLength);
    }

    public Long getId() { return id; }
    public String getActor() { return actor; }
    public String getAction() { return action; }
    public String getTargetType() { return targetType; }
    public String getTargetId() { return targetId; }
    public String getResult() { return result; }
    public String getDetail() { return detail; }
    public OffsetDateTime getCreatedAt() { return createdAt; }
}
