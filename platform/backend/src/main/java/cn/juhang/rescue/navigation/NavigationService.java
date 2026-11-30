package cn.juhang.rescue.navigation;

import cn.juhang.rescue.userdata.Mission;
import cn.juhang.rescue.userdata.MissionRepository;
import cn.juhang.rescue.control.CommandAckRequest;
import cn.juhang.rescue.device.DevicePresenceRepository;
import cn.juhang.rescue.mqtt.MqttBridge;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.time.LocalDateTime;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
import org.springframework.http.HttpStatus;
import org.springframework.web.server.ResponseStatusException;

/** Durable requests in jy. ACTIVE means a saved destination, never a receipt. */
@Service
public class NavigationService {
    private final MissionRepository repository;
    private final ObjectProvider<MqttBridge> bridges;
    private final DevicePresenceRepository presence;
    private final ObjectMapper mapper;
    public NavigationService(MissionRepository repository, ObjectProvider<MqttBridge> bridges,
            DevicePresenceRepository presence, ObjectMapper mapper) {
        this.repository = repository; this.bridges = bridges; this.presence = presence; this.mapper = mapper;
    }
    @Transactional
    public Mission setTarget(String deviceId, NavigationRequest request) {
        validateDevice(deviceId);
        Long previousIssued = current(deviceId).map(Mission::getNavigationIssuedAt).orElse(null);
        closeActive(deviceId);
        Mission mission = new Mission(deviceId, request.name() +
                (request.address() == null || request.address().isBlank() ? "" : " " + request.address()),
                request.longitude(), request.latitude());
        mission.issuedAfter(previousIssued);
        return repository.save(mission);
    }
    @Transactional(readOnly = true)
    public Optional<Mission> getTarget(String deviceId) {
        return repository.findByDeviceNameAndStatus(deviceId, "ACTIVE").stream().findFirst();
    }
    @Transactional(readOnly = true)
    public Optional<Mission> current(String deviceId) { return repository.findTopByDeviceNameOrderByIdDesc(deviceId); }
    @Transactional
    public Mission cancel(String deviceId) {
        validateDevice(deviceId);
        Mission previous = current(deviceId).orElseThrow(() -> new ResponseStatusException(HttpStatus.NOT_FOUND, "无目的地可取消"));
        closeActive(deviceId);
        Mission cancel = new Mission(deviceId, previous.getTargetAddress(), previous.getLongitude(), previous.getLatitude());
        cancel.asCancellation();
        cancel.issuedAfter(previous.getNavigationIssuedAt());
        return repository.save(cancel);
    }
    private void closeActive(String deviceId) {
        repository.findByDeviceNameAndStatus(deviceId, "ACTIVE").forEach(mission -> {
            mission.setStatus("CANCELLED"); mission.setEndTime(LocalDateTime.now()); repository.save(mission);
        });
    }
    @Transactional
    public Mission cancelExpected(String deviceId, String requestId) {
        Mission previous = current(deviceId).orElseThrow(() -> new ResponseStatusException(HttpStatus.NOT_FOUND, "目标不存在"));
        if (requestId == null || !requestId.equals(previous.getNavigationRequestId()))
            throw new ResponseStatusException(HttpStatus.CONFLICT, "目标已更换，请刷新后再取消");
        return cancel(deviceId);
    }
    @Transactional
    public void cancelLinked(String deviceId, String requestId) {
        // Historical/unlinked tasks must not cancel a newer destination on the same device.
        if (requestId != null && current(deviceId).map(m -> requestId.equals(m.getNavigationRequestId())).orElse(false))
            cancelExpected(deviceId, requestId);
    }
    /** No outer transaction: commit SENT before publishing, so a quick ACK cannot be overwritten. */
    public synchronized Mission sendCurrent(String deviceId, String expectedId) {
        Mission mission = current(deviceId).orElseThrow(() -> new ResponseStatusException(HttpStatus.NOT_FOUND, "目标不存在"));
        if (mission.getNavigationRequestId() == null || !mission.getNavigationRequestId().equals(expectedId))
            throw new ResponseStatusException(HttpStatus.CONFLICT, "目标已更换，请刷新，不可重发旧请求");
        if ("ACKED".equals(mission.getDeliveryStatus())) return mission;
        MqttBridge bridge = bridges.getIfAvailable();
        if (bridge == null || !bridge.isRunning()) {
            mission.markDelivery("PENDING", "MQTT 未连接，尚未发送"); return repository.save(mission);
        }
        if (!presence.findById(deviceId).map(p -> "ONLINE".equals(p.getStatus())).orElse(false)) {
            mission.markDelivery("QUEUED", "设备离线或未上报，等待上线"); return repository.save(mission);
        }
        mission.markDelivery("SENT", null); repository.save(mission);
        try { bridge.publish(topic(deviceId), mapper.valueToTree(payload(mission)).toString()); }
        catch (RuntimeException error) {
            // A synchronous test/fast receipt can already have changed this request.
            Mission latest = repository.findByNavigationRequestId(expectedId).orElse(mission);
            if (!"ACKED".equals(latest.getDeliveryStatus())) {
                latest.markDelivery("FAILED", "MQTT 下发失败，可重试"); repository.save(latest);
            }
            return latest;
        }
        return mission;
    }
    public synchronized void acknowledge(String deviceId, CommandAckRequest ack) {
        if (ack == null || ack.command() == null || !List.of("NAVIGATE", "NAV_CANCEL").contains(ack.command())) return;
        repository.findByNavigationRequestId(ack.requestId()).filter(m -> deviceId.equals(m.getDeviceName())
                && ack.command().equals(m.getNavigationCommand())
                && current(deviceId).map(c -> ack.requestId().equals(c.getNavigationRequestId())).orElse(false)
                && List.of("SENT", "TIMEOUT").contains(m.getDeliveryStatus())).ifPresent(mission -> {
            mission.markDelivery("SUCCESS".equals(ack.status()) ? "ACKED" : "FAILED", ack.error());
            repository.save(mission);
        });
    }
    @Scheduled(fixedDelay = 5000)
    public synchronized void updateDelivery() {
        repository.findByDeliveryStatus("SENT").stream()
            .filter(m -> m.getNavigationSentAt() != null && m.getNavigationSentAt().isBefore(LocalDateTime.now().minusSeconds(15)))
            .forEach(m -> { m.markDelivery("TIMEOUT", "设备回执超时，可重试"); repository.save(m); });
        for (String state : List.of("QUEUED", "PENDING")) repository.findByDeliveryStatus(state).stream()
            .filter(m -> m.getNavigationRequestId() != null && current(m.getDeviceName())
                    .map(c -> m.getNavigationRequestId().equals(c.getNavigationRequestId())).orElse(false))
            .forEach(m -> sendCurrent(m.getDeviceName(), m.getNavigationRequestId()));
    }
    public synchronized void reconcileAfterRestart(String deviceId) {
        current(deviceId).filter(m -> m.getNavigationRequestId() != null).ifPresent(m -> {
            if ("ACKED".equals(m.getDeliveryStatus())) { m.markDelivery("PENDING", "设备重连后等待目标核对"); repository.save(m); }
        });
    }
    public static Map<String,Object> payload(Mission mission) {
        Map<String,Object> body = new java.util.LinkedHashMap<>();
        body.put("requestId", mission.getNavigationRequestId()); body.put("command", mission.getNavigationCommand());
        body.put("name", mission.getTargetAddress()); body.put("latitude", mission.getLatitude()); body.put("longitude", mission.getLongitude());
        body.put("coordinateSystem", "GCJ-02"); body.put("issuedAt", mission.getNavigationIssuedAt()); body.put("protocolVersion", 1);
        return body;
    }
    public static Map<String,Object> describe(Mission mission) {
        Map<String,Object> body = payload(mission);
        body.put("deviceId", mission.getDeviceName()); body.put("status", mission.getStatus());
        body.put("deliveryStatus", mission.getDeliveryStatus()); body.put("error", mission.getNavigationError());
        body.put("sentAt", mission.getNavigationSentAt()); body.put("ackedAt", mission.getNavigationAckedAt());
        return body;
    }
    private static String topic(String id) { return "rescue/" + (id.startsWith("vest") || id.startsWith("clothes") ? "vest" : "helmet") + "/" + id + "/command"; }
    private static void validateDevice(String id) {
        if (id == null || !id.matches("[A-Za-z0-9_.-]{1,64}")) throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "设备编号无效");
    }
}
