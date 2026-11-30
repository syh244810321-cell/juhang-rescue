package cn.juhang.rescue.camera;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface CameraSnapshotRepository extends JpaRepository<CameraSnapshot, Long> {
    List<CameraSnapshot> findTop20ByHelmetIdOrderByCapturedAtDesc(String helmetId);
    List<CameraSnapshot> findByCameraIdOrderByCapturedAtDesc(String cameraId);
    CameraSnapshot findFirstByEventIdOrderByCapturedAtDesc(String eventId);
}
