package cn.juhang.rescue.events;

import cn.juhang.rescue.auth.WebLoginService;
import java.util.List;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.autoconfigure.web.servlet.AutoConfigureMockMvc;
import org.springframework.boot.test.context.SpringBootTest;
import org.springframework.http.MediaType;
import org.springframework.test.web.servlet.MockMvc;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.patch;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.jsonPath;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.status;

@SpringBootTest
@AutoConfigureMockMvc
class RescueEventStatusServiceTest {

    @Autowired private SosEventService service;
    @Autowired private EventTimelineService timelineService;
    @Autowired private WebLoginService loginService;
    @Autowired private MockMvc mvc;

    private RescueEvent create(String suffix) {
        return service.create(new RescueEventCreateRequest(
                "helmet_state_" + suffix, "MANUAL_REPORT", "HIGH",
                "状态机测试事件 " + suffix, 27.9942, 120.6994));
    }

    private RescueEvent move(RescueEvent event, RescueEventStatus status) {
        return service.changeStatus(event.getId(), new RescueEventStatusRequest(status));
    }

    @Test
    void supportsCompleteOperationalLifecycle() {
        RescueEvent event = create("full");
        assertEquals("ACKNOWLEDGED", move(event, RescueEventStatus.ACKNOWLEDGED).getStatus());
        assertEquals("DISPATCHED", move(event, RescueEventStatus.DISPATCHED).getStatus());
        assertEquals("IN_PROGRESS", move(event, RescueEventStatus.IN_PROGRESS).getStatus());
        assertEquals("RESOLVED", move(event, RescueEventStatus.RESOLVED).getStatus());
        assertEquals(5, timelineService.list(event.getId()).size());
    }

    @Test
    void retainsCompatibleDirectResolutionAndIdempotentRetry() {
        RescueEvent event = create("compat");
        move(event, RescueEventStatus.ACKNOWLEDGED);
        assertEquals("ACKNOWLEDGED", move(event, RescueEventStatus.ACKNOWLEDGED).getStatus());
        assertEquals("RESOLVED", move(event, RescueEventStatus.RESOLVED).getStatus());
    }

    @Test
    void rejectsSkippedAndBackwardsTransitions() {
        RescueEvent event = create("invalid");
        assertThrows(InvalidStatusTransitionException.class,
                () -> move(event, RescueEventStatus.IN_PROGRESS));
        move(event, RescueEventStatus.FALSE_ALARM);
        assertThrows(InvalidStatusTransitionException.class,
                () -> move(event, RescueEventStatus.ACKNOWLEDGED));
    }

    @Test
    void openQueryContainsEveryNonTerminalStateOnly() {
        RescueEvent open = create("open-query");
        RescueEvent dispatched = create("dispatched-query");
        move(dispatched, RescueEventStatus.ACKNOWLEDGED);
        move(dispatched, RescueEventStatus.DISPATCHED);
        RescueEvent cancelled = create("cancelled-query");
        move(cancelled, RescueEventStatus.CANCELLED);

        List<Long> ids = service.open().stream().map(RescueEvent::getId).toList();
        assertTrue(ids.contains(open.getId()));
        assertTrue(ids.contains(dispatched.getId()));
        assertFalse(ids.contains(cancelled.getId()));
    }

    @Test
    void apiReturnsReadableConflictForInvalidTransition() throws Exception {
        RescueEvent event = create("api-conflict");
        String token = loginService.login("test-admin", "test-password").token();

        mvc.perform(patch("/api/events/{id}/status", event.getId())
                        .header("Authorization", "Bearer " + token)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"status\":\"IN_PROGRESS\"}"))
                .andExpect(status().isConflict())
                .andExpect(jsonPath("$.code").value("INVALID_EVENT_TRANSITION"))
                .andExpect(jsonPath("$.from").value("OPEN"))
                .andExpect(jsonPath("$.to").value("IN_PROGRESS"));
    }

    @Test
    void timelineRecordsAuthenticatedOperatorAndNote() throws Exception {
        RescueEvent event = create("timeline-actor");
        String token = loginService.login("test-admin", "test-password").token();

        mvc.perform(patch("/api/events/{id}/status", event.getId())
                        .header("Authorization", "Bearer " + token)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"status\":\"ACKNOWLEDGED\",\"note\":\"已电话核实\"}"))
                .andExpect(status().isOk());

        List<EventTimeline> timeline = timelineService.list(event.getId());
        assertEquals(2, timeline.size());
        assertEquals("STATUS_CHANGED", timeline.get(1).getAction());
        assertEquals("test-admin", timeline.get(1).getActor());
        assertEquals("已电话核实", timeline.get(1).getNote());
    }
}
