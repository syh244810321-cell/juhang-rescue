package cn.juhang.rescue.modulecatalog;

import jakarta.persistence.Column;
import jakarta.persistence.Entity;
import jakarta.persistence.GeneratedValue;
import jakarta.persistence.GenerationType;
import jakarta.persistence.Id;
import jakarta.persistence.Table;
import jakarta.persistence.UniqueConstraint;

/**
 * 元件目录（与固件解耦的前端维护清单，持久化到数据库）。
 * 仅用于平台侧展示「某类设备应挂载哪些元件」，状态仍来自固件上报的自检 / 遥测。
 */
@Entity
@Table(name = "module_catalog", uniqueConstraints = {
    @UniqueConstraint(name = "uk_module_catalog_type_key", columnNames = { "device_type", "module_key" })
})
public class ModuleCatalogItem {
    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    /** 设备类型：VEST（救援衣） / HELMET（救援头盔） */
    @Column(name = "device_type", nullable = false, length = 16)
    private String deviceType;

    /** 元件标识（同一类型内唯一） */
    @Column(name = "module_key", nullable = false, length = 64)
    private String moduleKey;

    /** 显示名称 */
    @Column(name = "label", nullable = false, length = 64)
    private String label;

    /** 功能说明 */
    @Column(name = "description", length = 128)
    private String description;

    public ModuleCatalogItem() {
    }

    public ModuleCatalogItem(String deviceType, String moduleKey, String label, String description) {
        this.deviceType = deviceType;
        this.moduleKey = moduleKey;
        this.label = label;
        this.description = description;
    }

    public Long getId() { return id; }
    public void setId(Long id) { this.id = id; }
    public String getDeviceType() { return deviceType; }
    public void setDeviceType(String deviceType) { this.deviceType = deviceType; }
    public String getModuleKey() { return moduleKey; }
    public void setModuleKey(String moduleKey) { this.moduleKey = moduleKey; }
    public String getLabel() { return label; }
    public void setLabel(String label) { this.label = label; }
    public String getDescription() { return description; }
    public void setDescription(String description) { this.description = description; }
}


