package cn.juhang.rescue.events;

import jakarta.persistence.Column;
import jakarta.persistence.Entity;
import jakarta.persistence.GeneratedValue;
import jakarta.persistence.GenerationType;
import jakarta.persistence.Id;
import jakarta.persistence.Index;
import jakarta.persistence.Table;
import java.time.OffsetDateTime;

@Entity
@Table(name = "event_timeline", indexes =
        @Index(name = "idx_event_timeline_event_time", columnList = "event_id,occurred_at"))
public class EventTimeline {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY) private Long id;
    @Column(name = "event_id", nullable = false) private Long eventId;
    @Column(name = "action", nullable = false, length = 32) private String action;
    @Column(name = "actor", nullable = false, length = 96) private String actor;
    @Column(name = "from_status", length = 32) private String fromStatus;
    @Column(name = "to_status", length = 32) private String toStatus;
    @Column(name = "note", length = 200) private String note;
    @Column(name = "occurred_at", nullable = false) private OffsetDateTime occurredAt;

    protected EventTimeline() { }

    EventTimeline(Long eventId, String action, String actor, String fromStatus,
                  String toStatus, String note, OffsetDateTime occurredAt) {
        this.eventId = eventId;
        this.action = action;
        this.actor = actor;
        this.fromStatus = fromStatus;
        this.toStatus = toStatus;
        this.note = note;
        this.occurredAt = occurredAt;
    }

    public Long getId() { return id; }
    public Long getEventId() { return eventId; }
    public String getAction() { return action; }
    public String getActor() { return actor; }
    public String getFromStatus() { return fromStatus; }
    public String getToStatus() { return toStatus; }
    public String getNote() { return note; }
    public OffsetDateTime getOccurredAt() { return occurredAt; }
}
