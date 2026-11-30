package cn.juhang.rescue.auth;

import cn.juhang.rescue.audit.AuditLogService;
import cn.juhang.rescue.voice.VoiceProperties;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import java.io.IOException;
import org.springframework.stereotype.Component;
import org.springframework.web.servlet.HandlerInterceptor;

/**
 * Establishes the API boundary for browser and legacy device requests.
 * Browser business APIs require a valid web session and role. Endpoints
 * that already perform their own mixed web/device authentication are allowed
 * through. Legacy HTTP firmware routes verify the shared relay device token.
 */
@Component
public class ApiAccessInterceptor implements HandlerInterceptor {
    private final WebLoginService loginService;
    private final RoleAuthorizationPolicy rolePolicy;
    private final AuditLogService auditLogService;
    private final VoiceProperties voiceProperties;

    public ApiAccessInterceptor(WebLoginService loginService, RoleAuthorizationPolicy rolePolicy,
                                AuditLogService auditLogService, VoiceProperties voiceProperties) {
        this.loginService = loginService;
        this.rolePolicy = rolePolicy;
        this.auditLogService = auditLogService;
        this.voiceProperties = voiceProperties;
    }

    @Override
    public boolean preHandle(HttpServletRequest request, HttpServletResponse response, Object handler)
            throws IOException {
        String method = request.getMethod();
        String path = request.getRequestURI();

        if ("OPTIONS".equalsIgnoreCase(method)
                || hasControllerLevelAuthentication(method, path)) {
            return true;
        }

        if (isLegacyDeviceEndpoint(method, path)) {
            // 同一路径也可能被浏览器端调用（如设备管理页读取导航目标）：有效会话优先放行。
            if (loginService.isValid(request.getHeader("Authorization"))) {
                return true;
            }
            // 未配置共享设备凭证时放行：与引入本拦截器之前的行为保持一致。否则未携带
            // X-Device-Token 的固件会整体失联（遥测 / 命令轮询 / 命令回执 / 导航 / 自检全部 401）。
            if (!hasDeviceToken()) {
                return true;
            }
            if (DeviceTokenVerifier.matches(voiceProperties.deviceToken(), request.getHeader("X-Device-Token"))) {
                return true;
            }
            writeError(response, HttpServletResponse.SC_UNAUTHORIZED, "设备凭证无效或未配置");
            return false;
        }

        String authorization = request.getHeader("Authorization");
        if (loginService.isValid(authorization)) {
            if (rolePolicy.allows(loginService.roleFor(authorization), method, path)) return true;
            auditLogService.record(loginService.usernameFor(authorization), "ACCESS_DENIED", "HTTP",
                    method + " " + path, "DENIED", "角色不允许执行该操作");
            writeError(response, HttpServletResponse.SC_FORBIDDEN, "当前账号没有执行该操作的权限");
            return false;
        }

        if (isControllerDeviceEndpoint(method, path)) return true;

        writeError(response, HttpServletResponse.SC_UNAUTHORIZED, "登录会话无效或已过期");
        return false;
    }

    private void writeError(HttpServletResponse response, int status, String message) throws IOException {
        response.setStatus(status);
        response.setCharacterEncoding("UTF-8");
        response.setContentType("application/json");
        response.getWriter().write("{\"message\":\"" + message + "\"}");
    }

    private boolean hasDeviceToken() {
        String token = voiceProperties.deviceToken();
        return token != null && !token.isBlank();
    }

    private boolean hasControllerLevelAuthentication(String method, String path) {
        return path.startsWith("/api/auth/")
                || path.startsWith("/api/livekit/")
                || path.startsWith("/api/edge-media/")
                || path.startsWith("/api/intercom/")
                || path.equals("/api/text-turn")
                || path.equals("/api/tts")
                || path.equals("/api/text-voice")
                || path.equals("/api/voice-turn")
                || path.startsWith("/api/tts-out/")
                || ("POST".equalsIgnoreCase(method) && path.matches("/api/cameras/[^/]+/snapshots"))
                || ("GET".equalsIgnoreCase(method) && path.equals("/api/mission-context"));
    }

    private boolean isControllerDeviceEndpoint(String method, String path) {
        return "POST".equalsIgnoreCase(method)
                && (path.equals("/api/events") || path.equals("/api/events/sos"));
    }

    /**
     * Direct HTTP firmware paths using the relay device credential. Keep
     * routing exact so a token cannot open nearby browser-only API paths.
     *
     * <p>{@code GET /api/devices/{deviceId}/navigation} 是固件拉取导航目标的路径，
     * 与浏览器端共用同一路由；它必须落在设备侧这一组，否则未携带会话的固件拿不到目标。
     */
    private boolean isLegacyDeviceEndpoint(String method, String path) {
        if ("POST".equalsIgnoreCase(method)) {
            return path.equals("/api/telemetry")
                    || path.equals("/api/commands/ack")
                    || path.equals("/api/sheb");
        }
        return "GET".equalsIgnoreCase(method)
                && (path.matches("/api/commands/pending/[^/]+")
                    || path.matches("/api/devices/[^/]+/navigation"));
    }
}
