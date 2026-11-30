package cn.juhang.rescue.events;

import cn.juhang.rescue.mission.MissionContextService;
import cn.juhang.rescue.telemetry.DeviceSnapshot;
import cn.juhang.rescue.telemetry.TelemetryService;
import java.time.OffsetDateTime;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.UUID;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

/**
 * 摄像头 AI 识别到目标 → 生成"疑似受困"事件卡。
 * 位置复用 helmetId 对应头盔的最新遥测坐标（camera_01 与主头盔同装，位置一致）。
 * 幂等：eventId 已存在时静默跳过，防固件重连/重复上报刷屏。
 * 目标过滤：任务里的 detectTargets 决定哪些类别会建事件（空=不识别，未设=全识别）。
 */
@Service
public class VisionEventService {
    private final RescueEventRepository rescueEventRepository;
    private final TelemetryService telemetryService;
    private final MissionContextService missionContextService;
    private final EventTimelineService timelineService;
    private final EventEvidenceService evidenceService;

    public VisionEventService(RescueEventRepository rescueEventRepository, TelemetryService telemetryService,
                              MissionContextService missionContextService, EventTimelineService timelineService,
                              EventEvidenceService evidenceService) {
        this.rescueEventRepository = rescueEventRepository;
        this.telemetryService = telemetryService;
        this.missionContextService = missionContextService;
        this.timelineService = timelineService;
        this.evidenceService = evidenceService;
    }

    @Transactional
    public RescueEvent record(VisionEventRequest request) {
        if (rescueEventRepository.existsByExternalEventId(request.eventId())) return null;
        // 任务目标过滤：null=默认全识别；空列表=不识别；否则只识别列表内类别
        List<String> targets = missionContextService.get().detectTargets();
        if (targets == null) targets = List.of("person", "cat", "dog");
        if (targets.isEmpty() || !targets.contains(request.detectedClass())) return null;
        if (request.confidence() < eventThreshold(request.detectedClass())) return null;
        Double latitude = null;
        Double longitude = null;
        for (DeviceSnapshot snapshot : telemetryService.latest()) {
            if (snapshot.deviceId().equals(request.helmetId())) {
                latitude = snapshot.latitude();
                longitude = snapshot.longitude();
                break;
            }
        }
        // 与外部 eventId 去重不同：这里仅抑制同一佩戴设备在 90 秒、100 米内的同类别有效候选，
        // 且必须已有待复核/确认/修正证据；无定位或已判误报的识别不会被静默合并。
        if (evidenceService.hasNearbyActiveVisionEvidence(request.helmetId(), request.detectedClass(), request.timestamp(), latitude, longitude)) return null;
        int percent = (int) Math.round(request.confidence() * 100);
        // 类别化文案与严重度：person=疑似受困(高危)，cat/dog=发现动物(一般)
        String summary;
        String severity;
        if ("person".equals(request.detectedClass())) {
            summary = "疑似受困人员（" + percent + "%）";
            severity = "HIGH";
        } else {
            String animal = "cat".equals(request.detectedClass()) ? "猫" : "狗";
            summary = "发现" + animal + "（" + percent + "%）";
            severity = "NORMAL";
        }
        if (request.snapshotId() != null && !request.snapshotId().isBlank()) {
            summary += " 快照:" + request.snapshotId();
        }
        RescueEvent event = rescueEventRepository.save(RescueEvent.vision(
                request.eventId(), request.helmetId(), severity,
                summary, latitude, longitude, request.timestamp()));
        timelineService.recordCreated(event, "CAMERA_AI:" + request.helmetId(), "摄像头 AI 识别建卡");
        evidenceService.recordVision(event.getId(), request, latitude, longitude);
        return event;
    }

    /**
     * 批量消息仍逐条套用相同的阈值、任务目标和空间时间去重规则；
     * 每个目标生成稳定派生 ID，使同一批消息的 MQTT 重传保持幂等。
     */
    @Transactional
    public List<RescueEvent> recordBatch(VisionBatchEventRequest batch) {
        return java.util.stream.IntStream.range(0, batch.detections().size())
                .mapToObj(index -> {
                    VisionDetectionRequest detection = batch.detections().get(index);
                    String derivedId = UUID.nameUUIDFromBytes((batch.eventId() + "\n" + index + "\n" + detection.detectedClass())
                            .getBytes(StandardCharsets.UTF_8)).toString();
                    return record(new VisionEventRequest(batch.deviceId(), batch.helmetId(), detection.detectedClass(),
                            detection.confidence(), derivedId, batch.timestamp(), batch.snapshotId(),
                            batch.modelVersion(), detection.boxesJson(), batch.eventId()));
                }).filter(java.util.Objects::nonNull).toList();
    }

    private double eventThreshold(String detectedClass) {
        return "person".equals(detectedClass) ? 0.65 : 0.75;
    }
}
