package cn.juhang.rescue.camera;

import java.time.OffsetDateTime;
import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface CameraCaptureTaskRepository extends JpaRepository<CameraCaptureTask, String> {
    List<CameraCaptureTask> findByStatusAndCreatedAtBefore(String status, OffsetDateTime cutoff);
}
