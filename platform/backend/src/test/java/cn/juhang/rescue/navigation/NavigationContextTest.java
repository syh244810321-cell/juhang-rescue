package cn.juhang.rescue.navigation;

import cn.juhang.rescue.mission.MissionContextService;
import cn.juhang.rescue.mission.MissionContextUpdateRequest;
import cn.juhang.rescue.mqtt.MqttBridge;
import cn.juhang.rescue.rescuetask.RescueTaskService;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.util.List;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.web.server.ResponseStatusException;
import static org.junit.jupiter.api.Assertions.*;
import static org.mockito.Mockito.*;

class NavigationContextTest {
    private final MissionContextService context = new MissionContextService();
    private final NavigationService navigation = mock(NavigationService.class);
    private final RescueTaskService tasks = mock(RescueTaskService.class);
    @SuppressWarnings("unchecked")
    private NavigationController controller() {
        return new NavigationController(navigation, mock(ObjectProvider.class), new ObjectMapper(), tasks, context);
    }
    private NavigationRequest request(List<String> targets, Long area) {
        return new NavigationRequest("集合点", "北侧", 28, 120, "搜救", "搜索林道", "绕开落石", targets, area);
    }
    @Test
    void publishesExactTargetsAndAreaToCameraContext() {
        var result = controller().navigate("helmet_01", request(List.of("person"), 17L));
        assertEquals(List.of("person"), context.get().detectTargets());
        assertEquals(17L, context.get().areaFenceId());
        assertEquals("搜索林道", context.get().scenario());
        assertEquals(true, result.get("missionContextUpdated"));
        assertEquals("UNVERIFIED", result.get("deliveryStatus"));
        verify(tasks).create("helmet_01", "集合点 北侧", "搜救", "搜索林道", "绕开落石", "person");
    }
    @Test
    void explicitEmptyTargetsDisableRecognitionInsteadOfRestoringOldTargets() {
        context.update(new MissionContextUpdateRequest("搜救", "旧情景", null, List.of("dog"), 5L));
        controller().navigate("helmet_01", request(List.of(), null));
        assertEquals(List.of(), context.get().detectTargets());
        assertNull(context.get().areaFenceId());
        verify(tasks).create("helmet_01", "集合点 北侧", "搜救", "搜索林道", "绕开落石", "");
    }
    @Test
    void omittedTargetsPreserveOldConfiguration() {
        context.update(new MissionContextUpdateRequest("搜救", "旧情景", null, List.of("cat"), 5L));
        controller().navigate("helmet_01", request(null, null));
        assertEquals(List.of("cat"), context.get().detectTargets());
    }
    @Test
    void invalidCoordinatesOrClassDoNotModifyMission() {
        assertThrows(ResponseStatusException.class, () -> controller().navigate("helmet_01", request(List.of("unknown"), null)));
        var zero = new NavigationRequest("集合点", "", 0, 0, "搜救", "测试", "", List.of("person"), null);
        assertThrows(ResponseStatusException.class, () -> controller().navigate("helmet_01", zero));
        verifyNoInteractions(navigation, tasks);
        assertNull(context.get().updatedAt());
    }
    @Test
    void failureToCreateTaskIsNotReportedAsPublishedContext() {
        when(tasks.create(anyString(), anyString(), anyString(), anyString(), anyString(), anyString())).thenThrow(new IllegalStateException("test"));
        var result = controller().navigate("helmet_01", request(List.of("person"), null));
        assertEquals(false, result.get("missionContextUpdated"));
        assertNull(context.get().updatedAt());
    }
}
