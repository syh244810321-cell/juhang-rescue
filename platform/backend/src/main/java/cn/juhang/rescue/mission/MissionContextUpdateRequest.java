package cn.juhang.rescue.mission;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;
import java.util.List;

public record MissionContextUpdateRequest(
    @Size(max = 50, message = "任务类型不能超过 50 字") String missionType,
    @NotBlank(message = "任务情景不能为空")
    @Size(max = 200, message = "任务情景不能超过 200 字") String scenario,
    @Size(max = 100, message = "任务约束不能超过 100 字") String constraints,
    List<@Size(max = 20) String> detectTargets,
    Long areaFenceId) {}
