package cn.juhang.rescue.dispatch;
import cn.juhang.rescue.audit.AuditLogService;
import cn.juhang.rescue.device.DevicePresenceRepository;
import cn.juhang.rescue.events.EventTimelineService;
import cn.juhang.rescue.events.RescueEvent;
import cn.juhang.rescue.events.RescueEventRepository;
import cn.juhang.rescue.events.RescueEventStatus;
import cn.juhang.rescue.mqtt.MqttBridge;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Map;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
@Service public class DispatchTaskService {
 private final DispatchTaskRepository repository;
 private final ObjectProvider<MqttBridge> mqttBridge;
 private final ObjectMapper objectMapper;
 private final RescueEventRepository eventRepository;
 private final EventTimelineService timelineService;
 private final DevicePresenceRepository presenceRepository;
 private final AuditLogService auditLogService;
 private static final long DELIVERY_TIMEOUT_SECONDS = 15;
 public DispatchTaskService(DispatchTaskRepository repository, ObjectProvider<MqttBridge> mqttBridge, ObjectMapper objectMapper,
                            RescueEventRepository eventRepository, EventTimelineService timelineService,
                            DevicePresenceRepository presenceRepository, AuditLogService auditLogService){
   this.repository=repository;this.mqttBridge=mqttBridge;this.objectMapper=objectMapper;
   this.eventRepository=eventRepository;this.timelineService=timelineService;this.presenceRepository=presenceRepository;
   this.auditLogService=auditLogService;
 }
 @Transactional(readOnly=true) public List<DispatchTask> list(){return repository.findTop100ByOrderByCreatedAtDesc();}
 @Transactional public DispatchTask create(DispatchTaskRequest r){ return create(r, "SYSTEM"); }
 @Transactional public DispatchTask create(DispatchTaskRequest r, String actor){
   RescueEvent event = validateLinkedEvent(r.eventId());
   DispatchTask task=repository.save(new DispatchTask(r));
   if (event != null) {
     if (event.getStatus().equals(RescueEventStatus.ACKNOWLEDGED.name())) {
       String before = event.getStatus();
       event.transitionTo(RescueEventStatus.DISPATCHED);
       timelineService.recordTransition(event, before, actor, "已创建调度任务 #" + task.getId());
     }
     timelineService.recordAction(event.getId(), "DISPATCH_CREATED", actor, "调度任务 #" + task.getId() + " 已指派给 " + safeDevice(task));
   }
   publish(task);
   auditLogService.record(actor, "DISPATCH_CREATED", "DISPATCH", String.valueOf(task.getId()), "SUCCESS",
       "创建调度任务：" + task.getTitle() + "，设备：" + safeDevice(task));
   return task;
 }
 /** Publishes an assigned task to the device over MQTT and marks delivery SENT.
  *  Unassigned tasks stay local records; delivery stays PENDING when MQTT is off. */
 private void publish(DispatchTask task){
   String deviceId=task.getAssignedDeviceId();
   if (deviceId==null || deviceId.isBlank()) return;
   if (presenceRepository.findById(deviceId).map(p -> !"ONLINE".equals(p.getStatus())).orElse(false)) {
     task.markQueued("设备离线，等待上线后重试");
     recordLinkedAction(task, "DISPATCH_QUEUED", "SYSTEM", task.getError());
     return;
   }
   MqttBridge bridge = mqttBridge.getIfAvailable();
   if (bridge == null) return;
   String topic="rescue/" + deviceTopicType(deviceId) + "/"+deviceId+"/dispatch";
   String payload=objectMapper.valueToTree(Map.of(
     "requestId", task.getRequestId(),
     "dispatchId", task.getId(),
     "title", task.getTitle(),
     "details", task.getDetails()==null ? "" : task.getDetails(),
     "priority", task.getPriority())).toString();
   try {
     bridge.publish(topic, payload);
     task.markSent();
     recordLinkedAction(task, "DISPATCH_SENT", "SYSTEM", "已发送至设备 " + deviceId);
   } catch (RuntimeException exception) {
     task.markPublishFailed("MQTT 下发失败，请重试");
     recordLinkedAction(task, "DISPATCH_DELIVERY_FAILED", "SYSTEM", task.getError());
   }
 }
 @Transactional public DispatchTask status(Long id, DispatchStatusRequest r){return status(id, r, "SYSTEM");}
 @Transactional public DispatchTask status(Long id, DispatchStatusRequest r, String actor){
   DispatchTask task=repository.findById(id).orElseThrow(NotFoundException::new);
   String before=task.getStatus(); task.updateStatus(r.status());
   if (!before.equals(task.getStatus())) {
     recordLinkedAction(task, "DISPATCH_STATUS_CHANGED", actor, "调度任务 #" + task.getId() + "：" + before + " → " + task.getStatus());
     auditLogService.record(actor, "DISPATCH_STATUS_CHANGED", "DISPATCH", String.valueOf(task.getId()), "SUCCESS",
         before + " -> " + task.getStatus());
     syncEventProgress(task, actor);
   }
   return task;
 }
 @Transactional public void acknowledge(String deviceId, DispatchAckRequest ack){
   repository.findByRequestId(ack.requestId())
     .filter(t -> deviceId.equals(t.getAssignedDeviceId()))
     .ifPresent(t -> {
       t.acknowledge(ack.status(), ack.error());
       recordLinkedAction(t, "ACKED".equals(t.getDeliveryStatus()) ? "DISPATCH_DELIVERY_ACKED" : "DISPATCH_DELIVERY_FAILED",
           "DEVICE:" + deviceId, "ACKED".equals(t.getDeliveryStatus()) ? "设备已确认接收" : nullSafe(ack.error(), "设备拒绝或执行失败"));
     });
 }
 @Transactional public DispatchTask retry(Long id, String actor){
   DispatchTask task=repository.findById(id).orElseThrow(NotFoundException::new);
   if (!List.of("FAILED", "TIMEOUT", "QUEUED").contains(task.getDeliveryStatus())) throw new RetryNotAvailableException();
   task.prepareRetry();
   recordLinkedAction(task, "DISPATCH_RETRIED", actor, "重新尝试下发任务 #" + task.getId());
   auditLogService.record(actor, "DISPATCH_RETRIED", "DISPATCH", String.valueOf(task.getId()), "SUCCESS", "重新尝试下发任务");
   publish(task);
   return task;
 }
 @Scheduled(fixedDelay=5000) @Transactional public void timeoutPending(){
   repository.findByDeliveryStatusAndSentAtBefore("SENT", OffsetDateTime.now().minusSeconds(DELIVERY_TIMEOUT_SECONDS)).forEach(task -> {
     task.markTimeout(); recordLinkedAction(task, "DISPATCH_DELIVERY_TIMEOUT", "SYSTEM", "设备回执超时，可重试");
   });
 }
 private RescueEvent validateLinkedEvent(Long eventId){
   if (eventId==null) return null;
   RescueEvent event=eventRepository.findById(eventId).orElseThrow(EventNotFoundException::new);
   if (RescueEventStatus.isTerminal(event.getStatus())) throw new EventClosedException();
   if (!List.of(RescueEventStatus.ACKNOWLEDGED.name(), RescueEventStatus.DISPATCHED.name(), RescueEventStatus.IN_PROGRESS.name()).contains(event.getStatus())) throw new EventNotReadyException();
   return event;
 }
 private void syncEventProgress(DispatchTask task, String actor){
   if (task.getEventId()==null) return;
   RescueEvent event=eventRepository.findById(task.getEventId()).orElse(null);
   if (event==null || RescueEventStatus.isTerminal(event.getStatus())) return;
   if ("IN_PROGRESS".equals(task.getStatus()) && RescueEventStatus.DISPATCHED.name().equals(event.getStatus())) {
     String before=event.getStatus(); event.transitionTo(RescueEventStatus.IN_PROGRESS);
     timelineService.recordTransition(event, before, actor, "调度任务 #" + task.getId() + " 开始执行");
   }
   if ("DONE".equals(task.getStatus()) && repository.findByEventId(task.getEventId()).stream().noneMatch(other -> List.of("PENDING", "IN_PROGRESS").contains(other.getStatus()))) {
     String before=event.getStatus(); event.transitionTo(RescueEventStatus.RESOLVED);
     timelineService.recordTransition(event, before, actor, "关联调度任务均已完成，事件办结");
   }
 }
 private void recordLinkedAction(DispatchTask task, String action, String actor, String note){
   if (task.getEventId()!=null) timelineService.recordAction(task.getEventId(), action, actor, note);
 }
 private static String deviceTopicType(String deviceId){
   String normalized=deviceId==null?"":deviceId.toLowerCase();
   return normalized.startsWith("vest")||normalized.startsWith("clothes")?"vest":"helmet";
 }
 private static String safeDevice(DispatchTask task){return task.getAssignedDeviceId()==null||task.getAssignedDeviceId().isBlank()?"未指派设备":task.getAssignedDeviceId();}
 private static String nullSafe(String value, String fallback){return value==null||value.isBlank()?fallback:value;}
 public static class NotFoundException extends RuntimeException{}
 public static class EventNotFoundException extends RuntimeException{}
 public static class EventClosedException extends RuntimeException{}
 public static class EventNotReadyException extends RuntimeException{}
 public static class RetryNotAvailableException extends RuntimeException{}
}
