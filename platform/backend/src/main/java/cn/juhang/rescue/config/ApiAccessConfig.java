package cn.juhang.rescue.config;

import cn.juhang.rescue.auth.ApiAccessInterceptor;
import org.springframework.context.annotation.Configuration;
import org.springframework.web.servlet.config.annotation.InterceptorRegistry;
import org.springframework.web.servlet.config.annotation.WebMvcConfigurer;

@Configuration
public class ApiAccessConfig implements WebMvcConfigurer {
    private final ApiAccessInterceptor apiAccessInterceptor;

    public ApiAccessConfig(ApiAccessInterceptor apiAccessInterceptor) {
        this.apiAccessInterceptor = apiAccessInterceptor;
    }

    @Override
    public void addInterceptors(InterceptorRegistry registry) {
        registry.addInterceptor(apiAccessInterceptor).addPathPatterns("/api/**");
    }
}

