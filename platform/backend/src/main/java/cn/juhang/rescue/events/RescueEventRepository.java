package cn.juhang.rescue.events;
import java.util.Collection;
import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;
public interface RescueEventRepository extends JpaRepository<RescueEvent, Long> {
    boolean existsByExternalEventId(String externalEventId);
    List<RescueEvent> findByStatusNotInOrderByOccurredAtDesc(Collection<String> statuses);
    List<RescueEvent> findTop200ByOrderByOccurredAtDesc();
    List<RescueEvent> findByDeviceIdAndTypeAndStatusNotIn(String deviceId, String type, Collection<String> statuses);
}
