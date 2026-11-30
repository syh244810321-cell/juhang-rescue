package cn.juhang.rescue.mqtt;

import org.springframework.boot.context.properties.ConfigurationProperties;

@ConfigurationProperties("rescue.mqtt")
public record MqttProperties(boolean enabled, String broker, String clientId, String username, String password) {}
