package cn.juhang.rescue.mission;

import java.time.OffsetDateTime;
import java.time.ZoneId;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;
import org.springframework.stereotype.Service;

@Service
public class MissionContextService {
  private final AtomicReference<MissionContext> current =
      new AtomicReference<>(MissionContext.empty());

  public MissionContext get() {
    return current.get();
  }

  public MissionContext update(MissionContextUpdateRequest request) {
    MissionContext updated = new MissionContext(
        blankToNull(request.missionType()),
        request.scenario().trim(),
        blankToNull(request.constraints()),
        request.detectTargets() == null ? null : List.copyOf(request.detectTargets()),
        request.areaFenceId(),
        OffsetDateTime.now(ZoneId.of("Asia/Shanghai")));
    current.set(updated);
    return updated;
  }

  public void clear() {
    current.set(MissionContext.empty());
  }

  private String blankToNull(String value) {
    if (value == null) return null;
    String trimmed = value.trim();
    return trimmed.isEmpty() ? null : trimmed;
  }
}
