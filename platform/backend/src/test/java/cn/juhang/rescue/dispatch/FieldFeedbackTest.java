package cn.juhang.rescue.dispatch;

import cn.juhang.rescue.auth.RoleAuthorizationPolicy;
import cn.juhang.rescue.auth.WebUserRole;
import cn.juhang.rescue.audit.AuditLogService;
import cn.juhang.rescue.events.EventTimelineService;
import cn.juhang.rescue.wearable.WearableBindingService;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Optional;
import org.junit.jupiter.api.Test;
import org.springframework.web.server.ResponseStatusException;
import static org.junit.jupiter.api.Assertions.*;
import static org.mockito.Mockito.*;

class FieldFeedbackTest {
    private final DispatchTaskRepository repo = mock(DispatchTaskRepository.class);
    private final DispatchTaskService dispatch = mock(DispatchTaskService.class);
    private final WearableBindingService bindings = mock(WearableBindingService.class);
    private final EventTimelineService timeline = mock(EventTimelineService.class);
    private final AuditLogService audit = mock(AuditLogService.class);
    private final FieldFeedbackService service = new FieldFeedbackService(repo, dispatch, bindings, timeline, audit);
    private DispatchTask task(boolean acknowledged) {
        DispatchTask task = new DispatchTask(new DispatchTaskRequest("搜索", "", "HIGH", "helmet_01", 7L));
        if (acknowledged) task.acknowledge("SUCCESS", null);
        when(repo.findById(1L)).thenReturn(Optional.of(task));
        when(bindings.devicesFor("field")).thenReturn(List.of("helmet_01", "vest_01"));
        return task;
    }
    @Test void onlyBoundWearerCanFeedback() {
        task(true);
        when(bindings.devicesFor("other")).thenReturn(List.of("helmet_02"));
        assertEquals(403, assertThrows(ResponseStatusException.class,
                () -> service.feedback(1L, "IN_PROGRESS", "已到场", "other", WebUserRole.FIELD)).getStatusCode().value());
        verifyNoInteractions(dispatch);
    }
    @Test void actualDeliveryAckRequired() {
        task(false);
        assertEquals(409, assertThrows(ResponseStatusException.class,
                () -> service.feedback(1L, "IN_PROGRESS", "已到场", "field", WebUserRole.FIELD)).getStatusCode().value());
        verifyNoInteractions(dispatch);
    }
    @Test void validFeedbackIsTraceable() {
        task(true);
        service.feedback(1L, "IN_PROGRESS", "已到场", "field", WebUserRole.FIELD);
        verify(dispatch).status(1L, new DispatchStatusRequest("IN_PROGRESS"), "field");
        verify(timeline).recordAction(7L, "FIELD_FEEDBACK", "field", "任务 #1：已到场");
    }
    @Test void doesNotGrantFieldGlobalMutationRights() {
        RoleAuthorizationPolicy policy = new RoleAuthorizationPolicy();
        assertTrue(policy.allows(WebUserRole.FIELD, "POST", "/api/dispatches/1/feedback"));
        assertFalse(policy.allows(WebUserRole.FIELD, "PATCH", "/api/dispatches/1/status"));
        assertFalse(policy.allows(WebUserRole.FIELD, "POST", "/api/dispatches/1/retry"));
        assertFalse(policy.allows(WebUserRole.FIELD, "POST", "/api/dispatches"));
    }
    @Test void blankNoteAndCancelledFeedbackRejected() {
        task(true);
        assertThrows(ResponseStatusException.class, () -> service.feedback(1L, "CANCELLED", "已到场", "field", WebUserRole.FIELD));
        assertThrows(ResponseStatusException.class, () -> service.feedback(1L, "IN_PROGRESS", " ", "field", WebUserRole.FIELD));
        verifyNoInteractions(dispatch);
    }
}
