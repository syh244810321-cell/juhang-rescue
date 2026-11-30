package cn.juhang.rescue.telemetry;

import java.time.OffsetDateTime;
import java.util.List;
import java.util.Optional;
import org.springframework.data.jpa.repository.JpaRepository;

public interface TelemetryRepository extends JpaRepository<TelemetryRecord, Long> {
    List<TelemetryRecord> findTop2000ByDeviceIdAndReportedAtAfterOrderByReportedAtAsc(String deviceId, OffsetDateTime after);
    // 不限时间窗，读取该设备全部历史（用于设备离线/所选时段无数据时回退展示）
    List<TelemetryRecord> findTop5000ByDeviceIdOrderByReportedAtAsc(String deviceId);
    boolean existsByDeviceIdAndReportedAt(String deviceId, OffsetDateTime reportedAt);
    Optional<TelemetryRecord> findFirstByDeviceIdOrderByReportedAtDesc(String deviceId);
}
