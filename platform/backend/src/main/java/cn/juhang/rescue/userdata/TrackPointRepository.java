package cn.juhang.rescue.userdata;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface TrackPointRepository extends JpaRepository<TrackPoint, Long> {
    List<TrackPoint> findByDeviceNameOrderByRecordedAtAsc(String deviceName);
}