package cn.juhang.rescue.events;

import cn.juhang.rescue.mission.MissionContextService;
import cn.juhang.rescue.telemetry.TelemetryRequest;
import cn.juhang.rescue.telemetry.TelemetryService;
import java.time.OffsetDateTime;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.UUID;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

@SpringBootTest
class EventEvidenceServiceTest {

    @Autowired private VisionEventService visionEventService;
    @Autowired private EventEvidenceService evidenceService;
    @Autowired private EventTimelineService timelineService;
    @Autowired private RescueEventRepository eventRepository;
    @Autowired private MissionContextService missionContextService;
    @Autowired private TelemetryService telemetryService;

    @BeforeEach
    void resetMissionTargets() {
        missionContextService.clear();
    }

    @Test
    void recordsReviewableEvidenceAndSuppressesDuplicateVisionEvent() {
        String externalId = "vision-evidence-" + UUID.randomUUID();
        VisionEventRequest request = new VisionEventRequest(
                "camera_01", "helmet_01", "person", 0.92, externalId,
                OffsetDateTime.now(), "capture-ref-01", "yolo11n-2026.09",
                "[{\"label\":\"person\",\"x\":0.1,\"y\":0.2,\"w\":0.3,\"h\":0.4}]", null);

        RescueEvent event = visionEventService.record(request);
        assertEquals(externalId, event.getExternalEventId());
        assertTrue(eventRepository.existsByExternalEventId(externalId));
        assertNull(visionEventService.record(request));

        EventEvidence evidence = evidenceService.list(event.getId()).get(0);
        assertEquals(EventEvidenceReviewStatus.PENDING, evidence.getReviewStatus());
        assertEquals("yolo11n-2026.09", evidence.getModelVersion());
        assertEquals("CAMERA_AI", evidence.getSource());

        EventEvidence reviewed = evidenceService.review(event.getId(), evidence.getId(),
                new EventEvidenceReviewRequest(EventEvidenceReviewStatus.CORRECTED, "person", "人工核验为受困人员"),
                "test-operator");
        assertEquals(EventEvidenceReviewStatus.CORRECTED, reviewed.getReviewStatus());
        assertEquals("test-operator", reviewed.getReviewedBy());
        assertTrue(timelineService.list(event.getId()).stream()
                .anyMatch(item -> "EVIDENCE_REVIEWED".equals(item.getAction())));
        String exported = new String(evidenceService.exportReviewedCsv(event.getId()), StandardCharsets.UTF_8);
        assertTrue(exported.contains("reviewed_class"));
        assertTrue(exported.contains("test-operator"));
    }

    @Test
    void doesNotCreateEventBelowPersonThreshold() {
        VisionEventRequest lowConfidence = new VisionEventRequest(
                "camera_01", "helmet_01", "person", 0.64, "vision-low-" + UUID.randomUUID(),
                OffsetDateTime.now(), null, null, null, null);
        assertNull(visionEventService.record(lowConfidence));
    }

    @Test
    void suppressesNearbySameClassEvidenceButNotByTextSummary() {
        String helmetId = "helmet-dedupe-" + UUID.randomUUID();
        OffsetDateTime now = OffsetDateTime.now();
        telemetryService.accept(new TelemetryRequest(helmetId, now, 28.0068, 120.6744,
                90.0, 80, 98, 31.0, 55.0, false, 70));
        VisionEventRequest first = new VisionEventRequest("camera_01", helmetId, "person", 0.91,
                "vision-dedupe-1-" + UUID.randomUUID(), now, null, null, null, null);
        VisionEventRequest retransmission = new VisionEventRequest("camera_01", helmetId, "person", 0.93,
                "vision-dedupe-2-" + UUID.randomUUID(), now.plusSeconds(30), null, null, null, null);

        assertTrue(visionEventService.record(first) != null);
        assertNull(visionEventService.record(retransmission));
    }

    @Test
    void recordsMultipleClassesFromOneSnapshotWithStableBatchIds() {
        String helmetId = "helmet-batch-" + UUID.randomUUID();
        OffsetDateTime now = OffsetDateTime.now();
        telemetryService.accept(new TelemetryRequest(helmetId, now, 28.0101, 120.6712,
                90.0, 80, 98, 31.0, 55.0, false, 70));
        VisionBatchEventRequest batch = new VisionBatchEventRequest("camera_01", helmetId,
                "batch-" + UUID.randomUUID(), now, "batch-snapshot-01", "yolo11n-2026.09",
                List.of(new VisionDetectionRequest("person", 0.92, "[{\"label\":\"person\"}]"),
                        new VisionDetectionRequest("dog", 0.84, "[{\"label\":\"dog\"}]")));

        List<RescueEvent> created = visionEventService.recordBatch(batch);
        assertEquals(2, created.size());
        assertTrue(visionEventService.recordBatch(batch).isEmpty());
        assertEquals(2, evidenceService.list(created.get(0).getId()).size() + evidenceService.list(created.get(1).getId()).size());
    }
}
