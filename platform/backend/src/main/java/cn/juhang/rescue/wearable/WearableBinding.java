package cn.juhang.rescue.wearable;

import jakarta.persistence.Column;
import jakarta.persistence.Entity;
import jakarta.persistence.Id;
import jakarta.persistence.Table;
import java.time.OffsetDateTime;

/** 头盔与手环的穿戴归属；不代表会议权限或设备网络连接。 */
@Entity
@Table(name = "wearable_bindings")
public class WearableBinding {
    @Id
    @Column(nullable = false, length = 64)
    private String helmetId;
    @Column(nullable = false, unique = true, length = 64)
    private String wristbandId;
    @Column(unique = true, length = 64)
    private String wearerAccount;
    @Column(nullable = false)
    private OffsetDateTime boundAt;

    protected WearableBinding() { }
    WearableBinding(String helmetId, String wristbandId, String wearerAccount) {
        this.helmetId = helmetId;
        this.wristbandId = wristbandId;
        this.wearerAccount = wearerAccount;
        this.boundAt = OffsetDateTime.now();
    }
    void rebind(String wristbandId, String wearerAccount) { this.wristbandId = wristbandId; this.wearerAccount = wearerAccount; this.boundAt = OffsetDateTime.now(); }
    public String getHelmetId() { return helmetId; }
    public String getWristbandId() { return wristbandId; }
    public String getWearerAccount() { return wearerAccount; }
    public OffsetDateTime getBoundAt() { return boundAt; }
}
