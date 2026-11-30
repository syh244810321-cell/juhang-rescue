package cn.juhang.rescue.navigation;

import cn.juhang.rescue.control.CommandAckRequest;
import cn.juhang.rescue.userdata.Mission;
import cn.juhang.rescue.userdata.MissionRepository;
import cn.juhang.rescue.device.DevicePresenceRepository;
import cn.juhang.rescue.device.DevicePresence;
import cn.juhang.rescue.mqtt.MqttBridge;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Optional;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.web.server.ResponseStatusException;
import static org.junit.jupiter.api.Assertions.*;
import static org.mockito.Mockito.*;

class NavigationDeliveryTest {
    private final MissionRepository repo = mock(MissionRepository.class);
    private final DevicePresenceRepository presence = mock(DevicePresenceRepository.class);
    private final MqttBridge bridge = mock(MqttBridge.class);
    @SuppressWarnings("unchecked") private final ObjectProvider<MqttBridge> bridges = mock(ObjectProvider.class);
    private final NavigationService service = new NavigationService(repo, bridges, presence, new ObjectMapper());
    private final Mission target = new Mission("helmet_01", "集合点", 120d, 28d);
    private void prepare(boolean online, boolean connected) {
        when(repo.findTopByDeviceNameOrderByIdDesc("helmet_01")).thenReturn(Optional.of(target));
        when(repo.findByNavigationRequestId(target.getNavigationRequestId())).thenReturn(Optional.of(target));
        when(repo.save(any())).thenAnswer(i -> i.getArgument(0));
        when(bridges.getIfAvailable()).thenReturn(bridge); when(bridge.isRunning()).thenReturn(connected);
        DevicePresence p = mock(DevicePresence.class); when(p.getStatus()).thenReturn(online ? "ONLINE" : "OFFLINE");
        when(presence.findById("helmet_01")).thenReturn(Optional.of(p));
    }
    private CommandAckRequest ack(String id, String command, String state) {
        return new CommandAckRequest(id, command, state, OffsetDateTime.now(), null);
    }
    @Test void savedOfflineAndDisconnectedStatesAreNotReceipts() {
        prepare(false, true);
        assertEquals("QUEUED", service.sendCurrent("helmet_01", target.getNavigationRequestId()).getDeliveryStatus());
        verify(bridge, never()).publish(anyString(), anyString());
        prepare(true, false);
        assertEquals("PENDING", service.sendCurrent("helmet_01", target.getNavigationRequestId()).getDeliveryStatus());
    }
    @Test void sentHasStableIdCoordinatesAndTimeAcrossRetry() throws Exception {
        prepare(true, true);
        String id = target.getNavigationRequestId(); Long issued = target.getNavigationIssuedAt();
        service.sendCurrent("helmet_01", id); target.markDelivery("TIMEOUT", "timeout"); service.sendCurrent("helmet_01", id);
        assertEquals(id, target.getNavigationRequestId()); assertEquals(issued, target.getNavigationIssuedAt());
        var payload = new ObjectMapper().readTree(new ObjectMapper().writeValueAsString(NavigationService.payload(target)));
        assertEquals("GCJ-02", payload.path("coordinateSystem").asText());
        assertEquals(id, payload.path("requestId").asText()); assertEquals("SENT", target.getDeliveryStatus());
        verify(bridge, times(2)).publish(eq("rescue/helmet/helmet_01/command"), anyString());
    }
    @Test void onlyCurrentCorrectDeviceAndCommandCanAck() {
        prepare(true, true); service.sendCurrent("helmet_01", target.getNavigationRequestId());
        service.acknowledge("helmet_02", ack(target.getNavigationRequestId(), "NAVIGATE", "SUCCESS"));
        service.acknowledge("helmet_01", ack(target.getNavigationRequestId(), "NAV_CANCEL", "SUCCESS"));
        assertEquals("SENT", target.getDeliveryStatus());
        service.acknowledge("helmet_01", ack(target.getNavigationRequestId(), "NAVIGATE", "SUCCESS"));
        assertEquals("ACKED", target.getDeliveryStatus());
        service.acknowledge("helmet_01", ack(target.getNavigationRequestId(), "NAVIGATE", "FAILED"));
        assertEquals("ACKED", target.getDeliveryStatus(), "late conflicting duplicate must not regress ACK");
    }
    @Test void supersededAckAndOldRetryCannotAlterNewTarget() {
        prepare(true, true); target.markDelivery("SENT", null);
        Mission replacement = new Mission("helmet_01", "新地点", 121d, 29d);
        when(repo.findTopByDeviceNameOrderByIdDesc("helmet_01")).thenReturn(Optional.of(replacement));
        service.acknowledge("helmet_01", ack(target.getNavigationRequestId(), "NAVIGATE", "SUCCESS"));
        assertEquals("PENDING", replacement.getDeliveryStatus()); assertEquals("SENT", target.getDeliveryStatus());
        assertThrows(ResponseStatusException.class, () -> service.sendCurrent("helmet_01", target.getNavigationRequestId()));
        assertThrows(ResponseStatusException.class, () -> service.cancelExpected("helmet_01", target.getNavigationRequestId()));
    }
    @Test void cancellationHasNewIdAndCannotReenableTarget() {
        prepare(true, true); when(repo.findByDeviceNameAndStatus("helmet_01", "ACTIVE")).thenReturn(List.of(target));
        Mission cancellation = service.cancelExpected("helmet_01", target.getNavigationRequestId());
        assertNotEquals(target.getNavigationRequestId(), cancellation.getNavigationRequestId());
        assertEquals("NAV_CANCEL", cancellation.getNavigationCommand()); assertEquals("CANCELLED", cancellation.getStatus());
        assertTrue(cancellation.getNavigationIssuedAt() > target.getNavigationIssuedAt());
    }
    @Test void unlinkedHistoricalTaskCannotCancelCurrentDestination() {
        prepare(true, true); service.cancelLinked("helmet_01", null); service.cancelLinked("helmet_01", "old-request");
        verify(repo, never()).save(any()); assertEquals("ACTIVE", target.getStatus());
    }
}
