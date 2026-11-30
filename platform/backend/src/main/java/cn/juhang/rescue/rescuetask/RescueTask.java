package cn.juhang.rescue.rescuetask;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

/**
 * 搜救任务记录：每次在「任务管理」给设备下发救援地点时，
 * 由 NavigationController 自动创建一条记录（开始时间 = 下发时刻，状态 IN_PROGRESS）。
 * 网页端可在「搜救任务」模块标记搜救结束（写入结束时间）或删除。
 * 直接映射到用户自建的 `rw` 表（任务类型/识别目标/任务名称/情景/任务详情/约束/起止/目标地址/设备/状态），
 * 不再单独维护 rescue_tasks 表。
 */
@Entity
@Table(name = "rw")
public class RescueTask {
    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    @Column(name = "设备名称", length = 255)
    private String deviceId;

    @Column(name = "任务目标地址", length = 255)
    private String locationName;

    @Column(name = "任务类型", length = 255)
    private String missionType;     // 任务类型：搜救/消防/医疗/巡查

    // 列名含斜杠，用反引号确保 Hibernate 生成的 SQL 合法
    @Column(name = "`任务名称/情景`", length = 255)
    private String scenario;        // 任务名称 / 情景

    @Column(name = "`任务详情/约束`", length = 255)
    private String constraints;     // 任务详情 / 约束

    @Column(name = "识别目标", length = 255)
    private String detectTargets;   // 识别目标，逗号分隔(person,cat,dog)

    @Column(name = "起始时间")
    private OffsetDateTime startTime;

    @Column(name = "结束时间")
    private OffsetDateTime endTime;

    @Column(name = "状态", length = 16, nullable = false)
    private String status; // IN_PROGRESS / FINISHED
    @Column(name = "navigation_request_id", length = 64) private String navigationRequestId;
    // Durable task-area association; legacy records are intentionally unbound.
    @Column(name = "area_fence_id") private Long areaFenceId;

    protected RescueTask() {}

    public RescueTask(String deviceId, String locationName, String missionType, String scenario, String constraints, String detectTargets) {
        this.deviceId = deviceId;
        this.locationName = locationName;
        this.missionType = missionType;
        this.scenario = scenario;
        this.constraints = constraints;
        this.detectTargets = detectTargets;
        OffsetDateTime now = OffsetDateTime.now();
        this.startTime = now;
        this.status = "IN_PROGRESS";
    }

    /** 标记搜救结束：写入结束时间并置状态为 FINISHED。 */
    public void finish() {
        this.endTime = OffsetDateTime.now();
        this.status = "FINISHED";
    }

    public Long getId() { return id; }
    public String getDeviceId() { return deviceId; }
    public String getLocationName() { return locationName; }
    public String getMissionType() { return missionType; }
    public String getScenario() { return scenario; }
    public String getConstraints() { return constraints; }
    public String getDetectTargets() { return detectTargets; }
    public OffsetDateTime getStartTime() { return startTime; }
    public OffsetDateTime getEndTime() { return endTime; }
    public String getStatus() { return status; }
    public String getNavigationRequestId() { return navigationRequestId; }
    public Long getAreaFenceId() { return areaFenceId; }
    public void linkArea(Long id) { areaFenceId = id; }
    public void linkNavigation(String requestId) { navigationRequestId = requestId; }

    /** 兼容前端：前端卡片原用 locationAddress 展示地址，这里复用 locationName（rw 只有「任务目标地址」一列）。 */
    @Transient
    public String getLocationAddress() { return locationName; }
}
