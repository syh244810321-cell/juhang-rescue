package cn.juhang.rescue.edgemedia;

import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.auth.WebUserRole;
import cn.juhang.rescue.device.DevicePresenceService;
import org.junit.jupiter.api.Test;
import org.springframework.test.web.servlet.setup.MockMvcBuilders;
import static org.mockito.Mockito.*;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.*;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.*;

class EdgeMediaControllerTest {
    @Test void fieldCannotStartOrUploadSpeechButMayListen() throws Exception {
        var login = mock(WebLoginService.class);
        when(login.isValid("Bearer field")).thenReturn(true);
        when(login.roleFor("Bearer field")).thenReturn(WebUserRole.FIELD);
        var props = new EdgeMediaProperties();
        var mvc = MockMvcBuilders.standaloneSetup(new EdgeMediaController(new EdgeMediaService(props), props, login, mock(DevicePresenceService.class))).build();
        var base = "/api/edge-media/devices/helmet_01";
        mvc.perform(post(base + "/downlink/session").header("Authorization", "Bearer field")).andExpect(status().isForbidden());
        mvc.perform(post(base + "/downlink").header("Authorization", "Bearer field").contentType("application/octet-stream").content(new byte[]{0,0})).andExpect(status().isForbidden());
        mvc.perform(get(base + "/uplink").header("Authorization", "Bearer field")).andExpect(status().isNoContent());
        mvc.perform(get(base + "/status")).andExpect(status().isUnauthorized());
    }

    @Test void commanderNeedsCurrentSessionAndStopInvalidatesIt() throws Exception {
        var login = mock(WebLoginService.class);
        when(login.isValid("Bearer command")).thenReturn(true);
        when(login.roleFor("Bearer command")).thenReturn(WebUserRole.COMMANDER);
        var props = new EdgeMediaProperties(); var service = new EdgeMediaService(props);
        var mvc = MockMvcBuilders.standaloneSetup(new EdgeMediaController(service, props, login, mock(DevicePresenceService.class))).build();
        var base = "/api/edge-media/devices/helmet_01";
        mvc.perform(post(base + "/downlink/session").header("Authorization", "Bearer command")).andExpect(status().isOk()).andExpect(jsonPath("$.sessionId").isNotEmpty());
        mvc.perform(post(base + "/downlink").header("Authorization", "Bearer command").contentType("application/octet-stream").content(new byte[]{0,0})).andExpect(status().isConflict());
        var session = service.beginDownlink("helmet_01");
        mvc.perform(post(base + "/downlink").header("Authorization", "Bearer command").header("X-Edge-Session", session).contentType("application/octet-stream").content(new byte[]{0,0})).andExpect(status().isNoContent());
        mvc.perform(delete(base + "/downlink/session").header("Authorization", "Bearer command").header("X-Edge-Session", session)).andExpect(status().isNoContent());
        mvc.perform(post(base + "/downlink").header("Authorization", "Bearer command").header("X-Edge-Session", session).contentType("application/octet-stream").content(new byte[]{0,0})).andExpect(status().isConflict());
    }
}
