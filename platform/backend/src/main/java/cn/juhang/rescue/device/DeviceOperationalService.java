package cn.juhang.rescue.device;

import cn.juhang.rescue.dispatch.DispatchTask;
import cn.juhang.rescue.dispatch.DispatchTaskService;
import cn.juhang.rescue.sheb.Sheb;
import cn.juhang.rescue.sheb.ShebService;
import cn.juhang.rescue.telemetry.DeviceSnapshot;
import cn.juhang.rescue.telemetry.TelemetryService;
import cn.juhang.rescue.wearable.WearableBinding;
import cn.juhang.rescue.wearable.WearableBindingService;
import java.time.OffsetDateTime;
import java.util.*;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class DeviceOperationalService {
    private static final long FRESH_SECONDS = 60;
    private final TelemetryService telemetryService;
    private final DevicePresenceService presenceService;
    private final ShebService shebService;
    private final WearableBindingService bindingService;
    private final DispatchTaskService dispatchService;
    public DeviceOperationalService(TelemetryService telemetryService, DevicePresenceService presenceService,
                                    ShebService shebService, WearableBindingService bindingService,
                                    DispatchTaskService dispatchService) {
        this.telemetryService = telemetryService; this.presenceService = presenceService;
        this.shebService = shebService; this.bindingService = bindingService; this.dispatchService = dispatchService;
    }

    @Transactional(readOnly = true)
    public List<DeviceOperationalSummary> list() {
        Map<String, DeviceSnapshot> telemetry = new HashMap<>();
        telemetryService.latest().forEach(item -> telemetry.put(item.deviceId(), item));
        Map<String, DevicePresence> presence = new HashMap<>();
        presenceService.all().forEach(item -> presence.put(item.getDeviceId(), item));
        Map<String, Sheb> checks = new HashMap<>();
        shebService.recent().forEach(item -> checks.merge(item.getDeviceId(), item,
                (current, candidate) -> candidate.getRecordTime().isAfter(current.getRecordTime()) ? candidate : current));
        Map<String, WearableBinding> bindings = new HashMap<>();
        for (WearableBinding binding : bindingService.all()) {
            bindings.put(binding.getHelmetId(), binding); bindings.put(binding.getWristbandId(), binding);
        }
        Map<String, List<DeviceOperationalTask>> tasks = new HashMap<>();
        dispatchService.list().stream().filter(task -> task.getAssignedDeviceId() != null)
                .filter(task -> List.of("PENDING", "IN_PROGRESS").contains(task.getStatus()))
                .forEach(task -> tasks.computeIfAbsent(task.getAssignedDeviceId(), ignored -> new ArrayList<>()).add(toTask(task)));
        Set<String> ids = new TreeSet<>(); ids.addAll(telemetry.keySet()); ids.addAll(presence.keySet()); ids.addAll(bindings.keySet()); ids.addAll(tasks.keySet());
        OffsetDateTime now = OffsetDateTime.now();
        return ids.stream().map(id -> toSummary(id, telemetry.get(id), presence.get(id), checks.get(id), bindings.get(id), tasks.getOrDefault(id, List.of()), now)).toList();
    }

    private DeviceOperationalSummary toSummary(String id, DeviceSnapshot telemetry, DevicePresence presence, Sheb check,
                                                WearableBinding binding, List<DeviceOperationalTask> tasks, OffsetDateTime now) {
        OffsetDateTime telemetryAt = telemetry == null ? null : telemetry.timestamp();
        long telemetryAge = telemetryAt == null ? -1 : Math.max(0, java.time.Duration.between(telemetryAt, now).toSeconds());
        String connectivity = presence != null && "ONLINE".equals(presence.getStatus()) ? "ONLINE" : "OFFLINE";
        String freshness = telemetryAt == null ? "NO_TELEMETRY" : telemetryAge <= FRESH_SECONDS ? "FRESH" : "STALE";
        Map<String, String> modules = moduleStates(check);
        String health = moduleHealth(modules);
        WearableBinding ownBinding = binding == null ? null : binding;
        String boundDevice = ownBinding == null ? null : ownBinding.getHelmetId().equals(id) ? ownBinding.getWristbandId() : ownBinding.getHelmetId();
        return new DeviceOperationalSummary(id, typeFor(id, presence), connectivity, freshness,
                presence == null ? null : presence.getLastSeenAt(), telemetryAt, telemetryAge,
                telemetry == null ? null : telemetry.latitude(), telemetry == null ? null : telemetry.longitude(),
                telemetry == null ? null : telemetry.heading(), telemetry == null ? null : telemetry.heartRate(), telemetry == null ? null : telemetry.spo2(),
                telemetry == null ? null : telemetry.temperature(), telemetry == null ? null : telemetry.humidity(),
                telemetry == null ? null : telemetry.battery(), powerStatus(telemetry == null ? null : telemetry.battery()), health,
                check == null ? null : check.getRecordTime(), modules, ownBinding == null ? null : ownBinding.getWearerAccount(), boundDevice, List.copyOf(tasks));
    }
    private DeviceOperationalTask toTask(DispatchTask task) { return new DeviceOperationalTask(task.getId(), task.getTitle(), task.getStatus(), task.getDeliveryStatus(), task.getPriority()); }
    private Map<String, String> moduleStates(Sheb check) {
        if (check == null) return Map.of();
        Map<String, String> result = new LinkedHashMap<>();
        result.put("tempHumiditySensor", check.getTempHumiditySensor()); result.put("heartRateSpo2Sensor", check.getHeartRateSpo2Sensor());
        result.put("batteryModule", check.getBatteryModule()); result.put("gps", check.getGps()); result.put("compass", check.getCompass());
        result.put("camera", check.getCamera()); result.put("gyroscope", check.getGyroscope()); result.put("lightSensor", check.getLightSensor()); result.put("warningLight", check.getWarningLight());
        result.entrySet().removeIf(entry -> entry.getValue() == null || entry.getValue().isBlank()); return Map.copyOf(result);
    }
    private String moduleHealth(Map<String, String> modules) {
        if (modules.isEmpty()) return "UNKNOWN";
        return modules.values().stream().anyMatch(value -> List.of("FAIL", "异常", "0", "FALSE", "OFF").contains(value.trim().toUpperCase())) ? "FAULT" : "HEALTHY";
    }
    private String powerStatus(Integer battery) {
        if (battery == null) return "NO_BATTERY_DATA";
        return battery <= 20 ? "LOW_BATTERY" : "NORMAL";
    }
    private String typeFor(String id, DevicePresence presence) {
        if (presence != null && presence.getDeviceType() != null && !presence.getDeviceType().isBlank()) return presence.getDeviceType();
        String lower = id.toLowerCase(); return lower.startsWith("vest") || lower.startsWith("clothes") ? "VEST" : "HELMET";
    }
}
