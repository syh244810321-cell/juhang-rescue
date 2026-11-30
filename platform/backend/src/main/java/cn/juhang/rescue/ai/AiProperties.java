package cn.juhang.rescue.ai;

import org.springframework.boot.context.properties.ConfigurationProperties;

@ConfigurationProperties("rescue.ai")
public class AiProperties {
    private String textModel = "qwen-plus";
    private String visionModel = "qwen-vl-plus";
    private int maxRequestsPerMinute = 20;
    private int maxImageBytes = 5 * 1024 * 1024;

    public String getTextModel() { return textModel; }
    public void setTextModel(String textModel) { this.textModel = textModel; }
    public String getVisionModel() { return visionModel; }
    public void setVisionModel(String visionModel) { this.visionModel = visionModel; }
    public int getMaxRequestsPerMinute() { return maxRequestsPerMinute; }
    public void setMaxRequestsPerMinute(int maxRequestsPerMinute) { this.maxRequestsPerMinute = maxRequestsPerMinute; }
    public int getMaxImageBytes() { return maxImageBytes; }
    public void setMaxImageBytes(int maxImageBytes) { this.maxImageBytes = maxImageBytes; }
}
