package cn.juhang.rescue.intercom;

import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.edgemedia.EdgeMediaProperties;
import java.time.Instant;
import java.util.Map;
import org.junit.jupiter.api.Test;
import org.springframework.test.util.ReflectionTestUtils;
import org.springframework.test.web.servlet.setup.MockMvcBuilders;

import static org.junit.jupiter.api.Assertions.*;
import static org.mockito.Mockito.*;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.post;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.*;

class IntercomRetirementTest {
    @Test
    void creationAndAcceptanceAreRetired() {
        IntercomService service = new IntercomService();
        assertThrows(IntercomService.DisabledCallException.class, () -> service.request("helmet_01", "helmet_02"));
        assertThrows(IntercomService.DisabledCallException.class, () -> service.accept("old-call", "helmet_02"));
        assertNull(service.findForDevice("helmet_01"));
        assertNull(service.activePeerFor("helmet_01"));
    }

    @Test
    @SuppressWarnings("unchecked")
    void oldActiveCallsCannotKeepRoutingAudio() {
        IntercomService service = new IntercomService();
        Map<String, IntercomService.Call> calls = (Map<String, IntercomService.Call>) ReflectionTestUtils.getField(service, "calls");
        Map<String, String> peers = (Map<String, String>) ReflectionTestUtils.getField(service, "activePeerByDevice");
        calls.put("old", new IntercomService.Call("old", "helmet_01", "helmet_02", IntercomService.CallState.ACTIVE, Instant.now(), Instant.now(), null));
        peers.put("helmet_01", "helmet_02");
        assertNull(service.activePeerFor("helmet_01"));
        assertTrue(peers.isEmpty());
        assertEquals(IntercomService.CallState.ENDED, service.find("old").state());
        assertNotNull(service.find("old").endedAt());
    }

    @Test
    void apiReturnsGoneForAuthenticatedLegacyClient() throws Exception {
        WebLoginService login = mock(WebLoginService.class);
        when(login.isValid("Bearer test")).thenReturn(true);
        var mvc = MockMvcBuilders.standaloneSetup(new IntercomController(new IntercomService(), login, new EdgeMediaProperties())).build();
        mvc.perform(post("/api/intercom/calls").header("Authorization", "Bearer test")
                .contentType("application/json").content("{\"initiatorDeviceId\":\"helmet_01\",\"targetDeviceId\":\"helmet_02\"}"))
                .andExpect(status().isGone()).andExpect(jsonPath("$.code").value("DEVICE_INTERCOM_RETIRED"));
        mvc.perform(post("/api/intercom/calls").contentType("application/json")
                .content("{\"initiatorDeviceId\":\"helmet_01\",\"targetDeviceId\":\"helmet_02\"}"))
                .andExpect(status().isUnauthorized());
    }
}
