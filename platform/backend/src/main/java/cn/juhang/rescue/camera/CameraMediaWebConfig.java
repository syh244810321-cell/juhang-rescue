package cn.juhang.rescue.camera;

import java.nio.file.Path;
import org.springframework.context.annotation.Configuration;
import org.springframework.web.servlet.config.annotation.ResourceHandlerRegistry;
import org.springframework.web.servlet.config.annotation.WebMvcConfigurer;

@Configuration
public class CameraMediaWebConfig implements WebMvcConfigurer {
    private final CameraStorageProperties storageProperties;
    public CameraMediaWebConfig(CameraStorageProperties storageProperties) { this.storageProperties = storageProperties; }
    @Override public void addResourceHandlers(ResourceHandlerRegistry registry) {
        String location = Path.of(storageProperties.getDirectory()).toAbsolutePath().normalize().toUri().toString();
        registry.addResourceHandler("/media/camera/**").addResourceLocations(location);
    }
}
