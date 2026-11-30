package cn.juhang.rescue.rescuetask;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface RescueTaskRepository extends JpaRepository<RescueTask, Long> {
    List<RescueTask> findTop100ByOrderByStartTimeDesc();
}
