package cn.juhang.rescue.ai;

import cn.juhang.rescue.camera.CameraSnapshot;
import cn.juhang.rescue.camera.CameraSnapshotRepository;
import cn.juhang.rescue.camera.CameraStorageProperties;
import cn.juhang.rescue.device.DevicePresence;
import cn.juhang.rescue.device.DevicePresenceRepository;
import cn.juhang.rescue.events.RescueEvent;
import cn.juhang.rescue.events.RescueEventStatus;
import cn.juhang.rescue.events.RescueEventRepository;
import cn.juhang.rescue.livekit.HyMeeting;
import cn.juhang.rescue.livekit.HyMeetingRepository;
import cn.juhang.rescue.mission.MissionContext;
import cn.juhang.rescue.mission.MissionContextService;
import cn.juhang.rescue.telemetry.DeviceSnapshot;
import cn.juhang.rescue.telemetry.TelemetryService;
import cn.juhang.rescue.voice.DashScopeClient;
import com.fasterxml.jackson.core.type.TypeReference;
import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.OffsetDateTime;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Collection;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import org.springframework.http.HttpStatus;
import org.springframework.stereotype.Service;
import org.springframework.web.server.ResponseStatusException;

@Service
public class AiService {
    private static final String DISCLAIMER = "AI建议仅供指挥参考，最终处置以现场指挥为准。";
    private final DashScopeClient dash;
    private final AiProperties properties;
    private final TelemetryService telemetryService;
    private final DevicePresenceRepository presenceRepository;
    private final RescueEventRepository eventRepository;
    private final CameraSnapshotRepository snapshotRepository;
    private final CameraStorageProperties storageProperties;
    private final MissionContextService missionContextService;
    private final AiRecordService recordService;
    private final HyMeetingRepository meetingRepository;
    private final ObjectMapper mapper = new ObjectMapper();
    private final Map<String, List<Long>> rateBuckets = new ConcurrentHashMap<>();

    public AiService(DashScopeClient dash, AiProperties properties,
                     TelemetryService telemetryService, DevicePresenceRepository presenceRepository,
                     RescueEventRepository eventRepository, CameraSnapshotRepository snapshotRepository,
                     MissionContextService missionContextService, CameraStorageProperties storageProperties,
                     AiRecordService recordService, HyMeetingRepository meetingRepository) {
        this.dash = dash; this.properties = properties;
        this.telemetryService = telemetryService; this.presenceRepository = presenceRepository;
        this.eventRepository = eventRepository; this.snapshotRepository = snapshotRepository;
        this.missionContextService = missionContextService; this.storageProperties = storageProperties;
        this.recordService = recordService; this.meetingRepository = meetingRepository;
    }

    public Map<String, Object> chat(String question, Map<String, Object> clientContext, String requester, Long conversationId, String owner) throws Exception {
        checkRate(requester);
        AiConversation conversation = recordService.resolve(owner, conversationId, titleFromQuestion(question), "assistant", null);
        List<Map<String, String>> history = recordService.history(owner, conversation.getId(), 12);
        String context = "网页端状态：%s；最近会议：%s".formatted(safeClientContext(clientContext), recentMeetingsContext());
        String system = """
                你是炬航智能救援协同平台的网页数字生命助手。
                用中文回答，语气专业、自然、简洁。回答必须基于给出的脱敏平台上下文，不得声称已经执行了设备控制或调度。
                如果信息不足，要明确说明并给出下一步人工检查动作。救援现场建议必须以现场指挥员判断为准。
                当前平台上下文：%s
                """.formatted(context);
        try {
            String reply = dash.webChat(system, history, clip(question, 280), properties.getTextModel());
            String clipped = clip(reply, 4000);
            recordService.saveChatTurn(conversation, question, clipped, false);
            return Map.of("reply", clipped, "generatedAt", OffsetDateTime.now(), "conversationId", conversation.getId());
        } catch (Exception error) {
            String fallback = "当前云端模型暂不可用。我已记录你的问题，请先根据设备、事件和任务页面的信息进行人工核对。";
            recordService.saveChatTurn(conversation, question, fallback, true);
            return Map.of("reply", fallback, "generatedAt", OffsetDateTime.now(), "conversationId", conversation.getId(), "fallback", true);
        }
    }

    public Map<String, Object> analyze(AiAnalyzeRequest request, String requester, String owner) throws Exception {
        checkRate(requester);
        String kind = request.kind().trim().toUpperCase();
        AiConversation conversation = recordService.resolve(owner, request.conversationId(), kind + "分析", kind, request.subjectId());
        if ("PHOTO".equals(kind)) {
            Map<String, Object> result = analyzePhoto(request, requester);
            result.put("conversationId", conversation.getId());
            recordService.saveAnalysis(conversation, result);
            return result;
        }
        Map<String, Object> context = contextFor(kind, request.subjectId());
        String prompt = """
                你是炬航救援指挥平台的结构化分析引擎。请只根据提供的数据输出严格 JSON，不要 Markdown 代码块。
                JSON字段必须包含：kind、subjectId、generatedAt、summary、riskLevel、evidence、recommendations、disclaimer。
                evidence 是 [{"label":"...","value":"..."}]；recommendations 是 [{"priority":"P0/P1/P2","text":"...","requiresConfirm":false}]。
                不得编造不存在的坐标、设备状态或事件；涉及控制、调度、头灯、拍照时 requiresConfirm 必须为 true。
                分析类型：%s
                用户问题：%s
                脱敏业务数据：%s
                """.formatted(kind, clip(request.question(), 280), mapper.writeValueAsString(context));
        try {
            String raw = dash.webChat("你负责救援业务分析，必须严格返回 JSON。", prompt, properties.getTextModel());
            Map<String, Object> result = normalize(raw, kind, request.subjectId(), context);
            result.put("conversationId", conversation.getId());
            recordService.saveAnalysis(conversation, result);
            return result;
        } catch (Exception error) {
            Map<String, Object> result = fallback(kind, request.subjectId(), context, error.getMessage());
            result.put("conversationId", conversation.getId());
            recordService.saveAnalysis(conversation, result);
            return result;
        }
    }

    private Map<String, Object> analyzePhoto(AiAnalyzeRequest request, String requester) throws Exception {
        CameraSnapshot snapshot = snapshotRepository.findById(parseId(request.subjectId()))
                .orElseThrow(() -> new ResponseStatusException(HttpStatus.NOT_FOUND, "快照不存在"));
        Path root = Path.of(storageProperties.getDirectory()).toAbsolutePath().normalize();
        Path image = root.resolve(snapshot.getMediaPath()).normalize();
        if (!image.startsWith(root) || !Files.exists(image)) throw new ResponseStatusException(HttpStatus.NOT_FOUND, "快照文件不存在");
        byte[] bytes = Files.readAllBytes(image);
        if (bytes.length > properties.getMaxImageBytes()) throw new ResponseStatusException(HttpStatus.PAYLOAD_TOO_LARGE, "图片不能超过 5 MB");
        String mime = snapshot.getContentType() == null ? "image/jpeg" : snapshot.getContentType();
        String prompt = "请分析这张救援现场照片，严格输出 JSON，字段为 kind、subjectId、generatedAt、summary、riskLevel、evidence、recommendations、disclaimer。只描述照片中可见内容；不确定目标要标注‘疑似’，不要编造人员身份或精确位置。";
        try {
            String raw = dash.visionChat(prompt, "camera=" + snapshot.getCameraId() + ", helmet=" + snapshot.getHelmetId(), "data:" + mime + ";base64," + Base64.getEncoder().encodeToString(bytes), properties.getVisionModel());
            Map<String, Object> normalized = normalize(raw, "PHOTO", request.subjectId(), Map.of("cameraId", snapshot.getCameraId(), "capturedAt", snapshot.getCapturedAt()));
            normalized.put("humanReview", true);
            return normalized;
        } catch (Exception error) {
            return fallback("PHOTO", request.subjectId(), Map.of("cameraId", snapshot.getCameraId()), error.getMessage());
        }
    }

    private Map<String, Object> contextFor(String kind, String subjectId) {
        Collection<DeviceSnapshot> latest = telemetryService.latest();
        List<DevicePresence> presence = presenceRepository.findAll();
        List<RescueEvent> recent = eventRepository.findTop200ByOrderByOccurredAtDesc();
        MissionContext mission = missionContextService.get();
        Map<String, Object> context = new LinkedHashMap<>();
        context.put("mission", Map.of("type", nullSafe(mission.missionType()), "scenario", nullSafe(mission.scenario()), "constraints", nullSafe(mission.constraints()), "targets", mission.detectTargets() == null ? List.of() : mission.detectTargets(), "areaFenceId", mission.areaFenceId() == null ? "未关联" : mission.areaFenceId()));
        context.put("devices", latest.stream().map(this::redactDevice).toList());
        context.put("presence", presence.stream().map(this::redactPresence).toList());
        context.put("openEvents", recent.stream().filter(e -> !RescueEventStatus.isTerminal(e.getStatus())).limit(30).map(this::redactEvent).toList());
        context.put("recentMeetings", recentMeetingsForAnalyze());
        context.put("analysisScope", kind);
        if (subjectId != null && !subjectId.isBlank()) {
            context.put("subjectId", subjectId);
            if ("EVENT".equals(kind)) {
                eventRepository.findById(parseId(subjectId)).ifPresent(event -> context.put("subject", redactEvent(event)));
            } else if ("DEVICE".equals(kind) || "TRACK".equals(kind)) {
                latest.stream().filter(device -> subjectId.equals(device.deviceId())).findFirst().ifPresent(device -> context.put("subject", redactDevice(device)));
                presence.stream().filter(item -> subjectId.equals(item.getDeviceId())).findFirst().ifPresent(item -> context.put("subjectPresence", redactPresence(item)));
            }
        }
        return context;
    }

    private Map<String, Object> redactDevice(DeviceSnapshot d) {
        Map<String, Object> m = new LinkedHashMap<>(); m.put("deviceId", d.deviceId()); m.put("reportedAt", d.timestamp());
        m.put("region", region(d.latitude(), d.longitude())); m.put("heading", d.heading()); m.put("heartRate", d.heartRate()); m.put("spo2", d.spo2()); m.put("temperature", d.temperature()); m.put("alerts", d.alerts()); return m;
    }
    private Map<String, Object> redactPresence(DevicePresence p) { return Map.of("deviceId", p.getDeviceId(), "status", p.getStatus(), "lastSeenAt", p.getLastSeenAt()); }
    private Map<String, Object> redactEvent(RescueEvent e) { Map<String, Object> m = new LinkedHashMap<>(); m.put("id", e.getId()); m.put("deviceId", e.getDeviceId()); m.put("type", e.getType()); m.put("severity", e.getSeverity()); m.put("status", e.getStatus()); m.put("summary", e.getSummary()); m.put("occurredAt", e.getOccurredAt()); m.put("region", e.getLatitude() == null ? "未定位" : region(e.getLatitude(), e.getLongitude())); return m; }
    private List<Map<String, Object>> recentMeetingsForAnalyze() {
        try {
            return meetingRepository.findAllByOrderByCreatedAtDesc().stream().limit(10).map(m -> {
                Map<String, Object> map = new LinkedHashMap<>();
                map.put("id", m.getId()); map.put("roomId", nullSafe(m.getRoomId())); map.put("topic", nullSafe(m.getTopic()));
                map.put("host", nullSafe(m.getHost())); map.put("startedAt", m.getStartedAt()); map.put("endedAt", m.getEndedAt());
                map.put("status", m.getStatus() == null ? "未知" : (m.getStatus() == 1 ? "进行中" : "已结束"));
                map.put("participantCount", m.getParticipantCount() == null ? 0 : m.getParticipantCount());
                return map;
            }).toList();
        } catch (Exception ignored) { return List.of(); }
    }
    private String region(double latitude, double longitude) { return String.format("区域（纬度 %.2f，经度 %.2f）", latitude, longitude); }
    private String safeClientContext(Map<String, Object> context) { if (context == null || context.isEmpty()) return "无"; try { return mapper.writeValueAsString(context).replaceAll("(?i)(password|token|ssid|latitude|longitude)\\\"?\\s*[:=]\\s*\\\"?[^,}]+", "$1:已隐藏"); } catch (Exception ignored) { return "已隐藏的网页上下文"; } }

    private String recentMeetingsContext() {
        try {
            List<HyMeeting> meetings = meetingRepository.findAllByOrderByCreatedAtDesc().stream().limit(20).toList();
            if (meetings.isEmpty()) return "无";
            return String.join("；", meetings.stream().map(m -> {
                String start = m.getStartedAt() == null ? "时间未记录" : m.getStartedAt().toString();
                String end = m.getEndedAt() == null ? "" : "，" + m.getEndedAt() + "结束";
                String status = m.getStatus() == null ? "未知" : (m.getStatus() == 1 ? "进行中" : "已结束");
                int count = m.getParticipantCount() == null ? 0 : m.getParticipantCount();
                return "会议编号 %s（房间 %s，主题 %s，主持人 %s，%s开始%s，状态 %s，参与 %d 人）".formatted(
                        m.getId(), nullSafe(m.getRoomId()), nullSafe(m.getTopic()), nullSafe(m.getHost()), start, end, status, count);
            }).toList());
        } catch (Exception ignored) { return "读取失败"; }
    }

    private Map<String, Object> normalize(String raw, String kind, String subjectId, Map<String, Object> context) {
        try {
            String json = raw == null ? "" : raw.trim().replaceFirst("^```(?:json)?\\s*", "").replaceFirst("\\s*```$", "");
            Map<String, Object> value = mapper.readValue(json, new TypeReference<>() {});
            value.putIfAbsent("kind", kind); value.putIfAbsent("subjectId", subjectId); value.putIfAbsent("generatedAt", OffsetDateTime.now()); value.putIfAbsent("disclaimer", DISCLAIMER); return value;
        } catch (Exception ignored) { return fallback(kind, subjectId, context, "模型返回格式异常"); }
    }
    private Map<String, Object> fallback(String kind, String subjectId, Map<String, Object> context, String reason) {
        Map<String, Object> value = new LinkedHashMap<>(); value.put("kind", kind); value.put("subjectId", subjectId); value.put("generatedAt", OffsetDateTime.now()); value.put("summary", "当前无法完成云端分析，请由指挥员人工核对现有数据。"); value.put("riskLevel", "UNKNOWN"); value.put("evidence", List.of(Map.of("label", "分析状态", "value", "备用模式"))); value.put("recommendations", List.of(Map.of("priority", "P1", "text", "检查网络和 DashScope 配置后重试。", "requiresConfirm", false))); value.put("disclaimer", DISCLAIMER); value.put("fallback", true); return value;
    }
    private void checkRate(String requester) { String key = requester == null ? "anonymous" : requester; long now = System.currentTimeMillis(); List<Long> bucket = rateBuckets.computeIfAbsent(key, ignored -> new ArrayList<>()); synchronized (bucket) { bucket.removeIf(t -> now - t > 60_000); if (bucket.size() >= properties.getMaxRequestsPerMinute()) throw new ResponseStatusException(HttpStatus.TOO_MANY_REQUESTS, "AI请求过于频繁，请稍后再试"); bucket.add(now); } }
    private long parseId(String value) { try { return Long.parseLong(value); } catch (Exception e) { throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "subjectId 无效"); } }
    private String nullSafe(String value) { return value == null || value.isBlank() ? "无" : value; }
    private String clip(String value, int max) { if (value == null) return ""; return value.length() > max ? value.substring(0, max) : value; }
    private String titleFromQuestion(String question) {
        String title = question == null ? "新对话" : question.trim();
        return title.isBlank() ? "新对话" : clip(title, 36);
    }
}
