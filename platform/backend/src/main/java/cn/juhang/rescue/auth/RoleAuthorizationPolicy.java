package cn.juhang.rescue.auth;

import org.springframework.stereotype.Component;

/** Central policy for authenticated browser API mutations. */
@Component
public class RoleAuthorizationPolicy {
    public boolean allows(WebUserRole role, String method, String path) {
        if (role == null) return false;
        if (role == WebUserRole.ADMIN) return true;
        if (isRead(method) || path.startsWith("/api/ai/")) return true;
        if (path.equals("/api/auth/change-password") || path.equals("/api/auth/logout")) return true;
        if (role == WebUserRole.FIELD) return "POST".equalsIgnoreCase(method)
                && (path.equals("/api/events") || path.matches("/api/dispatches/[0-9]+/feedback"));
        return commanderAllows(method, path);
    }

    private boolean commanderAllows(String method, String path) {
        if (path.startsWith("/api/auth/admin/") || path.startsWith("/api/module-catalog")) return false;
        if ("DELETE".equalsIgnoreCase(method) && (path.startsWith("/api/events/") || path.startsWith("/api/cameras/"))) return false;
        return path.startsWith("/api/events")
                || path.startsWith("/api/dispatches")
                || path.startsWith("/api/mission-context")
                || path.startsWith("/api/geofences")
                || path.startsWith("/api/guidance")
                || path.startsWith("/api/commands")
                || path.startsWith("/api/devices/")
                || path.startsWith("/api/cameras/")
                || path.startsWith("/api/wearable-bindings")
                || path.startsWith("/api/rescue-tasks");
    }

    private boolean isRead(String method) {
        return "GET".equalsIgnoreCase(method) || "HEAD".equalsIgnoreCase(method);
    }
}
