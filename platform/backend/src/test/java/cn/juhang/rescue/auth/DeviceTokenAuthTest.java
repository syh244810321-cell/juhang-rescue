package cn.juhang.rescue.auth;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import cn.juhang.rescue.device.DevicePresenceService;
import cn.juhang.rescue.camera.CameraCaptureController;
import cn.juhang.rescue.camera.CameraCaptureService;
import cn.juhang.rescue.camera.CameraSnapshot;
import cn.juhang.rescue.edgemedia.EdgeMediaController;
import cn.juhang.rescue.edgemedia.EdgeMediaProperties;
import cn.juhang.rescue.edgemedia.EdgeMediaService;
import cn.juhang.rescue.intercom.IntercomController;
import cn.juhang.rescue.intercom.IntercomService;
import cn.juhang.rescue.events.EventEvidenceService;
import cn.juhang.rescue.events.EventTimelineService;
import cn.juhang.rescue.events.RescueEventController;
import cn.juhang.rescue.events.RescueEventCreateRequest;
import cn.juhang.rescue.events.SosEventRequest;
import cn.juhang.rescue.events.SosEventService;
import cn.juhang.rescue.mission.MissionContextController;
import cn.juhang.rescue.mission.MissionContextService;
import cn.juhang.rescue.voice.TtsAudioService;
import cn.juhang.rescue.voice.VoiceController;
import cn.juhang.rescue.voice.VoiceProperties;
import cn.juhang.rescue.voice.VoiceService;
import com.fasterxml.jackson.databind.ObjectMapper;
import jakarta.servlet.http.HttpServletRequest;
import java.time.OffsetDateTime;
import org.junit.jupiter.api.Test;
import org.springframework.http.HttpStatus;
import org.springframework.mock.web.MockMultipartFile;
import org.springframework.beans.factory.ObjectProvider;
import cn.juhang.rescue.mqtt.MqttBridge;
import org.springframework.web.server.ResponseStatusException;

class DeviceTokenAuthTest {
    @Test
    void rejectsMissingAndBlankTokens() {
        assertFalse(DeviceTokenVerifier.matches(null, ""));
        assertFalse(DeviceTokenVerifier.matches("", ""));
        assertFalse(DeviceTokenVerifier.matches("   ", "device-token"));
        assertFalse(DeviceTokenVerifier.matches("device-token", null));
        assertFalse(DeviceTokenVerifier.matches("device-token", " "));
    }

    @Test
    void acceptsOnlyAnExactConfiguredToken() {
        assertTrue(DeviceTokenVerifier.matches("unit-test-device-token", "unit-test-device-token"));
        assertFalse(DeviceTokenVerifier.matches("unit-test-device-token", "other-token"));
    }

    @Test
    void edgeMediaAndIntercomRejectBlankHeaderWhenUnconfigured() {
        EdgeMediaProperties properties = new EdgeMediaProperties();
        assertTrue(properties.getDeviceToken().isBlank());

        EdgeMediaService edgeService = mock(EdgeMediaService.class);
        DevicePresenceService presenceService = mock(DevicePresenceService.class);
        EdgeMediaController edgeController = new EdgeMediaController(
                edgeService, properties, mock(WebLoginService.class), presenceService);
        RuntimeException edgeDenied = assertThrows(RuntimeException.class,
                () -> edgeController.uploadUplink("helmet_01", "", new byte[] {1, 2}));
        assertEquals("UnauthorizedException", edgeDenied.getClass().getSimpleName());
        verifyNoInteractions(edgeService, presenceService);

        IntercomService intercomService = mock(IntercomService.class);
        IntercomController intercomController = new IntercomController(
                intercomService, mock(WebLoginService.class), properties);
        RuntimeException intercomDenied = assertThrows(RuntimeException.class,
                () -> intercomController.deviceCall("helmet_01", ""));
        assertEquals("UnauthorizedException", intercomDenied.getClass().getSimpleName());
        verifyNoInteractions(intercomService);
    }

    @Test
    void voiceDeviceEndpointRejectsBlankHeaderWhenTokenIsUnset() throws Exception {
        VoiceService voiceService = mock(VoiceService.class);
        VoiceController controller = new VoiceController(voiceService, voiceProperties(""),
                mock(TtsAudioService.class), mock(WebLoginService.class));
        HttpServletRequest request = mock(HttpServletRequest.class);
        when(request.getHeader("X-Device-Token")).thenReturn("");

        ResponseStatusException denied = assertThrows(ResponseStatusException.class,
                () -> controller.textTurn(request, new ObjectMapper().createObjectNode().put("question", "test")));
        assertEquals(HttpStatus.UNAUTHORIZED, denied.getStatusCode());
        verifyNoInteractions(voiceService);
    }

    @Test
    void voiceDeviceEndpointAcceptsConfiguredToken() throws Exception {
        VoiceService voiceService = mock(VoiceService.class);
        VoiceController controller = new VoiceController(voiceService, voiceProperties("unit-test-device-token"),
                mock(TtsAudioService.class), mock(WebLoginService.class));
        HttpServletRequest request = mock(HttpServletRequest.class);
        when(request.getHeader("X-Device-Token")).thenReturn("unit-test-device-token");

        assertNotNull(controller.textTurn(request,
                new ObjectMapper().createObjectNode().put("question", "test")));
    }

    @Test
    void cameraSnapshotUploadRejectsMissingOrWrongToken() {
        EdgeMediaProperties properties = new EdgeMediaProperties();
        properties.setDeviceToken("camera-edge-test-token");
        CameraCaptureService service = mock(CameraCaptureService.class);
        CameraCaptureController controller = cameraController(service, properties);
        MockMultipartFile image = new MockMultipartFile("image", "capture.jpg", "image/jpeg", new byte[] {1, 2, 3});

        ResponseStatusException missing = assertThrows(ResponseStatusException.class,
                () -> controller.upload("camera_01", null, image, null, null, null));
        ResponseStatusException wrong = assertThrows(ResponseStatusException.class,
                () -> controller.upload("camera_01", "wrong-token", image, null, null, null));
        assertEquals(HttpStatus.UNAUTHORIZED, missing.getStatusCode());
        assertEquals(HttpStatus.UNAUTHORIZED, wrong.getStatusCode());
        verifyNoInteractions(service);
    }

    @Test
    void cameraSnapshotUploadAcceptsConfiguredToken() {
        EdgeMediaProperties properties = new EdgeMediaProperties();
        properties.setDeviceToken("camera-edge-test-token");
        CameraCaptureService service = mock(CameraCaptureService.class);
        CameraCaptureController controller = cameraController(service, properties);
        MockMultipartFile image = new MockMultipartFile("image", "capture.jpg", "image/jpeg", new byte[] {1, 2, 3});
        CameraSnapshot expected = mock(CameraSnapshot.class);
        when(service.storeSnapshot("camera_01", null, "event-1", null, image)).thenReturn(expected);

        assertEquals(expected, controller.upload("camera_01", "camera-edge-test-token", image, null, "event-1", null));
    }

    @Test
    void missionContextReadRequiresWebSessionOrEdgeToken() {
        EdgeMediaProperties properties = new EdgeMediaProperties();
        properties.setDeviceToken("camera-edge-test-token");
        WebLoginService loginService = mock(WebLoginService.class);
        when(loginService.isValid("Bearer valid-web-session")).thenReturn(true);
        MissionContextService service = mock(MissionContextService.class);
        MissionContextController controller = new MissionContextController(service, loginService, properties);

        HttpServletRequest missing = mock(HttpServletRequest.class);
        ResponseStatusException denied = assertThrows(ResponseStatusException.class, () -> controller.get(missing));
        assertEquals(HttpStatus.UNAUTHORIZED, denied.getStatusCode());

        HttpServletRequest device = mock(HttpServletRequest.class);
        when(device.getHeader("X-Edge-Device-Token")).thenReturn("camera-edge-test-token");
        controller.get(device);

        HttpServletRequest browser = mock(HttpServletRequest.class);
        when(browser.getHeader("Authorization")).thenReturn("Bearer valid-web-session");
        controller.get(browser);
    }

    @Test
    void deviceEventAndSosRequireRelayTokenAndTagDeviceActor() {
        String token = "relay-event-test-token";
        WebLoginService loginService = mock(WebLoginService.class);
        SosEventService service = mock(SosEventService.class);
        RescueEventController controller = new RescueEventController(service,
                mock(EventTimelineService.class), mock(EventEvidenceService.class),
                loginService, voiceProperties(token));
        RescueEventCreateRequest event = new RescueEventCreateRequest(
                "helmet_01", "MANUAL_REPORT", "MEDIUM", "设备发现目标", null, null);

        ResponseStatusException denied = assertThrows(ResponseStatusException.class,
                () -> controller.create(null, "wrong-token", event));
        assertEquals(HttpStatus.UNAUTHORIZED, denied.getStatusCode());
        controller.create(null, token, event);
        org.mockito.Mockito.verify(service).create(event, "DEVICE:helmet_01");

        SosEventRequest sos = new SosEventRequest("helmet_01", "sos-auth-test", OffsetDateTime.now(), "button");
        assertThrows(ResponseStatusException.class, () -> controller.sos(null, sos));
        controller.sos(token, sos);
        org.mockito.Mockito.verify(service).record(sos);
    }

    private CameraCaptureController cameraController(CameraCaptureService service, EdgeMediaProperties properties) {
        @SuppressWarnings("unchecked")
        ObjectProvider<MqttBridge> mqttBridge = mock(ObjectProvider.class);
        return new CameraCaptureController(service, mqttBridge, new ObjectMapper(), properties);
    }

    private VoiceProperties voiceProperties(String token) {
        return new VoiceProperties(null, null, null, null, null, null, token,
                0, 0, 0, 0, null, null, null, null, 0, 0, 0, 0);
    }
}
