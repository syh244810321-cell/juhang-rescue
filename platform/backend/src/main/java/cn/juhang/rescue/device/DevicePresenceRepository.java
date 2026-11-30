package cn.juhang.rescue.device;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;
public interface DevicePresenceRepository extends JpaRepository<DevicePresence, String> { List<DevicePresence> findByStatus(String status); }
