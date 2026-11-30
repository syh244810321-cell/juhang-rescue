package cn.juhang.rescue.dispatch;

import cn.juhang.rescue.auth.WebUserRole;
import cn.juhang.rescue.audit.AuditLogService;
import cn.juhang.rescue.events.EventTimelineService;
import cn.juhang.rescue.wearable.WearableBindingService;
import org.springframework.http.HttpStatus;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
import org.springframework.web.server.ResponseStatusException;

/** Narrow field feedback: a bound wearer can update only an ACKed assigned task. */
@Service
public class FieldFeedbackService {
    private final DispatchTaskRepository repository;
    private final DispatchTaskService dispatch;
    private final WearableBindingService bindings;
    private final EventTimelineService timeline;
    private final AuditLogService audit;

    public FieldFeedbackService(DispatchTaskRepository repository, DispatchTaskService dispatch,
            WearableBindingService bindings, EventTimelineService timeline, AuditLogService audit) {
        this.repository = repository; this.dispatch = dispatch; this.bindings = bindings;
        this.timeline = timeline; this.audit = audit;
    }

    @Transactional
    public DispatchTask feedback(Long id, String status, String note, String actor, WebUserRole role) {
        DispatchTask task = repository.findById(id).orElseThrow(DispatchTaskService.NotFoundException::new);
        if (role == null || actor == null || (role == WebUserRole.FIELD
                && !bindings.devicesFor(actor).contains(task.getAssignedDeviceId()))) {
            audit.recordDenied(actor == null ? "UNKNOWN" : actor, "FIELD_FEEDBACK_DENIED", "DISPATCH",
                    String.valueOf(id), "任务不属于当前账号绑定的设备");
            throw new ResponseStatusException(HttpStatus.FORBIDDEN, "仅可反馈分配给本人绑定设备的任务");
        }
        if (!"ACKED".equals(task.getDeliveryStatus()))
            throw new ResponseStatusException(HttpStatus.CONFLICT, "设备尚未确认接收，请等待真实回执后反馈");
        if (status == null || !java.util.List.of("IN_PROGRESS", "DONE").contains(status)
                || note == null || note.isBlank() || note.length() > 500)
            throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "请填写有效执行状态和 1～500 字现场反馈");
        DispatchTask result = dispatch.status(id, new DispatchStatusRequest(status), actor);
        if (task.getEventId() != null)
            timeline.recordAction(task.getEventId(), "FIELD_FEEDBACK", actor, "任务 #" + id + "：" + note.trim());
        audit.record(actor, "FIELD_FEEDBACK", "DISPATCH", String.valueOf(id), "SUCCESS", note.trim());
        return result;
    }
}
