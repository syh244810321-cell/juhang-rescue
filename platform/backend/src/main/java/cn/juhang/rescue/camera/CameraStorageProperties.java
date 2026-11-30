package cn.juhang.rescue.camera;

import org.springframework.boot.context.properties.ConfigurationProperties;

@ConfigurationProperties(prefix = "rescue.camera.storage")
public class CameraStorageProperties {
    private String directory = "./data/camera";
    public String getDirectory() { return directory; }
    public void setDirectory(String directory) { this.directory = directory; }
}
