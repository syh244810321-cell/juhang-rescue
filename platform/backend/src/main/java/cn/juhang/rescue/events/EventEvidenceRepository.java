package cn.juhang.rescue.events;

import java.util.List;
import java.time.OffsetDateTime;
import org.springframework.data.jpa.repository.JpaRepository;

public interface EventEvidenceRepository extends JpaRepository<EventEvidence, Long> {
    List<EventEvidence> findByEventIdOrderByCapturedAtAsc(Long eventId);
    List<EventEvidence> findByDeviceIdAndDetectedClassAndReviewStatusInAndCapturedAtAfterOrderByCapturedAtDesc(
            String deviceId, String detectedClass, List<EventEvidenceReviewStatus> statuses, OffsetDateTime after);
}
