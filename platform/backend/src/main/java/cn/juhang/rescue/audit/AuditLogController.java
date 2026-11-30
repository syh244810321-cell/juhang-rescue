package cn.juhang.rescue.audit;

import cn.juhang.rescue.auth.WebLoginService;
import java.util.List;
import java.util.Map;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.CrossOrigin;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.RequestHeader;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;

@RestController
@CrossOrigin
@RequestMapping("/api/audit")
public class AuditLogController {
    private final AuditLogService auditLogService;
    private final WebLoginService loginService;

    public AuditLogController(AuditLogService auditLogService, WebLoginService loginService) {
        this.auditLogService = auditLogService;
        this.loginService = loginService;
    }

    /** Audit data is intentionally admin-only; ordinary roles do not need a second user directory. */
    @GetMapping
    public List<AuditLog> recent(@RequestHeader(name = "Authorization", required = false) String authorization) {
        loginService.requireAdmin(authorization);
        return auditLogService.recent();
    }

    @ExceptionHandler(WebLoginService.InvalidSessionException.class)
    @org.springframework.web.bind.annotation.ResponseStatus(HttpStatus.UNAUTHORIZED)
    Map<String, String> invalidSession() {
        return Map.of("message", "登录会话已失效，请重新登录。");
    }

    @ExceptionHandler(WebLoginService.ForbiddenException.class)
    @org.springframework.web.bind.annotation.ResponseStatus(HttpStatus.FORBIDDEN)
    Map<String, String> forbidden() {
        return Map.of("message", "当前账号没有审计查询权限。");
    }
}
