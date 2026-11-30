package cn.juhang.rescue.geofence;

import cn.juhang.rescue.events.RescueEvent;
import cn.juhang.rescue.events.RescueEventRepository;
import cn.juhang.rescue.events.EventTimelineService;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import org.springframework.beans.factory.annotation.Value;
import org.springframework.stereotype.Service;

/**
 * Detects "first entry into a DANGER geofence" and creates a single rescue event
 * per transition, not one per telemetry. In-memory state machine per (device,
 * fence): OUTSIDE/INSIDE.
 *
 * Circle: equirectangular distance with exit hysteresis (exit radius > enter radius).
 * Polygon: ray-casting point-in-polygon for entry; exit uses a "consecutive N
 * outside" debounce (a polygon has no simple inflate-by-radius counterpart).
 * Cooldown guards against GPS-jitter flapping for both shapes.
 *
 * First observation silently establishes the state (no phantom entry event).
 * Only DANGER fences create events; SAFE fences stay visualization-only.
 */
@Service
public class GeofenceEntryService {
  private static final double METERS_PER_DEG_LAT = 111_320.0;
  private static final String DANGER = "DANGER";

  private final GeofenceRepository geofenceRepository;
  private final RescueEventRepository eventRepository;
  private final EventTimelineService timelineService;

  /** Exit radius = fence radius + this many meters (circle only). */
  @Value("${rescue.geofence.entry.exit-hysteresis-meters:20}")
  private double exitHysteresisMeters;

  /** No re-entry event for the same device+fence within this window. */
  @Value("${rescue.geofence.entry.cooldown-seconds:30}")
  private long cooldownSeconds;

  /** Polygon exit requires this many consecutive outside observations (debounce). */
  @Value("${rescue.geofence.entry.exit-confirmations:3}")
  private int exitConfirmations;

  // deviceId -> (fenceId -> state)
  private final ConcurrentHashMap<String, Map<Long, GeofenceEntryState>> states =
      new ConcurrentHashMap<>();

  public GeofenceEntryService(GeofenceRepository geofenceRepository,
                              RescueEventRepository eventRepository,
                              EventTimelineService timelineService) {
    this.geofenceRepository = geofenceRepository;
    this.eventRepository = eventRepository;
    this.timelineService = timelineService;
  }

  public void onTelemetry(String deviceId, double latitude, double longitude) {
    OffsetDateTime now = OffsetDateTime.now();
    Map<Long, GeofenceEntryState> deviceStates =
        states.computeIfAbsent(deviceId, k -> new ConcurrentHashMap<>());

    for (Geofence fence : geofenceRepository.findByActiveTrueOrderByUpdatedAtDesc()) {
      if (!DANGER.equals(fence.getType())) continue;

      final boolean[] entryFired = {false};
      deviceStates.compute(fence.getId(), (fid, st) -> {
        GeofenceEntryState s = st != null ? st : new GeofenceEntryState();
        if (!s.initialized) {
          s.initialized = true;
          s.inside = fence.isPolygon()
              ? insidePolygon(latitude, longitude, fence.points())
              : squaredMeters(fence, latitude, longitude) <= fence.getRadiusMeters() * fence.getRadiusMeters();
          return s;
        }
        if (fence.isPolygon()) {
          boolean enterNow = insidePolygon(latitude, longitude, fence.points());
          if (enterNow) {
            s.outsideStreak = 0;
            if (!s.inside && (s.lastEntryAt == null
                || s.lastEntryAt.plusSeconds(cooldownSeconds).isBefore(now))) {
              s.lastEntryAt = now;
              entryFired[0] = true;
            }
            s.inside = true;
          } else if (s.inside) {
            // 去抖：连续 N 次在外才算离开（多边形没有"外圈大一圈"的直接对应）
            s.outsideStreak++;
            if (s.outsideStreak >= exitConfirmations) { s.inside = false; s.outsideStreak = 0; }
          }
        } else {
          double radiusIn = fence.getRadiusMeters();
          double radiusOut = radiusIn + exitHysteresisMeters;
          double d2 = squaredMeters(fence, latitude, longitude);
          boolean enterNow = d2 <= radiusIn * radiusIn;
          boolean exitNow = d2 <= radiusOut * radiusOut;
          if (!s.inside && enterNow) {
            if (s.lastEntryAt == null
                || s.lastEntryAt.plusSeconds(cooldownSeconds).isBefore(now)) {
              s.lastEntryAt = now;
              entryFired[0] = true;
            }
            s.inside = true;
          } else if (s.inside && !exitNow) {
            s.inside = false;
          }
        }
        return s;
      });

      if (entryFired[0]) {
        RescueEvent event = eventRepository.save(new RescueEvent(deviceId, "GEOFENCE_ENTER", "GEOFENCE", "HIGH",
            "进入危险围栏：" + fence.getName(), latitude, longitude, now));
        timelineService.recordCreated(event, "SYSTEM:GEOFENCE", "设备进入危险围栏");
      }
    }
  }

  /** 射线法：点(lat,lng)是否在多边形(pts=[lng,lat]数组)内。O(n)，支持凹多边形。 */
  public static boolean insidePolygon(double lat, double lng, List<double[]> pts) {
    if (pts == null || pts.size() < 3) return false;
    int n = pts.size();
    boolean inside = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
      double li = pts.get(i)[1], lj = pts.get(j)[1];
      if ((li > lat) != (lj > lat)) {
        double x = (pts.get(j)[0] - pts.get(i)[0]) * (lat - li) / (lj - li) + pts.get(i)[0];
        if (lng < x) inside = !inside;
      }
    }
    return inside;
  }

  private static double squaredMeters(Geofence f, double lat, double lon) {
    double lonFactor = METERS_PER_DEG_LAT * Math.cos(Math.toRadians(f.getLatitude()));
    double dLat = (lat - f.getLatitude()) * METERS_PER_DEG_LAT;
    double dLon = (lon - f.getLongitude()) * lonFactor;
    return dLat * dLat + dLon * dLon;
  }

  private static final class GeofenceEntryState {
    boolean initialized = false;
    boolean inside = false;
    OffsetDateTime lastEntryAt = null;
    int outsideStreak = 0;
  }
}
