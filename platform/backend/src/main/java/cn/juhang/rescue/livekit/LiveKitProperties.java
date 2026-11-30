package cn.juhang.rescue.livekit;

import java.time.Duration;
import java.util.List;
import org.springframework.boot.context.properties.ConfigurationProperties;

@ConfigurationProperties("rescue.livekit")
public record LiveKitProperties(String url, String apiKey, String apiSecret, Duration tokenTtl, List<String> publicHosts) {
    public LiveKitProperties {
        tokenTtl = tokenTtl == null ? Duration.ofMinutes(45) : tokenTtl;
        // 允许按客户端来源回推信令地址的公网入口白名单。
        // 只列真实对外服务的主机名，本机/内网（localhost、局域网 IP）不匹配，
        // 从而继续走配置里的 url，避免本地开发时把信令推到后端自己的 HTTPS 端口。
        publicHosts = publicHosts == null || publicHosts.isEmpty()
                ? List.of("juhangrescue.duckdns.org")
                : List.copyOf(publicHosts);
    }
}
