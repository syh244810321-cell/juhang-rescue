package cn.juhang.rescue.edgemedia;

import org.springframework.boot.context.properties.ConfigurationProperties;

/** Local-network media bridge settings.  This intentionally does not reuse a
 * browser or LiveKit credential: an ESP32 needs its own revocable device key. */
@ConfigurationProperties(prefix = "rescue.edge-media")
public class EdgeMediaProperties {
    private String deviceToken = "";
    private int maxChunkBytes = 24 * 1024;

    public String getDeviceToken() { return deviceToken; }
    public void setDeviceToken(String deviceToken) { this.deviceToken = deviceToken; }
    public int getMaxChunkBytes() { return maxChunkBytes; }
    public void setMaxChunkBytes(int maxChunkBytes) { this.maxChunkBytes = maxChunkBytes; }
}
