package cn.juhang.rescue.userdata;

import jakarta.persistence.*;
import java.time.LocalDateTime;

/**
 * 救援行动记录。映射到 MySQL jyy 库的 `jy` 表：
 *   列：id PK | 行动设备 varchar(64) | 目标地址 varchar(255) | 开始时间 DATETIME | 结束时间 DATETIME NULL
 *      | 经度 decimal(10,6) | 纬度 decimal(10,6) | 状态 varchar(16) DEFAULT 'ACTIVE'
 * 状态：ACTIVE(进行中)/FINISHED(已完成)/CANCELLED(取消)。
 * 由 NavigationController 在下发目标时新建（开始时间=下发时间），
 * 取消或救援完成时更新结束时间。
 */
@Entity
@Table(name = "jy")
public class Mission {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    @Column(name = "行动设备", length = 64, nullable = false)
    private String deviceName;

    @Column(name = "目标地址", length = 255, nullable = false)
    private String targetAddress;

    @Column(name = "开始时间", nullable = false)
    private LocalDateTime startTime;

    @Column(name = "结束时间")
    private LocalDateTime endTime;

    @Column(name = "经度", nullable = false)
    private java.lang.Double longitude;

    @Column(name = "纬度", nullable = false)
    private java.lang.Double latitude;

    @Column(name = "状态", length = 16, nullable = false)
    private String status = "ACTIVE";
    @Column(name = "navigation_request_id", length = 64, unique = true) private String navigationRequestId;
    @Column(name = "navigation_command", length = 24) private String navigationCommand;
    @Column(name = "delivery_status", length = 16) private String deliveryStatus;
    @Column(name = "navigation_issued_at") private Long navigationIssuedAt;
    @Column(name = "navigation_sent_at") private LocalDateTime navigationSentAt;
    @Column(name = "navigation_acked_at") private LocalDateTime navigationAckedAt;
    @Column(name = "navigation_error", length = 255) private String navigationError;

    protected Mission() {}

    public Mission(String deviceName, String targetAddress, Double longitude, Double latitude) {
        this.deviceName = deviceName;
        this.targetAddress = targetAddress;
        this.longitude = longitude;
        this.latitude = latitude;
        this.startTime = LocalDateTime.now();
        this.status = "ACTIVE";
        this.navigationRequestId = java.util.UUID.randomUUID().toString();
        this.navigationCommand = "NAVIGATE";
        this.navigationIssuedAt = System.currentTimeMillis();
        this.deliveryStatus = "PENDING";
    }

    public Long getId() { return id; }
    public String getDeviceName() { return deviceName; }
    public String getTargetAddress() { return targetAddress; }
    public LocalDateTime getStartTime() { return startTime; }
    public LocalDateTime getEndTime() { return endTime; }
    public Double getLongitude() { return longitude; }
    public Double getLatitude() { return latitude; }
    public String getStatus() { return status; }

    public void setEndTime(LocalDateTime endTime) { this.endTime = endTime; }
    public void setStatus(String status) { this.status = status; }
    public String getNavigationRequestId() { return navigationRequestId; }
    public String getNavigationCommand() { return navigationCommand; }
    public String getDeliveryStatus() { return deliveryStatus == null ? "UNVERIFIED" : deliveryStatus; }
    public Long getNavigationIssuedAt() { return navigationIssuedAt; }
    public LocalDateTime getNavigationSentAt() { return navigationSentAt; }
    public LocalDateTime getNavigationAckedAt() { return navigationAckedAt; }
    public String getNavigationError() { return navigationError; }
    public void markDelivery(String value, String error) {
        deliveryStatus = value; navigationError = error;
        if ("SENT".equals(value)) navigationSentAt = LocalDateTime.now();
        if ("SENT".equals(value)) navigationAckedAt = null;
        if ("ACKED".equals(value)) navigationAckedAt = LocalDateTime.now();
    }
    public void asCancellation() { navigationCommand = "NAV_CANCEL"; status = "CANCELLED"; endTime = LocalDateTime.now(); }
    public void issuedAfter(Long previous) { if (previous != null) navigationIssuedAt = Math.max(navigationIssuedAt, previous + 1); }
}
