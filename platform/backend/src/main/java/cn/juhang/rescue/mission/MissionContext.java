package cn.juhang.rescue.mission;

import java.time.OffsetDateTime;
import java.util.List;

/** A single command-wide rescue context. It deliberately has no device scope in v1. */
public record MissionContext(
    String missionType,
    String scenario,
    String constraints,
    // 摄像头识别目标：null=默认全识别；空列表=不识别；否则只识别列表内类别(person/cat/dog)
    List<String> detectTargets,
    // 可选任务区域围栏 ID；仅作为指挥上下文，不改变围栏本身的生命周期。
    Long areaFenceId,
    OffsetDateTime updatedAt) {
  public static MissionContext empty() {
    return new MissionContext(null, null, null, null, null, null);
  }
}
