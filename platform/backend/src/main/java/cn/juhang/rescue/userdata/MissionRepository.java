package cn.juhang.rescue.userdata;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface MissionRepository extends JpaRepository<Mission, Long> {
    List<Mission> findByDeviceNameOrderByStartTimeDesc(String deviceName);
    List<Mission> findByDeviceNameAndStatus(String deviceName, String status);
    java.util.Optional<Mission> findTopByDeviceNameOrderByIdDesc(String deviceName);
    java.util.Optional<Mission> findByNavigationRequestId(String requestId);
    List<Mission> findByDeliveryStatus(String deliveryStatus);
}
