package cn.juhang.rescue.sheb;

import java.time.OffsetDateTime;
import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface ShebRepository extends JpaRepository<Sheb, Long> {
    List<Sheb> findByDeviceIdOrderByRecordTimeDesc(String deviceId);
    List<Sheb> findByRecordTimeBetween(OffsetDateTime from, OffsetDateTime to);
    List<Sheb> findTop100ByOrderByRecordTimeDesc();
}
