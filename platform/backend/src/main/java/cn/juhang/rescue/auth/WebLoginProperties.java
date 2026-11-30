package cn.juhang.rescue.auth;

import java.time.Duration;
import org.springframework.boot.context.properties.ConfigurationProperties;

@ConfigurationProperties(prefix = "rescue.web-login")
public class WebLoginProperties {
    private String username = "admin";
    // No built-in administrator password: deployments must provide
    // RESCUE_WEB_PASSWORD explicitly. A blank value cannot pass LoginRequest's
    // non-blank password validation, so a missed secret fails closed.
    private String password = "";
    private Duration sessionTtl = Duration.ofHours(12);
    private int ipMaxFailedAttempts = 30;
    private Duration ipWindow = Duration.ofMinutes(1);

    public String getUsername() { return username; }
    public void setUsername(String username) { this.username = username; }
    public String getPassword() { return password; }
    public void setPassword(String password) { this.password = password; }
    public Duration getSessionTtl() { return sessionTtl; }
    public void setSessionTtl(Duration sessionTtl) { this.sessionTtl = sessionTtl; }
    public int getIpMaxFailedAttempts() { return ipMaxFailedAttempts; }
    public void setIpMaxFailedAttempts(int ipMaxFailedAttempts) { this.ipMaxFailedAttempts = ipMaxFailedAttempts; }
    public Duration getIpWindow() { return ipWindow; }
    public void setIpWindow(Duration ipWindow) { this.ipWindow = ipWindow; }
}
