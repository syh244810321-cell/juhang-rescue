package cn.juhang.rescue.ai;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "ai_conversations", indexes = {
        @Index(name = "idx_ai_conversation_owner_updated", columnList = "owner_username,updated_at")
})
public class AiConversation {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;
    @Column(nullable = false, length = 64)
    private String ownerUsername;
    @Column(nullable = false, length = 120)
    private String title;
    @Column(length = 32)
    private String view;
    @Column(length = 128)
    private String subjectId;
    @Column(nullable = false)
    private OffsetDateTime createdAt;
    @Column(nullable = false)
    private OffsetDateTime updatedAt;

    protected AiConversation() {}

    public AiConversation(String ownerUsername, String title, String view, String subjectId) {
        this.ownerUsername = ownerUsername;
        this.title = title == null || title.isBlank() ? "新对话" : title;
        this.view = view;
        this.subjectId = subjectId;
        this.createdAt = OffsetDateTime.now();
        this.updatedAt = this.createdAt;
    }

    public void touch() { updatedAt = OffsetDateTime.now(); }
    public Long getId() { return id; }
    public String getOwnerUsername() { return ownerUsername; }
    public String getTitle() { return title; }
    public String getView() { return view; }
    public String getSubjectId() { return subjectId; }
    public OffsetDateTime getCreatedAt() { return createdAt; }
    public OffsetDateTime getUpdatedAt() { return updatedAt; }
}
