package cn.juhang.rescue.events;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface EventTimelineRepository extends JpaRepository<EventTimeline, Long> {
    List<EventTimeline> findByEventIdOrderByOccurredAtAsc(Long eventId);
}
