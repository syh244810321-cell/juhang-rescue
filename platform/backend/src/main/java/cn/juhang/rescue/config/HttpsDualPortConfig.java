package cn.juhang.rescue.config;

import org.apache.catalina.connector.Connector;
import org.springframework.beans.factory.annotation.Value;
import org.springframework.boot.web.embedded.tomcat.TomcatServletWebServerFactory;
import org.springframework.boot.web.servlet.server.ServletWebServerFactory;
import org.springframework.context.annotation.Bean;
import org.springframework.context.annotation.Configuration;

/**
 * 本地联调 HTTPS 支持：主端口走 https（server.port + server.ssl 由 Spring Boot 自动建），
 * 这里额外补一个 http Connector，保留原有 http 端口，避免破坏网页端/现有 http 访问。
 * App 真机加载房间页需安全上下文（HTTPS 或 localhost），故房间页改用 https 端口。
 */
@Configuration
public class HttpsDualPortConfig {

    @Value("${https.plain-port:8080}")
    private int plainPort;

    @Bean
    public ServletWebServerFactory servletContainer() {
        TomcatServletWebServerFactory tomcat = new TomcatServletWebServerFactory();
        tomcat.addAdditionalTomcatConnectors(createHttpConnector());
        return tomcat;
    }

    private Connector createHttpConnector() {
        Connector connector = new Connector(TomcatServletWebServerFactory.DEFAULT_PROTOCOL);
        connector.setScheme("http");
        connector.setPort(plainPort);
        connector.setSecure(false);
        return connector;
    }
}
