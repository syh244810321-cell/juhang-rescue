package cn.juhang.rescue.guidance;

import cn.juhang.rescue.audit.AuditLogRepository;
import cn.juhang.rescue.events.EventTimelineRepository;
import cn.juhang.rescue.events.RescueEvent;
import cn.juhang.rescue.events.RescueEventCreateRequest;
import cn.juhang.rescue.events.SosEventService;
import java.util.UUID;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

@SpringBootTest
class GuidanceServiceTest {
    @Autowired private GuidanceService guidanceService;
    @Autowired private SosEventService eventService;
    @Autowired private EventTimelineRepository timelineRepository;
    @Autowired private AuditLogRepository auditLogRepository;

    @Test
    void linksGuidanceToEventTimelineAndAudit() {
        RescueEvent event = eventService.create(new RescueEventCreateRequest(
                "helmet-guidance-" + UUID.randomUUID(), "MANUAL_REPORT", "HIGH", "指导链路测试", 28.01, 120.67));

        GuidanceMessage message = guidanceService.send(
                new GuidanceRequest("helmet-guidance-01", "保持低速接近并回传画面", event.getId()), "commander-test");

        assertEquals(event.getId(), message.getEventId());
        assertTrue(timelineRepository.findByEventIdOrderByOccurredAtAsc(event.getId()).stream()
                .anyMatch(item -> "GUIDANCE_SENT".equals(item.getAction()) && "commander-test".equals(item.getActor())));
        assertTrue(auditLogRepository.findTop200ByOrderByCreatedAtDesc().stream()
                .anyMatch(item -> "GUIDANCE_SENT".equals(item.getAction()) && message.getId().equals(item.getTargetId())));
    }

    @Test
    void rejectsUnknownLinkedEvent() {
        assertThrows(SosEventService.EventNotFoundException.class, () -> guidanceService.send(
                new GuidanceRequest("helmet-guidance-02", "关联不存在事件", Long.MAX_VALUE), "commander-test"));
    }
}
