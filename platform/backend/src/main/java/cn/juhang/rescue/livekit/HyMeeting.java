package cn.juhang.rescue.livekit;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity
@Table(name = "hy")
public class HyMeeting {

    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    @Column(name = "会议编号")
    private Long id;

    @Column(name = "房间号", length = 64)
    private String roomId;

    @Column(name = "会议主题", length = 128)
    private String topic;

    @Column(name = "主持人", length = 64)
    private String host;

    @Column(name = "参与人")
    private String participants;

    @Column(name = "参与人数")
    private Integer participantCount;

    @Column(name = "会议开始时间")
    private OffsetDateTime startedAt;

    @Column(name = "会议结束时间")
    private OffsetDateTime endedAt;

    @Column(name = "状态")
    private Integer status;

    @Column(name = "创建时间")
    private OffsetDateTime createdAt;

    @Column(name = "备注", length = 255)
    private String remark;

    protected HyMeeting() {
    }

    HyMeeting(String roomId, String host, String participantName, Integer maxParticipants) {
        this.roomId = roomId;
        this.host = host;
        this.topic = "会议-" + roomId;
        this.participants = participantName;
        this.participantCount = 1;
        this.status = 1; // 进行中
        this.startedAt = OffsetDateTime.now();
        this.createdAt = OffsetDateTime.now();
        this.remark = "上限 " + (maxParticipants == null ? 6 : (maxParticipants <= 0 ? "不限" : maxParticipants)) + " 人";
    }

    void addParticipant(String participantName) {
        if (participantName == null || participantName.isBlank()) return;
        String current = this.participants == null ? "" : this.participants;
        if (current.isBlank()) {
            this.participants = participantName;
        } else if (!current.contains(participantName)) {
            this.participants = current + ", " + participantName;
        }
        this.participantCount = this.participants.split(",").length;
    }

    void end() {
        this.status = 2; // 已结束
        this.endedAt = OffsetDateTime.now();
    }

    public Long getId() { return id; }
    public String getRoomId() { return roomId; }
    public String getTopic() { return topic; }
    public String getHost() { return host; }
    public String getParticipants() { return participants; }
    public Integer getParticipantCount() { return participantCount; }
    public OffsetDateTime getStartedAt() { return startedAt; }
    public OffsetDateTime getEndedAt() { return endedAt; }
    public Integer getStatus() { return status; }
    public OffsetDateTime getCreatedAt() { return createdAt; }
    public String getRemark() { return remark; }
}
