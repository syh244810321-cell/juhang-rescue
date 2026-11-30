package cn.juhang.rescue.events;
import cn.juhang.rescue.audit.AuditLogService;
import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
@Service
public class SosEventService {
    private final RescueEventRepository rescueEventRepository;
    private final EventTimelineService timelineService;
    private final AuditLogService auditLogService;
    public SosEventService(RescueEventRepository rescueEventRepository, EventTimelineService timelineService,
                           AuditLogService auditLogService) {
        this.rescueEventRepository = rescueEventRepository;
        this.timelineService = timelineService;
        this.auditLogService = auditLogService;
    }
    @Transactional public RescueEvent record(SosEventRequest request) {
        if (rescueEventRepository.existsByExternalEventId(request.eventId())) throw new DuplicateEventException();
        RescueEvent event = rescueEventRepository.save(new RescueEvent(request));
        timelineService.recordCreated(event, "DEVICE:" + request.deviceId(), "设备 SOS 上报");
        auditLogService.record("DEVICE:" + request.deviceId(), "EVENT_CREATED", "EVENT", String.valueOf(event.getId()),
                "SUCCESS", "设备 SOS 上报");
        return event;
    }
    @Transactional(readOnly = true) public List<RescueEvent> open() { return rescueEventRepository.findByStatusNotInOrderByOccurredAtDesc(RescueEventStatus.terminalNames()); }
    @Transactional(readOnly = true) public List<RescueEvent> recent() { return rescueEventRepository.findTop200ByOrderByOccurredAtDesc(); }
    @Transactional public RescueEvent create(RescueEventCreateRequest request) { return create(request, "SYSTEM"); }
    @Transactional public RescueEvent create(RescueEventCreateRequest request, String actor) {
        RescueEvent event = rescueEventRepository.save(new RescueEvent(request));
        timelineService.recordCreated(event, actor, "人工登记事件");
        auditLogService.record(actor, "EVENT_CREATED", "EVENT", String.valueOf(event.getId()), "SUCCESS", "人工登记事件");
        return event;
    }
    @Transactional public RescueEvent changeStatus(Long id, RescueEventStatusRequest request) {
        return changeStatus(id, request, "SYSTEM");
    }
    @Transactional public RescueEvent changeStatus(Long id, RescueEventStatusRequest request, String actor) {
        RescueEvent event = rescueEventRepository.findById(id).orElseThrow(EventNotFoundException::new);
        String before = event.getStatus();
        event.transitionTo(request.status());
        if (!before.equals(event.getStatus())) {
            timelineService.recordTransition(event, before, actor, request.note());
            auditLogService.record(actor, "EVENT_STATUS_CHANGED", "EVENT", String.valueOf(event.getId()), "SUCCESS",
                    before + " -> " + event.getStatus());
        }
        return event;
    }

    /** 删除事件（误报/测试事件清理）。 */
    @Transactional public void delete(Long id) {
        delete(id, "SYSTEM");
    }

    @Transactional public void delete(Long id, String actor) {
        RescueEvent event = rescueEventRepository.findById(id).orElseThrow(EventNotFoundException::new);
        rescueEventRepository.delete(event);
        auditLogService.record(actor, "EVENT_DELETED", "EVENT", String.valueOf(id), "SUCCESS", "删除误报或测试事件");
    }

    /** Resolves every non-terminal SOS event for a device (device-side SOS cancel). */
    @Transactional public void resolveOpenForDevice(String deviceId) {
        for (RescueEvent event : rescueEventRepository.findByDeviceIdAndTypeAndStatusNotIn(deviceId, "SOS", RescueEventStatus.terminalNames())) {
            String before = event.getStatus();
            event.transitionTo(RescueEventStatus.RESOLVED);
            timelineService.recordTransition(event, before, "DEVICE:" + deviceId, "设备端取消 SOS");
        }
    }
    public static class DuplicateEventException extends RuntimeException {}
    public static class EventNotFoundException extends RuntimeException {}
}
