package cn.juhang.rescue.dispatch;
import jakarta.persistence.*;
import java.time.OffsetDateTime;
@Entity @Table(name="dispatch_tasks")
public class DispatchTask {
 @Id @GeneratedValue(strategy=GenerationType.IDENTITY) private Long id;
 @Column(nullable=false,length=100) private String title;
 @Column(length=500) private String details;
 @Column(nullable=false,length=16) private String priority;
 @Column(length=64) private String assignedDeviceId;
 private Long eventId;
 @Column(length=64) private String requestId;
 @Column(nullable=false,length=16) private String deliveryStatus;
 private OffsetDateTime sentAt;
 private OffsetDateTime ackedAt;
 @Column(length=255) private String error;
 @Column(nullable=false,length=20) private String status;
 @Column(nullable=false) private OffsetDateTime createdAt;
 @Column(nullable=false) private OffsetDateTime updatedAt;
 protected DispatchTask(){}
 public DispatchTask(DispatchTaskRequest r){title=r.title();details=r.details();priority=r.priority();assignedDeviceId=r.assignedDeviceId();eventId=r.eventId();requestId=java.util.UUID.randomUUID().toString();deliveryStatus="PENDING";status="PENDING";createdAt=OffsetDateTime.now();updatedAt=createdAt;}
 public void updateStatus(String value){
   if (!canTransitionTo(value)) throw new InvalidDispatchTransitionException(status, value);
   if (status.equals(value)) return;
   status=value;updatedAt=OffsetDateTime.now();
 }
 private boolean canTransitionTo(String target){
   if (target==null) return false;
   if (status.equals(target)) return true;
   return switch(status){
     case "PENDING" -> "IN_PROGRESS".equals(target)||"CANCELLED".equals(target);
     case "IN_PROGRESS" -> "DONE".equals(target)||"CANCELLED".equals(target);
     default -> false;
   };
 }
 void markSent(){deliveryStatus="SENT";sentAt=OffsetDateTime.now();updatedAt=OffsetDateTime.now();}
 void acknowledge(String ackStatus,String ackError){deliveryStatus=("SUCCESS".equals(ackStatus)||"ACKED".equals(ackStatus))?"ACKED":"FAILED";ackedAt=OffsetDateTime.now();error=ackError;updatedAt=OffsetDateTime.now();}
 void markTimeout(){deliveryStatus="TIMEOUT";updatedAt=OffsetDateTime.now();}
 void markQueued(String reason){deliveryStatus="QUEUED";error=reason;updatedAt=OffsetDateTime.now();}
 void markPublishFailed(String reason){deliveryStatus="FAILED";error=reason;updatedAt=OffsetDateTime.now();}
 void prepareRetry(){deliveryStatus="PENDING";sentAt=null;ackedAt=null;error=null;updatedAt=OffsetDateTime.now();}
 public Long getId(){return id;} public String getTitle(){return title;} public String getDetails(){return details;} public String getPriority(){return priority;} public String getAssignedDeviceId(){return assignedDeviceId;} public Long getEventId(){return eventId;} public String getRequestId(){return requestId;} public String getDeliveryStatus(){return deliveryStatus;} public OffsetDateTime getSentAt(){return sentAt;} public OffsetDateTime getAckedAt(){return ackedAt;} public String getError(){return error;} public String getStatus(){return status;} public OffsetDateTime getCreatedAt(){return createdAt;} public OffsetDateTime getUpdatedAt(){return updatedAt;}
}
