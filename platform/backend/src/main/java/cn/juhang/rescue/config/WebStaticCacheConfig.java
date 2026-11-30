package cn.juhang.rescue.config;

import org.springframework.context.annotation.Configuration;
import org.springframework.web.servlet.config.annotation.ResourceHandlerRegistry;
import org.springframework.web.servlet.config.annotation.WebMvcConfigurer;
import org.springframework.web.servlet.resource.EncodedResourceResolver;
import org.springframework.web.servlet.resource.PathResourceResolver;

/**
 * 禁止浏览器缓存前端静态资源（index.html / JS / CSS）。
 * 项目采用后端 Spring Boot 单体托管前端，每次前端重新 build 后必须让浏览器立即拉取最新资源，
 * 否则用户会一直看到旧页面。Vite 已对 JS/CSS 文件名加 hash，但 index.html 本身仍可能被浏览器缓存，
 * 导致它继续引用旧的 JS/CSS。此处统一对所有 static 资源返回 no-cache 头。
 */
@Configuration
public class WebStaticCacheConfig implements WebMvcConfigurer {

    @Override
    public void addResourceHandlers(ResourceHandlerRegistry registry) {
        registry.addResourceHandler("/**")
                .addResourceLocations("classpath:/static/")
                .setCachePeriod(0)
                .resourceChain(true)
                .addResolver(new EncodedResourceResolver())
                .addResolver(new PathResourceResolver());
    }
}
