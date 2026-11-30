package cn.juhang.rescue.auth;

import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.get;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.patch;
import static org.springframework.test.web.servlet.request.MockMvcRequestBuilders.post;
import static org.springframework.test.web.servlet.result.MockMvcResultMatchers.status;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.time.OffsetDateTime;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.UUID;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.autoconfigure.web.servlet.AutoConfigureMockMvc;
import org.springframework.boot.test.context.SpringBootTest;
import org.springframework.http.MediaType;
import org.springframework.test.web.servlet.MockMvc;
import org.springframework.mock.web.MockHttpServletResponse;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;

@SpringBootTest(properties = {
        "rescue.web-login.ip-max-failed-attempts=2",
        "rescue.voice.device-token=legacy-http-test-token"
})
@AutoConfigureMockMvc
class ApiAccessInterceptorTest {
    @Autowired private MockMvc mvc;
    @Autowired private ObjectMapper objectMapper;
    @Autowired private cn.juhang.rescue.audit.AuditLogRepository auditLogRepository;

    @Test
    void rejectsAnonymousBrowserBusinessRequest() throws Exception {
        mvc.perform(get("/api/events"))
                .andExpect(status().isUnauthorized());
        mvc.perform(post("/api/dispatches")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"title\":\"test\",\"priority\":\"NORMAL\"}"))
                .andExpect(status().isUnauthorized());
    }

    @Test
    void limitsFailedLoginRequestsFromSameClientAddress() throws Exception {
        String body = "{\"username\":\"unknown-ip-limit\",\"password\":\"wrong-password\"}";
        for (int attempt = 0; attempt < 2; attempt++) {
            mvc.perform(post("/api/auth/login")
                            .with(request -> { request.setRemoteAddr("198.51.100.77"); return request; })
                            .contentType(MediaType.APPLICATION_JSON)
                            .content(body))
                    .andExpect(status().isUnauthorized());
        }
        mvc.perform(post("/api/auth/login")
                        .with(request -> { request.setRemoteAddr("198.51.100.77"); return request; })
                        .contentType(MediaType.APPLICATION_JSON)
                        .content(body))
                .andExpect(status().isTooManyRequests());
    }

    @Test
    void acceptsBrowserBusinessRequestWithValidSession() throws Exception {
        String loginJson = mvc.perform(post("/api/auth/login")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"username\":\"test-admin\",\"password\":\"test-password\"}"))
                .andExpect(status().isOk())
                .andReturn().getResponse().getContentAsString();
        JsonNode login = objectMapper.readTree(loginJson);

        mvc.perform(get("/api/events")
                        .header("Authorization", "Bearer " + login.path("token").asText()))
                .andExpect(status().isOk());
    }

    @Test
    void legacyTelemetryRequiresDeviceToken() throws Exception {
        Map<String, Object> telemetry = new LinkedHashMap<>();
        telemetry.put("deviceId", "helmet_compat_test");
        telemetry.put("timestamp", OffsetDateTime.now().toString());
        telemetry.put("latitude", 0.0);
        telemetry.put("longitude", 0.0);

        mvc.perform(post("/api/telemetry")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content(objectMapper.writeValueAsString(telemetry)))
                .andExpect(status().isUnauthorized());
        mvc.perform(post("/api/telemetry")
                        .header("X-Device-Token", "wrong-token")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content(objectMapper.writeValueAsString(telemetry)))
                .andExpect(status().isUnauthorized());
        mvc.perform(post("/api/telemetry")
                        .header("X-Device-Token", "legacy-http-test-token")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content(objectMapper.writeValueAsString(telemetry)))
                .andExpect(status().isCreated());
    }

    @Test
    void legacyCommandAndSelfCheckRoutesRequireDeviceToken() throws Exception {
        mvc.perform(get("/api/commands/pending/helmet_01"))
                .andExpect(status().isUnauthorized());
        mvc.perform(post("/api/commands/ack")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{}"))
                .andExpect(status().isUnauthorized());
        mvc.perform(post("/api/sheb")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"deviceId\":\"helmet_01\"}"))
                .andExpect(status().isUnauthorized());

        mvc.perform(get("/api/commands/pending/helmet_01")
                        .header("X-Device-Token", "legacy-http-test-token"))
                .andExpect(status().isOk());
        mvc.perform(post("/api/sheb")
                        .header("X-Device-Token", "legacy-http-test-token")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"deviceId\":\"helmet_01\"}"))
                .andExpect(status().isCreated());
        mvc.perform(post("/api/commands/ack")
                        .header("X-Device-Token", "legacy-http-test-token")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{}"))
                .andExpect(status().isBadRequest());
        mvc.perform(get("/api/commands/pending/helmet_01/extra")
                        .header("X-Device-Token", "legacy-http-test-token"))
                .andExpect(status().isUnauthorized());
    }

    @Test
    void browserSessionCannotReplaceDeviceTokenOnFirmwareRoutes() throws Exception {
        String adminToken = login("test-admin", "test-password");
        mvc.perform(get("/api/commands/pending/helmet_01")
                        .header("Authorization", "Bearer " + adminToken))
                .andExpect(status().isUnauthorized());
    }

    @Test
    void legacyDeviceRouteFailsClosedWhenServerTokenIsUnset() throws Exception {
        cn.juhang.rescue.voice.VoiceProperties properties = mock(cn.juhang.rescue.voice.VoiceProperties.class);
        ApiAccessInterceptor interceptor = new ApiAccessInterceptor(
                mock(WebLoginService.class), mock(RoleAuthorizationPolicy.class),
                mock(cn.juhang.rescue.audit.AuditLogService.class), properties);
        HttpServletRequest request = mock(HttpServletRequest.class);
        when(request.getMethod()).thenReturn("POST");
        when(request.getRequestURI()).thenReturn("/api/sheb");
        when(request.getHeader("X-Device-Token")).thenReturn("any-token");
        MockHttpServletResponse response = new MockHttpServletResponse();

        assertFalse(interceptor.preHandle(request, response, new Object()));
        assertEquals(401, response.getStatus());
    }

    @Test
    void routesCameraSnapshotUploadThroughControllerDeviceAuthentication() throws Exception {
        ApiAccessInterceptor interceptor = new ApiAccessInterceptor(
                mock(WebLoginService.class), mock(RoleAuthorizationPolicy.class),
                mock(cn.juhang.rescue.audit.AuditLogService.class), mock(cn.juhang.rescue.voice.VoiceProperties.class));
        HttpServletRequest request = mock(HttpServletRequest.class);
        when(request.getMethod()).thenReturn("POST");
        when(request.getRequestURI()).thenReturn("/api/cameras/camera_01/snapshots");

        assertTrue(interceptor.preHandle(request, mock(HttpServletResponse.class), new Object()));
    }

    @Test
    void routesDeviceEventAndCameraMissionReadsThroughControllerAuthentication() throws Exception {
        ApiAccessInterceptor interceptor = new ApiAccessInterceptor(
                mock(WebLoginService.class), mock(RoleAuthorizationPolicy.class),
                mock(cn.juhang.rescue.audit.AuditLogService.class), mock(cn.juhang.rescue.voice.VoiceProperties.class));
        String[][] requests = {
                {"POST", "/api/events"},
                {"POST", "/api/events/sos"},
                {"GET", "/api/mission-context"}
        };

        for (String[] route : requests) {
            HttpServletRequest request = mock(HttpServletRequest.class);
            when(request.getMethod()).thenReturn(route[0]);
            when(request.getRequestURI()).thenReturn(route[1]);
            assertTrue(interceptor.preHandle(request, mock(HttpServletResponse.class), new Object()), route[1]);
        }
    }

    @Test
    void enforcesCommanderAndFieldMutationBoundaries() throws Exception {
        String adminToken = login("test-admin", "test-password");
        String suffix = UUID.randomUUID().toString().substring(0, 8);
        String commander = "commander-policy-" + suffix;
        String field = "field-policy-" + suffix;
        createAccount(adminToken, commander, "COMMANDER");
        createAccount(adminToken, field, "FIELD");
        String commanderToken = login(commander, "policy-test-password");
        String fieldToken = login(field, "policy-test-password");

        mvc.perform(post("/api/dispatches")
                        .header("Authorization", "Bearer " + commanderToken)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"title\":\"指挥员调度\",\"priority\":\"HIGH\"}"))
                .andExpect(status().isCreated());
        mvc.perform(post("/api/dispatches")
                        .header("Authorization", "Bearer " + fieldToken)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"title\":\"不应允许的调度\",\"priority\":\"HIGH\"}"))
                .andExpect(status().isForbidden());
        mvc.perform(post("/api/events")
                        .header("Authorization", "Bearer " + fieldToken)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"deviceId\":\"helmet-field-policy\",\"type\":\"MANUAL_REPORT\",\"severity\":\"NORMAL\",\"summary\":\"现场人工上报\"}"))
                .andExpect(status().isCreated());
        mvc.perform(patch("/api/events/1/status")
                        .header("Authorization", "Bearer " + fieldToken)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"status\":\"ACKNOWLEDGED\"}"))
                .andExpect(status().isForbidden());
        mvc.perform(post("/api/module-catalog")
                        .header("Authorization", "Bearer " + commanderToken)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"deviceType\":\"HELMET\",\"moduleKey\":\"policy-test\",\"label\":\"权限测试\"}"))
                .andExpect(status().isForbidden());
        mvc.perform(get("/api/events")
                        .header("Authorization", "Bearer " + fieldToken))
                .andExpect(status().isOk());
        assertTrue(auditLogRepository.findTop200ByOrderByCreatedAtDesc().stream()
                .anyMatch(log -> "ACCESS_DENIED".equals(log.getAction()) && field.equals(log.getActor())));
        mvc.perform(get("/api/audit").header("Authorization", "Bearer " + adminToken))
                .andExpect(status().isOk());
        mvc.perform(get("/api/audit").header("Authorization", "Bearer " + fieldToken))
                .andExpect(status().isForbidden());
    }

    private String login(String username, String password) throws Exception {
        String body = mvc.perform(post("/api/auth/login")
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"username\":\"" + username + "\",\"password\":\"" + password + "\"}"))
                .andExpect(status().isOk()).andReturn().getResponse().getContentAsString();
        return objectMapper.readTree(body).path("token").asText();
    }

    private void createAccount(String adminToken, String username, String role) throws Exception {
        mvc.perform(post("/api/auth/admin/accounts")
                        .header("Authorization", "Bearer " + adminToken)
                        .contentType(MediaType.APPLICATION_JSON)
                        .content("{\"username\":\"" + username + "\",\"password\":\"policy-test-password\",\"role\":\"" + role + "\"}"))
                .andExpect(status().isCreated());
    }
}
