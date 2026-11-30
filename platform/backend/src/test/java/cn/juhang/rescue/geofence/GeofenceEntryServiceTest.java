package cn.juhang.rescue.geofence;

import cn.juhang.rescue.events.RescueEventRepository;
import cn.juhang.rescue.telemetry.TelemetryRequest;
import cn.juhang.rescue.telemetry.TelemetryService;
import java.time.OffsetDateTime;
import java.util.List;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;

import static org.junit.jupiter.api.Assertions.assertEquals;

/**
 * Verifies the geofence "first entry" event semantics: one event per
 * OUTSIDE-&gt;INSIDE transition, hysteresis on exit, no phantom entry when a
 * device powers on already inside, and re-entry creating a new event.
 * Cooldown is disabled here to test the state machine in isolation.
 */
@SpringBootTest(properties = "rescue.geofence.entry.cooldown-seconds=0")
class GeofenceEntryServiceTest {

  @Autowired private GeofenceService geofenceService;
  @Autowired private RescueEventRepository eventRepository;
  @Autowired private TelemetryService telemetryService;

  private static final double FENCE_LAT = 27.9942;
  private static final double FENCE_LON = 120.6994;

  private void createDangerFence(double radiusMeters) {
    geofenceService.create(new GeofenceRequest("test-danger", "DANGER", "CIRCLE", FENCE_LAT, FENCE_LON, radiusMeters, null, true));
  }

  @Test
  void polygonFence_entryDetection() {
    String device = "helmet_test_c";
    // 方形多边形围栏 [lng,lat]；用完删除，避免干扰其他测试（onTelemetry 检查所有 DANGER 围栏）
    List<List<Double>> pts = List.of(
        List.of(120.695, 27.990), List.of(120.705, 27.990),
        List.of(120.705, 28.000), List.of(120.695, 28.000));
    Geofence poly = geofenceService.create(new GeofenceRequest("test-poly", "DANGER", "POLYGON", null, null, null, pts, true));
    try {
      telemetry(device, 28.010, 120.710);  // 围栏外
      assertEquals(0, entryEventCount(device), "outside polygon should not create an event");

      telemetry(device, 27.995, 120.700);  // 围栏内
      assertEquals(1, entryEventCount(device), "first entry into polygon should create exactly one event");
    } finally {
      geofenceService.delete(poly.getId());
    }
  }

  private void telemetry(String device, double lat, double lon) {
    telemetryService.accept(new TelemetryRequest(device, OffsetDateTime.now(), lat, lon, null, null, null, null, null, null, null));
  }

  private long entryEventCount(String device) {
    return eventRepository.findTop200ByOrderByOccurredAtDesc().stream()
        .filter(e -> "GEOFENCE_ENTER".equals(e.getType()) && device.equals(e.getDeviceId()))
        .count();
  }

  @Test
  void createsOneEventPerFirstEntry_withHysteresis() {
    String device = "helmet_test_a";
    createDangerFence(200);

    // outside (~1 km) -> no event
    telemetry(device, FENCE_LAT + 0.009, FENCE_LON);
    assertEquals(0, entryEventCount(device), "outside should not create an event");

    // enter (~11 m inside) -> exactly one event
    telemetry(device, FENCE_LAT + 0.0001, FENCE_LON);
    assertEquals(1, entryEventCount(device), "first entry should create exactly one event");

    // still inside -> no duplicate
    telemetry(device, FENCE_LAT + 0.0001, FENCE_LON + 0.0001);
    assertEquals(1, entryEventCount(device), "staying inside must not duplicate the event");

    // leave beyond exit radius (200 + 20 = 220 m; this point ~222 m) -> no new event
    telemetry(device, FENCE_LAT + 0.002, FENCE_LON);
    assertEquals(1, entryEventCount(device), "leaving must not create an event");

    // re-enter -> a second event
    telemetry(device, FENCE_LAT + 0.0001, FENCE_LON);
    assertEquals(2, entryEventCount(device), "re-entry after leaving should create a new event");
  }

  @Test
  void firstObservationInsideFiresNoPhantomEntry() {
    String device = "helmet_test_b";
    createDangerFence(200);

    // First telemetry is already inside: establish state silently, no phantom entry.
    telemetry(device, FENCE_LAT + 0.0001, FENCE_LON);
    assertEquals(0, entryEventCount(device), "a device that powers on inside must not fire an entry event");

    // And staying inside still creates nothing.
    telemetry(device, FENCE_LAT + 0.0001, FENCE_LON);
    assertEquals(0, entryEventCount(device));
  }
}
