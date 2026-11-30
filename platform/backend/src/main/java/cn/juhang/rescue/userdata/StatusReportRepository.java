package cn.juhang.rescue.userdata;

import java.time.LocalDateTime;
import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface StatusReportRepository extends JpaRepository<StatusReport, Long> {
    List<StatusReport> findByDeviceNameOrderByRecordedAtDesc(String deviceName);

    StatusReport findTopByDeviceNameOrderByRecordedAtDesc(String deviceName);

    List<StatusReport> findByDeviceNameAndRecordedAtAfterOrderByRecordedAtAsc(String deviceName, LocalDateTime after);
}
