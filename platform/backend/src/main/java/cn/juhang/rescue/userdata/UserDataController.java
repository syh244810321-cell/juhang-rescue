package cn.juhang.rescue.userdata;

import java.util.List;
import org.springframework.web.bind.annotation.*;

/**
 * 用户指定 MySQL jyy 库的 4 张表(user/gj/jy/zt)中除 user 外的 3 张（gj/jy/zt）的查询接口，
 * 前端地图/详情面板调用此接口读取轨迹、行动、状态数据。
 *   GET /api/track/{deviceId}              -> gj 轨迹点（按时间升序）
 *   GET /api/missions/{deviceId}           -> jy 救援行动（按开始时间降序）
 *   GET /api/status/{deviceId}             -> zt 状态上报（按时间降序）
 */
@RestController
@CrossOrigin
public class UserDataController {
    private final TrackPointRepository trackPointRepository;
    private final MissionRepository missionRepository;
    private final StatusReportRepository statusReportRepository;

    public UserDataController(TrackPointRepository trackPointRepository,
                              MissionRepository missionRepository,
                              StatusReportRepository statusReportRepository) {
        this.trackPointRepository = trackPointRepository;
        this.missionRepository = missionRepository;
        this.statusReportRepository = statusReportRepository;
    }

    @GetMapping("/api/track/{deviceId}")
    public List<TrackPoint> track(@PathVariable String deviceId) {
        return trackPointRepository.findByDeviceNameOrderByRecordedAtAsc(deviceId);
    }

    @GetMapping("/api/missions/{deviceId}")
    public List<Mission> missions(@PathVariable String deviceId) {
        return missionRepository.findByDeviceNameOrderByStartTimeDesc(deviceId);
    }

    @GetMapping("/api/status/{deviceId}")
    public List<StatusReport> status(@PathVariable String deviceId) {
        return statusReportRepository.findByDeviceNameOrderByRecordedAtDesc(deviceId);
    }
}