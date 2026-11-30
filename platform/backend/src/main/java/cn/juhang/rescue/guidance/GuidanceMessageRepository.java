package cn.juhang.rescue.guidance;
import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;
public interface GuidanceMessageRepository extends JpaRepository<GuidanceMessage,String>{ List<GuidanceMessage> findTop100ByDeviceIdOrderByCreatedAtDesc(String deviceId); List<GuidanceMessage> findTop100ByOrderByCreatedAtDesc(); }
