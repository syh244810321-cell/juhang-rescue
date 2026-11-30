package cn.juhang.rescue.navigation;

import cn.juhang.rescue.control.CommandAckRequest;
import cn.juhang.rescue.rescuetask.RescueTaskService;
import cn.juhang.rescue.userdata.MissionRepository;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.UUID;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;
import static org.junit.jupiter.api.Assertions.*;

/** Real JPA/H2 round trips; deliberately not claimed as a MySQL/ESP32 test. */
@SpringBootTest
class NavigationPersistenceTest {
    @Autowired NavigationService navigation;
    @Autowired MissionRepository missions;
    @Autowired RescueTaskService tasks;
    private NavigationRequest request() { return new NavigationRequest("集结点", "", 28,120,"搜救","搜寻","",List.of("person"),null); }
    private String device() { return "helmet_" + UUID.randomUUID(); }
    @Test void requestAndReceiptSurviveRepositoryReload() {
        String device = device(); var saved = navigation.setTarget(device, request());
        var current = navigation.current(device).orElseThrow();
        assertEquals(saved.getNavigationRequestId(), current.getNavigationRequestId());
        assertEquals(saved.getNavigationIssuedAt(), current.getNavigationIssuedAt());
        current.markDelivery("SENT", null); missions.save(current);
        navigation.acknowledge(device, new CommandAckRequest(current.getNavigationRequestId(), "NAVIGATE", "SUCCESS", OffsetDateTime.now(), null));
        assertEquals("ACKED", navigation.current(device).orElseThrow().getDeliveryStatus());
    }
    @Test void finishingOldTaskDoesNotCancelNewDestination() {
        String device = device(); var old = navigation.setTarget(device, request());
        var task = tasks.create(device,"旧地点","搜救","搜寻","","person");
        tasks.linkNavigation(task.getId(), old.getNavigationRequestId());
        var next = navigation.setTarget(device, request()); tasks.finish(task.getId());
        assertEquals(next.getNavigationRequestId(), navigation.current(device).orElseThrow().getNavigationRequestId());
        assertEquals("ACTIVE", navigation.current(device).orElseThrow().getStatus());
    }
    @Test void finishingLinkedCurrentTaskPersistsCancellationRequest() {
        String device = device(); var target = navigation.setTarget(device, request());
        var task = tasks.create(device,"地点","搜救","搜寻","","person"); tasks.linkNavigation(task.getId(), target.getNavigationRequestId());
        tasks.finish(task.getId());
        var cancel = navigation.current(device).orElseThrow();
        assertEquals("NAV_CANCEL", cancel.getNavigationCommand()); assertEquals("PENDING", cancel.getDeliveryStatus());
        assertNotEquals(target.getNavigationRequestId(), cancel.getNavigationRequestId());
    }
    @Test void taskAreaSurvivesRepositoryReloadWithoutChangingNavigation() {
        String device = device(); var target = navigation.setTarget(device, request());
        var task = tasks.create(device, "山区集合点", "山地救援", "搜索溪谷", "注意落石", "person");
        assertNull(task.getAreaFenceId(), "Legacy/unbound tasks have no invented area");
        tasks.linkNavigation(task.getId(), target.getNavigationRequestId());
        tasks.linkArea(task.getId(), 17L);
        var reloaded = tasks.list().stream().filter(t -> t.getId().equals(task.getId())).findFirst().orElseThrow();
        assertEquals(17L, reloaded.getAreaFenceId());
        assertEquals(target.getNavigationRequestId(), reloaded.getNavigationRequestId());
        assertEquals("ACTIVE", navigation.current(device).orElseThrow().getStatus());
    }
}
