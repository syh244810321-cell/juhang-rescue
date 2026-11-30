package cn.juhang.rescue.telemetry;

import cn.juhang.rescue.device.DevicePresenceService;
import cn.juhang.rescue.geofence.GeofenceEntryService;
import cn.juhang.rescue.geofence.GeofenceService;
import cn.juhang.rescue.sheb.ShebService;
import java.time.OffsetDateTime;
import java.util.*;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class TelemetryService {
  private final TelemetryRepository telemetryRepository;
  private final GeofenceService geofenceService;
  private final GeofenceEntryService geofenceEntryService;
  private final DevicePresenceService presenceService;
  private final ShebService shebService;

  public TelemetryService(TelemetryRepository telemetryRepository, GeofenceService geofenceService,
                          GeofenceEntryService geofenceEntryService, DevicePresenceService presenceService,
                          ShebService shebService) {
    this.telemetryRepository = telemetryRepository;
    this.geofenceService = geofenceService;
    this.geofenceEntryService = geofenceEntryService;
    this.presenceService = presenceService;
    this.shebService = shebService;
  }

  @Transactional
  public DeviceSnapshot accept(TelemetryRequest r) {
    r = withStoragePrecision(r);
    Optional<TelemetryRecord> latestStored = telemetryRepository.findFirstByDeviceIdOrderByReportedAtDesc(r.deviceId());
    // MQTT QoS 1 permits redelivery. A device timestamp is the stable packet key
    // available in the current firmware protocol, so an exact duplicate must not
    // create a second history point or replay geofence/self-check side effects.
    if (telemetryRepository.existsByDeviceIdAndReportedAt(r.deviceId(), r.timestamp())) {
      presenceService.touch(r.deviceId());
      if (latestStored.isPresent() && latestStored.get().getReportedAt().isEqual(r.timestamp())) return toSnapshot(latestStored.get());
      return new DeviceSnapshot(r.deviceId(), r.timestamp(), r.latitude(), r.longitude(), r.heading(), r.heartRate(), r.spo2(), r.temperature(), r.humidity(), r.battery(), List.of());
    }
    // Backfilled packets are valuable for history, but must never roll current
    // device health/location backward or create a new geofence transition.
    boolean isCurrentOrFirst = latestStored.isEmpty() || r.timestamp().isAfter(latestStored.get().getReportedAt());
    // 有效 GPS 判定：有非零经纬度才算定位到。无定位（lat=lng=0）时不再抛异常拒绝，
    // 而是仍然记为在线（与固件"设备稳定出现在网页列表"设计一致，上线不依赖 GPS），
    // 仅跳过地理围栏评估，避免 0,0 产生虚假围栏事件。
    boolean usable = hasUsablePosition(r.latitude(), r.longitude());
    List<String> alerts = usable ? alerts(r.heartRate(), r.spo2(), r.latitude(), r.longitude()) : List.of();
    DeviceSnapshot s = new DeviceSnapshot(r.deviceId(), r.timestamp(), r.latitude(), r.longitude(), r.heading(), r.heartRate(), r.spo2(), r.temperature(), r.humidity(), r.battery(), List.copyOf(alerts));
    telemetryRepository.save(new TelemetryRecord(r));
    // First-entry detection for DANGER geofences creates at most one event per
    // OUTSIDE->INSIDE transition (never one per telemetry)。仅在有效定位时评估。
    if (isCurrentOrFirst && usable) {
      geofenceEntryService.onTelemetry(r.deviceId(), r.latitude(), r.longitude());
    }
    // 设备通过 HTTP 遥测上报即视为在线（不依赖 MQTT），与固件"设备稳定出现在网页列表"设计一致。
    presenceService.touch(r.deviceId());
    // 路径 3：设备保持在线期间，每次遥测都把当前已有效的模块（温湿度/心率血氧/电量/GPS/警示灯）
    // 升级为 OK。解决开机那一刻模块尚未就绪导致 sheb 永久显示 FAIL 的问题（只升级不降级）。
    if (isCurrentOrFirst) shebService.updateDerivedFromTelemetry(r.deviceId(), r);
    return s;
  }

  @Transactional(readOnly = true)
  public Collection<DeviceSnapshot> latest() {
    Map<String, TelemetryRecord> latestByDevice = new HashMap<>();
    // 设备卡片需要显示最新遥测，即使 GPS=0 也不应被过滤；地图/轨迹另有过滤。
    telemetryRepository.findAll().forEach(record -> latestByDevice.merge(record.getDeviceId(), record,
        (current, candidate) -> candidate.getReportedAt().isAfter(current.getReportedAt()) ? candidate : current));
    return latestByDevice.values().stream().map(this::toSnapshot).toList();
  }

  @Transactional(readOnly = true)
  public List<TelemetryTrackPoint> track(String deviceId, int hours) {
    int safeHours = Math.max(1, Math.min(hours, 168));
    return telemetryRepository.findTop2000ByDeviceIdAndReportedAtAfterOrderByReportedAtAsc(deviceId, OffsetDateTime.now().minusHours(safeHours))
        .stream().filter(this::hasUsablePosition)
        .map(r -> new TelemetryTrackPoint(r.getDeviceId(), r.getReportedAt(), r.getLatitude(), r.getLongitude(), r.getHeading())).toList();
  }

  @Transactional(readOnly = true)
  public List<TelemetrySensorPoint> sensorHistory(String deviceId, int hours) {
    List<TelemetryRecord> records;
    if (hours <= 0) {
      // hours<=0：读取数据库里该设备的全部历史记录（不限时间窗），用于设备离线时回退展示
      records = telemetryRepository.findTop5000ByDeviceIdOrderByReportedAtAsc(deviceId);
    } else {
      int safeHours = Math.max(1, Math.min(hours, 8760));
      records = telemetryRepository.findTop2000ByDeviceIdAndReportedAtAfterOrderByReportedAtAsc(
          deviceId, OffsetDateTime.now().minusHours(safeHours));
    }
    return records.stream()
        .map(r -> new TelemetrySensorPoint(r.getDeviceId(), r.getReportedAt(), r.getHeartRate(), r.getSpo2(),
            r.getTemperature(), r.getHumidity(), r.getHeading(), null, null, null))
        .toList();
  }

  private DeviceSnapshot toSnapshot(TelemetryRecord r) {
    return new DeviceSnapshot(r.getDeviceId(), r.getReportedAt(), r.getLatitude(), r.getLongitude(), r.getHeading(), r.getHeartRate(), r.getSpo2(), r.getTemperature(), r.getHumidity(), r.getBattery(), List.copyOf(alerts(r.getHeartRate(), r.getSpo2(), r.getLatitude(), r.getLongitude())));
  }

  // Defensive filter for historical telemetry written by old firmware during
  // GNSS lock loss. The project operates in China, so 0,0 is not a legitimate
  // rescue position and must never reach maps, tracks, or geofences.
  private boolean hasUsablePosition(TelemetryRecord record) {
    return hasUsablePosition(record.getLatitude(), record.getLongitude());
  }

  private boolean hasUsablePosition(double latitude, double longitude) {
    return latitude != 0.0 || longitude != 0.0;
  }

  private List<String> alerts(Integer heartRate, Integer spo2, double latitude, double longitude) {
    List<String> alerts = new ArrayList<>();
    if (heartRate != null && (heartRate < 50 || heartRate > 130)) alerts.add("心率异常");
    if (spo2 != null && spo2 < 92) alerts.add("血氧偏低");
    alerts.addAll(geofenceService.warnings(latitude, longitude));
    return alerts;
  }

  private TelemetryRequest withStoragePrecision(TelemetryRequest request) {
    // JPA dialects used by this project persist OffsetDateTime at microsecond
    // precision. Normalize before both the duplicate lookup and the insert so
    // QoS redelivery sees the same stable key on H2 and MySQL.
    OffsetDateTime timestamp = request.timestamp();
    OffsetDateTime normalized = timestamp.withNano((timestamp.getNano() / 1_000) * 1_000);
    return normalized.equals(timestamp) ? request : new TelemetryRequest(request.deviceId(), normalized,
        request.latitude(), request.longitude(), request.heading(), request.heartRate(), request.spo2(),
        request.temperature(), request.humidity(), request.lightOn(), request.battery());
  }
}
