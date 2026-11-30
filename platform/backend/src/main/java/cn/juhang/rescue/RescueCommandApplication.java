package cn.juhang.rescue;
import org.springframework.boot.SpringApplication;
import org.springframework.boot.autoconfigure.SpringBootApplication;
import org.springframework.boot.context.properties.EnableConfigurationProperties;
import org.springframework.scheduling.annotation.EnableScheduling;
import cn.juhang.rescue.mqtt.MqttProperties;
import cn.juhang.rescue.camera.CameraStorageProperties;
import cn.juhang.rescue.voice.VoiceProperties;
import cn.juhang.rescue.auth.WebLoginProperties;
import cn.juhang.rescue.ai.AiProperties;
import cn.juhang.rescue.livekit.LiveKitProperties;
import cn.juhang.rescue.edgemedia.EdgeMediaProperties;
@SpringBootApplication
@EnableConfigurationProperties({MqttProperties.class, CameraStorageProperties.class, VoiceProperties.class,
    WebLoginProperties.class, AiProperties.class, LiveKitProperties.class, EdgeMediaProperties.class})
@EnableScheduling
public class RescueCommandApplication { public static void main(String[] args) { SpringApplication.run(RescueCommandApplication.class, args); } }
