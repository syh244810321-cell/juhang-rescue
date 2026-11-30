package cn.juhang.rescue.navigation;

import cn.juhang.rescue.mission.MissionContext;
import cn.juhang.rescue.mission.MissionContextService;
import cn.juhang.rescue.mission.MissionContextUpdateRequest;
import jakarta.validation.Valid;
import cn.juhang.rescue.mqtt.MqttBridge;
import cn.juhang.rescue.rescuetask.RescueTaskService;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.util.List;
import java.util.Map;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.http.ResponseEntity;
import org.springframework.http.HttpStatus;
import org.springframework.web.server.ResponseStatusException;
import org.springframework.web.bind.annotation.*;

@RestController
@CrossOrigin
@RequestMapping("/api/devices")
public class NavigationController {
    private static final Logger log = LoggerFactory.getLogger(NavigationController.class);
    private final NavigationService navigationService;
    private final ObjectProvider<MqttBridge> mqttBridge;
    private final ObjectMapper objectMapper;
    private final RescueTaskService rescueTaskService;
    private final MissionContextService missionContextService;

    public NavigationController(NavigationService navigationService, ObjectProvider<MqttBridge> mqttBridge, ObjectMapper objectMapper, RescueTaskService rescueTaskService, MissionContextService missionContextService) {
        this.navigationService = navigationService;
        this.mqttBridge = mqttBridge;
        this.objectMapper = objectMapper;
        this.rescueTaskService = rescueTaskService;
        this.missionContextService = missionContextService;
    }

    /** 判断字符串非空且非纯空白（用于简报字段的“有值”判定）。 */
    private static boolean hasText(String s) {
        return s != null && !s.trim().isEmpty();
    }

    /** 网页端下发救援地点：存储目标到 jy 表，并(在 MQTT 启用时)向设备推送 NAVIGATE 命令。 */
    @PostMapping("/{deviceId}/navigate")
    public Map<String, Object> navigate(@PathVariable String deviceId, @Valid @RequestBody NavigationRequest req) {
        if (!Double.isFinite(req.latitude()) || !Double.isFinite(req.longitude())
                || Math.abs(req.latitude()) > 90 || Math.abs(req.longitude()) > 180
                || (req.latitude() == 0 && req.longitude() == 0)) {
            throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "目的地坐标无效");
        }
        if (req.detectTargets() != null && req.detectTargets().stream()
                .anyMatch(target -> target == null || !List.of("person", "cat", "dog").contains(target))) {
            throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "识别目标仅支持人、猫、狗");
        }
        MissionContext saved = missionContextService.get();
        boolean explicitBrief = hasText(req.scenario());
        String missionType = explicitBrief ? req.missionType() : saved.missionType();
        String scenario = explicitBrief ? req.scenario() : saved.scenario();
        String constraints = explicitBrief ? req.constraints() : saved.constraints();
        // null is omitted/legacy; an explicit empty list disables recognition.
        List<String> detectTargets = req.detectTargets() != null ? req.detectTargets() : saved.detectTargets();
        Long areaFenceId = explicitBrief ? req.areaFenceId() : (req.areaFenceId() != null ? req.areaFenceId() : saved.areaFenceId());
        boolean contextUpdated = false;
        cn.juhang.rescue.userdata.Mission target = navigationService.setTarget(deviceId, req);
        // 保存任务记录后更新相机读取的全局情景。目标保存与设备回执相互独立；
        // 记录失败必须在响应中标记 contextUpdated=false，不能假称配置已生效。
        try {
            String locationName = (req.name() == null ? "" : req.name()) + (req.address() == null ? "" : " " + req.address());
            String detectTargetsStr = detectTargets == null ? null : String.join(",", detectTargets);
            var task = rescueTaskService.create(deviceId, locationName, missionType, scenario, constraints, detectTargetsStr);
            if (task != null) rescueTaskService.linkArea(task.getId(), areaFenceId);
            if (task != null && target != null) rescueTaskService.linkNavigation(task.getId(), target.getNavigationRequestId());
            if (hasText(scenario)) {
                missionContextService.update(new MissionContextUpdateRequest(missionType, scenario, constraints, detectTargets, areaFenceId));
                contextUpdated = true;
            }
        } catch (Exception e) {
            log.warn("记录搜救任务失败（不影响救援地点下发）: {}", e.getMessage());
        }
        // Target transaction is already committed before publishing and tracking the receipt.
        if (target != null) target = navigationService.sendCurrent(deviceId, target.getNavigationRequestId());
        long issuedAt = target == null ? System.currentTimeMillis() : target.getNavigationIssuedAt();
        Map<String, Object> result = new java.util.LinkedHashMap<>();
        result.put("deviceId", deviceId);
        result.put("name", req.name() == null ? "" : req.name());
        result.put("address", req.address() == null ? "" : req.address());
        result.put("latitude", req.latitude());
        result.put("longitude", req.longitude());
        result.put("status", "ACTIVE");
        result.put("deliveryStatus", target == null ? "UNVERIFIED" : target.getDeliveryStatus());
        if (target != null) result.putAll(NavigationService.describe(target));
        result.put("missionContextUpdated", contextUpdated);
        result.put("issuedAt", issuedAt);
        return result;
    }

    /** Authenticated website/App receipt view; legacy rows remain UNVERIFIED. */
    @GetMapping("/{deviceId}/navigation")
    public ResponseEntity<?> navigation(@PathVariable String deviceId) {
        return navigationService.current(deviceId).map(m -> ResponseEntity.ok((Object) NavigationService.describe(m)))
                .orElseGet(() -> ResponseEntity.noContent().build());
    }
    public record CurrentRequest(@jakarta.validation.constraints.NotBlank String requestId) {}
    @PostMapping("/{deviceId}/navigation/retry")
    public Map<String,Object> retry(@PathVariable String deviceId, @Valid @RequestBody CurrentRequest request) {
        return NavigationService.describe(navigationService.sendCurrent(deviceId, request.requestId()));
    }
    @PostMapping("/{deviceId}/navigation/cancel")
    public Map<String,Object> cancel(@PathVariable String deviceId, @Valid @RequestBody CurrentRequest request) {
        var cancellation = navigationService.cancelExpected(deviceId, request.requestId());
        return NavigationService.describe(navigationService.sendCurrent(deviceId, cancellation.getNavigationRequestId()));
    }
}
