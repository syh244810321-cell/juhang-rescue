package cn.juhang.rescue.dispatch;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Optional;
import org.springframework.data.jpa.repository.JpaRepository;
public interface DispatchTaskRepository extends JpaRepository<DispatchTask,Long>{
  List<DispatchTask> findTop100ByOrderByCreatedAtDesc();
  List<DispatchTask> findByEventId(Long eventId);
  Optional<DispatchTask> findByRequestId(String requestId);
  List<DispatchTask> findByDeliveryStatusAndSentAtBefore(String deliveryStatus, OffsetDateTime before);
}
