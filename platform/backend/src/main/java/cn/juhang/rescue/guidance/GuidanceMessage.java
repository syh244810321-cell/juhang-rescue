package cn.juhang.rescue.guidance;
import jakarta.persistence.*;
import java.time.OffsetDateTime;
import java.util.UUID;
@Entity @Table(name="guidance_messages")
public class GuidanceMessage {
 @Id @Column(length=64) private String id;
 @Column(name="设备编号", nullable=false, length=64) private String deviceId;
 @Column(name="event_id") private Long eventId;
 @Column(name="内容", nullable=false, length=200) private String content;
 @Column(name="投递状态", nullable=false, length=20) private String deliveryStatus;
 @Column(name="创建时间", nullable=false) private OffsetDateTime createdAt;
 @Column(name="发布时间") private OffsetDateTime publishedAt;
 protected GuidanceMessage(){}
 public GuidanceMessage(GuidanceRequest r){id=UUID.randomUUID().toString();deviceId=r.deviceId();content=r.content();eventId=r.eventId();deliveryStatus="QUEUED";createdAt=OffsetDateTime.now();}
 public void published(){deliveryStatus="PUBLISHED";publishedAt=OffsetDateTime.now();}
 public String getId(){return id;} public String getDeviceId(){return deviceId;} public Long getEventId(){return eventId;} public String getContent(){return content;} public String getDeliveryStatus(){return deliveryStatus;} public OffsetDateTime getCreatedAt(){return createdAt;} public OffsetDateTime getPublishedAt(){return publishedAt;}
}
