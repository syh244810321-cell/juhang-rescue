package cn.juhang.rescue.events;

import cn.juhang.rescue.audit.AuditLogService;
import cn.juhang.rescue.camera.CameraSnapshot;
import cn.juhang.rescue.camera.CameraSnapshotRepository;
import java.time.OffsetDateTime;
import java.nio.charset.StandardCharsets;
import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class EventEvidenceService {
    private final EventEvidenceRepository evidenceRepository;
    private final RescueEventRepository eventRepository;
    private final EventTimelineService timelineService;
    private final CameraSnapshotRepository cameraSnapshotRepository;
    private final AuditLogService auditLogService;
    public EventEvidenceService(EventEvidenceRepository evidenceRepository, RescueEventRepository eventRepository,
                                EventTimelineService timelineService, CameraSnapshotRepository cameraSnapshotRepository,
                                AuditLogService auditLogService) {
        this.evidenceRepository = evidenceRepository; this.eventRepository = eventRepository;
        this.timelineService = timelineService; this.cameraSnapshotRepository = cameraSnapshotRepository;
        this.auditLogService = auditLogService;
    }
    @Transactional
    public EventEvidence recordVision(Long eventId, VisionEventRequest request, Double latitude, Double longitude) {
        CameraSnapshot snapshot = findSnapshot(request);
        return evidenceRepository.save(new EventEvidence(eventId, request.snapshotId(),
                snapshot == null ? null : snapshot.getId(), snapshot == null ? null : snapshot.getImageUrl(),
                request.helmetId(), latitude, longitude, "CAMERA_AI", request.detectedClass(), request.confidence(), request.modelVersion(),
                request.boxesJson(), request.timestamp()));
    }
    @Transactional(readOnly = true)
    public boolean hasNearbyActiveVisionEvidence(String deviceId, String detectedClass, OffsetDateTime capturedAt,
                                                 Double latitude, Double longitude) {
        if (latitude == null || longitude == null || capturedAt == null) return false;
        List<EventEvidenceReviewStatus> active = List.of(EventEvidenceReviewStatus.PENDING,
                EventEvidenceReviewStatus.CONFIRMED, EventEvidenceReviewStatus.CORRECTED);
        return evidenceRepository.findByDeviceIdAndDetectedClassAndReviewStatusInAndCapturedAtAfterOrderByCapturedAtDesc(
                        deviceId, detectedClass, active, capturedAt.minusSeconds(90))
                .stream().anyMatch(item -> isWithinMeters(latitude, longitude, item.getLatitude(), item.getLongitude(), 100));
    }
    @Transactional(readOnly = true)
    public List<EventEvidence> list(Long eventId) {
        requireEvent(eventId); return evidenceRepository.findByEventIdOrderByCapturedAtAsc(eventId);
    }
    @Transactional
    public EventEvidence review(Long eventId, Long evidenceId, EventEvidenceReviewRequest request, String actor) {
        requireEvent(eventId);
        EventEvidence evidence = evidenceRepository.findById(evidenceId).orElseThrow(SosEventService.EventNotFoundException::new);
        if (!eventId.equals(evidence.getEventId())) throw new SosEventService.EventNotFoundException();
        evidence.review(request.status(), request.reviewedClass(), request.note(), actor);
        EventEvidence saved = evidenceRepository.save(evidence);
        timelineService.recordAction(eventId, "EVIDENCE_REVIEWED", actor, "证据复核：" + request.status().name());
        auditLogService.record(actor, "EVIDENCE_REVIEWED", "EVIDENCE", String.valueOf(evidenceId), "SUCCESS",
                "事件 #" + eventId + " 证据复核：" + request.status().name());
        return saved;
    }
    @Transactional(readOnly = true)
    public byte[] exportReviewedCsv(Long eventId) {
        List<EventEvidence> reviewed = list(eventId).stream()
                .filter(item -> item.getReviewStatus() != EventEvidenceReviewStatus.PENDING)
                .toList();
        StringBuilder csv = new StringBuilder("\uFEFFevent_id,evidence_id,device_id,captured_at,snapshot_ref,snapshot_url,detected_class,confidence,model_version,boxes_json,review_status,reviewed_class,review_note,reviewed_by,reviewed_at\n");
        for (EventEvidence item : reviewed) {
            csv.append(row(item.getEventId(), item.getId(), item.getDeviceId(), item.getCapturedAt(), item.getSnapshotRef(), item.getSnapshotUrl(),
                    item.getDetectedClass(), item.getConfidence(), item.getModelVersion(), item.getBoxesJson(), item.getReviewStatus(),
                    item.getReviewedClass(), item.getReviewNote(), item.getReviewedBy(), item.getReviewedAt()));
        }
        return csv.toString().getBytes(StandardCharsets.UTF_8);
    }
    private void requireEvent(Long eventId) { if (!eventRepository.existsById(eventId)) throw new SosEventService.EventNotFoundException(); }
    private CameraSnapshot findSnapshot(VisionEventRequest request) {
        Long localSnapshotId = parseLong(request.snapshotId());
        if (localSnapshotId != null) {
            CameraSnapshot byId = cameraSnapshotRepository.findById(localSnapshotId).orElse(null);
            if (byId != null) return byId;
        }
        String snapshotEventId = request.snapshotEventId() == null || request.snapshotEventId().isBlank()
                ? request.eventId() : request.snapshotEventId();
        return cameraSnapshotRepository.findFirstByEventIdOrderByCapturedAtDesc(snapshotEventId);
    }
    private Long parseLong(String value) {
        if (value == null || value.isBlank()) return null;
        try { return Long.parseLong(value.trim()); } catch (NumberFormatException ignored) { return null; }
    }
    private String row(Object... values) {
        return java.util.Arrays.stream(values).map(this::csv).collect(java.util.stream.Collectors.joining(",")) + "\n";
    }
    private String csv(Object value) {
        String text = value == null ? "" : String.valueOf(value);
        return '"' + text.replace("\"", "\"\"") + '"';
    }
    private boolean isWithinMeters(double latitude, double longitude, Double otherLatitude, Double otherLongitude, double maxMeters) {
        if (otherLatitude == null || otherLongitude == null) return false;
        double latitudeRadians = Math.toRadians(otherLatitude - latitude);
        double longitudeRadians = Math.toRadians(otherLongitude - longitude);
        double a = Math.sin(latitudeRadians / 2) * Math.sin(latitudeRadians / 2)
                + Math.cos(Math.toRadians(latitude)) * Math.cos(Math.toRadians(otherLatitude))
                * Math.sin(longitudeRadians / 2) * Math.sin(longitudeRadians / 2);
        return 6371000 * 2 * Math.atan2(Math.sqrt(a), Math.sqrt(1 - a)) <= maxMeters;
    }
}
