package cn.juhang.rescue.navigation;

import java.util.List;
import jakarta.validation.constraints.DecimalMax;
import jakarta.validation.constraints.DecimalMin;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;

public record NavigationRequest(@NotBlank @Size(max = 100) String name, @Size(max = 140) String address,
                                @DecimalMin("-90") @DecimalMax("90") double latitude,
                                @DecimalMin("-180") @DecimalMax("180") double longitude,
                                // 下发时一并携带的任务简报（可选，省略则回退后端全局当前简报）
                                @Size(max = 50) String missionType, @Size(max = 200) String scenario,
                                @Size(max = 100) String constraints,
                                List<@Size(max = 20) String> detectTargets, Long areaFenceId) {
}
