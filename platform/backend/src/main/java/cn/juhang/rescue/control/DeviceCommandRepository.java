package cn.juhang.rescue.control;

import java.time.OffsetDateTime;
import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;
public interface DeviceCommandRepository extends JpaRepository<DeviceCommand, String> {
    List<DeviceCommand> findByStatusAndCreatedAtBefore(String status, OffsetDateTime cutoff);
    List<DeviceCommand> findByDeviceIdAndStatusOrderByCreatedAtAsc(String deviceId, String status);
}
