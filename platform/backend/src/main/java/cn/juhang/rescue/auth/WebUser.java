package cn.juhang.rescue.auth;

import jakarta.persistence.*;
import java.time.Instant;

/**
 * 网页端注册账号。映射到 MySQL jyy 库的 `user` 表(用户指定)：
 *   列：id PK auto_increment | 账号 varchar(255) UNIQUE | 密码 varchar(255) | created_at DATETIME
 * 新密码使用 BCrypt 存储；旧版加盐 SHA-256 会在用户成功登录后自动升级。
 * 注：表名 `user` 是 MySQL 保留字，JPA 在生成的 SQL 中会以反引号包裹。
 */
@Entity
@Table(name = "`user`")
public class WebUser {
    @Id @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    @Column(name = "账号", length = 255, nullable = false, unique = true)
    private String username;

    @Column(name = "密码", length = 255, nullable = false)
    private String passwordHash;

    @Column(name = "`创建时间`", nullable = false)
    private Instant createdAt = Instant.now();

    @Column(name = "`显示名称`", length = 80)
    private String displayName;

    @Column(name = "`角色`", length = 24)
    @Enumerated(EnumType.STRING)
    private WebUserRole role = WebUserRole.FIELD;

    @Column(name = "`是否启用`")
    private Boolean enabled = true;

    @Column(name = "`最后登录时间`")
    private Instant lastLoginAt;

    protected WebUser() {}

    public WebUser(String username, String passwordHash) {
        this.username = username;
        this.passwordHash = passwordHash;
        this.createdAt = Instant.now();
    }

    public Long getId() { return id; }
    public String getUsername() { return username; }
    public String getPasswordHash() { return passwordHash; }
    public Instant getCreatedAt() { return createdAt; }
    public String getDisplayName() { return displayName == null || displayName.isBlank() ? username : displayName; }
    public WebUserRole getRole() { return role == null ? WebUserRole.FIELD : role; }
    public boolean isEnabled() { return !Boolean.FALSE.equals(enabled); }
    public Instant getLastLoginAt() { return lastLoginAt; }

    public void setPasswordHash(String passwordHash) { this.passwordHash = passwordHash; }
    public void setDisplayName(String displayName) { this.displayName = displayName; }
    public void setRole(WebUserRole role) { this.role = role; }
    public void setEnabled(boolean enabled) { this.enabled = enabled; }
    public void setLastLoginAt(Instant lastLoginAt) { this.lastLoginAt = lastLoginAt; }
}
