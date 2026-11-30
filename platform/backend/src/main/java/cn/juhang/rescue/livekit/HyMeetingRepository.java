package cn.juhang.rescue.livekit;

import java.util.List;
import java.util.Optional;
import org.springframework.data.jpa.repository.JpaRepository;

public interface HyMeetingRepository extends JpaRepository<HyMeeting, Long> {
    Optional<HyMeeting> findTopByRoomIdAndStatusOrderByCreatedAtDesc(String roomId, Integer status);
    List<HyMeeting> findAllByOrderByCreatedAtDesc();
}
