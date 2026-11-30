package cn.juhang.rescue.dispatch;

import cn.juhang.rescue.events.RescueEvent;
import cn.juhang.rescue.events.RescueEventCreateRequest;
import cn.juhang.rescue.events.RescueEventRepository;
import cn.juhang.rescue.events.RescueEventStatus;
import cn.juhang.rescue.events.RescueEventStatusRequest;
import cn.juhang.rescue.events.SosEventService;
import java.time.OffsetDateTime;
import java.util.List;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;

/**
 * Verifies dispatch-task delivery tracking: MQTT is disabled in tests, so a
 * created task stays PENDING; the acknowledge path marks it ACKED only when the
 * device matches; a wrong device is ignored.
 */
@SpringBootTest
class DispatchTaskServiceTest {

  @Autowired private DispatchTaskService service;
  @Autowired private SosEventService eventService;
  @Autowired private RescueEventRepository eventRepository;

  private DispatchTask create(String device) {
    return service.create(new DispatchTaskRequest("前往东北侧搜索", "与 2 号队员保持可见距离", "HIGH", device, null));
  }

  private DispatchTask reload(DispatchTask task) {
    return service.list().stream().filter(t -> t.getId().equals(task.getId())).findFirst().orElseThrow();
  }

  @Test
  void createdWithNoMqttStaysPendingDelivery() {
    DispatchTask task = create("helmet_dispatch_a");
    assertEquals("PENDING", task.getDeliveryStatus());
    assertEquals("PENDING", task.getStatus());
  }

  @Test
  void deviceAckMarksDelivered() {
    DispatchTask task = create("helmet_dispatch_b");
    service.acknowledge("helmet_dispatch_b",
        new DispatchAckRequest(task.getRequestId(), "SUCCESS", OffsetDateTime.now(), null));
    assertEquals("ACKED", reload(task).getDeliveryStatus());
  }

  @Test
  void ackFromWrongDeviceIsIgnored() {
    DispatchTask task = create("helmet_dispatch_c");
    service.acknowledge("helmet_wrong",
        new DispatchAckRequest(task.getRequestId(), "SUCCESS", OffsetDateTime.now(), null));
    assertEquals("PENDING", reload(task).getDeliveryStatus());
  }

  @Test
  void failedAckMarksFailedWithError() {
    DispatchTask task = create("helmet_dispatch_d");
    service.acknowledge("helmet_dispatch_d",
        new DispatchAckRequest(task.getRequestId(), "FAILED", OffsetDateTime.now(), "no_gps"));
    DispatchTask updated = reload(task);
    assertEquals("FAILED", updated.getDeliveryStatus());
    assertEquals("no_gps", updated.getError());
  }

  @Test
  void linkedDispatchMovesEventFromAcknowledgedToResolvedWithTaskProgress() {
    RescueEvent event = eventService.create(new RescueEventCreateRequest(
        "helmet_linked_dispatch", "MANUAL_REPORT", "HIGH", "关联调度测试", 27.9942, 120.6994));
    eventService.changeStatus(event.getId(), new RescueEventStatusRequest(RescueEventStatus.ACKNOWLEDGED));

    DispatchTask task = service.create(new DispatchTaskRequest(
        "核验现场情况", "关联事件调度", "HIGH", "helmet_linked_dispatch", event.getId()));
    assertEquals("DISPATCHED", eventRepository.findById(event.getId()).orElseThrow().getStatus());

    service.status(task.getId(), new DispatchStatusRequest("IN_PROGRESS"));
    assertEquals("IN_PROGRESS", eventRepository.findById(event.getId()).orElseThrow().getStatus());
    service.status(task.getId(), new DispatchStatusRequest("DONE"));
    assertEquals("RESOLVED", eventRepository.findById(event.getId()).orElseThrow().getStatus());
  }

  @Test
  void linkedDispatchRejectsUnconfirmedEventAndDeliveryCanRetry() {
    RescueEvent event = eventService.create(new RescueEventCreateRequest(
        "helmet_unconfirmed_dispatch", "MANUAL_REPORT", "HIGH", "未确认事件", 27.9942, 120.6994));
    assertThrows(DispatchTaskService.EventNotReadyException.class, () -> service.create(new DispatchTaskRequest(
        "不应直接派单", "", "HIGH", "helmet_unconfirmed_dispatch", event.getId())));

    DispatchTask task = create("helmet_retry_dispatch");
    String originalRequestId = task.getRequestId();
    service.acknowledge("helmet_retry_dispatch", new DispatchAckRequest(task.getRequestId(), "FAILED", OffsetDateTime.now(), "offline"));
    assertEquals("FAILED", reload(task).getDeliveryStatus());
    DispatchTask retried = service.retry(task.getId(), "test-admin");
    assertEquals("PENDING", retried.getDeliveryStatus());
    assertEquals(originalRequestId, retried.getRequestId(), "retry must retain the original device idempotency key");
  }
}
