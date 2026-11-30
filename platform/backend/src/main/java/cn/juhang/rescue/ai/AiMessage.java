package cn.juhang.rescue.ai;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "ai_messages", indexes = {
        @Index(name = "idx_ai_message_conversation_created", columnList = "conversation_id,created_at"),
        @Index(name = "idx_ai_message_owner_created", columnList = "owner_username,created_at")
})
public class AiMessage {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;
    @Column(nullable = false)
    private Long conversationId;
    @Column(nullable = false, length = 64)
    private String ownerUsername;
    @Column(nullable = false, length = 16)
    private String role;
    @Lob @Column(columnDefinition = "TEXT", nullable = false)
    private String content;
    @Column(length = 32)
    private String kind;
    @Column(length = 128)
    private String subjectId;
    @Column(nullable = false)
    private OffsetDateTime createdAt;
    private boolean fallback;
    @Lob @Column(columnDefinition = "TEXT")
    private String analysisJson;

    protected AiMessage() {}

    public AiMessage(Long conversationId, String ownerUsername, String role, String content,
                     String kind, String subjectId, boolean fallback, String analysisJson) {
        this.conversationId = conversationId;
        this.ownerUsername = ownerUsername;
        this.role = role;
        this.content = content == null ? "" : content;
        this.kind = kind;
        this.subjectId = subjectId;
        this.fallback = fallback;
        this.analysisJson = analysisJson;
        this.createdAt = OffsetDateTime.now();
    }

    public Long getId() { return id; }
    public Long getConversationId() { return conversationId; }
    public String getOwnerUsername() { return ownerUsername; }
    public String getRole() { return role; }
    public String getContent() { return content; }
    public String getKind() { return kind; }
    public String getSubjectId() { return subjectId; }
    public OffsetDateTime getCreatedAt() { return createdAt; }
    public boolean isFallback() { return fallback; }
    public String getAnalysisJson() { return analysisJson; }
}
