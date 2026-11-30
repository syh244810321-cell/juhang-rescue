package cn.juhang.rescue.auth;

import cn.juhang.rescue.livekit.MeetingPresence;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.validation.Valid;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.CrossOrigin;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.PatchMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestHeader;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.ResponseStatus;
import org.springframework.web.bind.annotation.RestController;

@RestController
@CrossOrigin
@RequestMapping("/api/auth")
public class WebLoginController {
    private final WebLoginService service;
    private final MeetingPresence presence;
    public WebLoginController(WebLoginService service, MeetingPresence presence) {
        this.service = service;
        this.presence = presence;
    }

    @PostMapping("/login")
    public WebLoginService.LoginSession login(@Valid @RequestBody LoginRequest request, HttpServletRequest httpRequest) {
        return service.login(request.username(), request.password(), httpRequest.getRemoteAddr());
    }

    @PostMapping("/register")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void register(@Valid @RequestBody RegisterRequest request) {
        service.register(request.username(), request.password());
    }

    @PostMapping("/logout")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void logout(@RequestHeader(name = "Authorization", required = false) String authorization) {
        service.logout(authorization);
    }

    /**
     * Lets the web shell verify a browser-restored session before showing the
     * command centre. Sessions are in memory, so a backend restart correctly
     * returns the user to the login screen instead of trusting stale storage.
     */
    @GetMapping("/session")
    public Map<String, Object> session(@RequestHeader(name = "Authorization", required = false) String authorization) {
        if (!service.isValid(authorization)) {
            throw new InvalidSessionException();
        }
        WebLoginService.UserProfile profile = service.profileFor(authorization);
        return Map.of("username", profile.username(), "displayName", profile.displayName(), "role", profile.role(), "valid", true);
    }

    @GetMapping("/me")
    public WebLoginService.UserProfile me(@RequestHeader(name = "Authorization", required = false) String authorization) {
        WebLoginService.UserProfile profile = service.profileFor(authorization);
        if (profile == null) throw new InvalidSessionException();
        return profile;
    }

    @GetMapping("/accounts")
    public List<Map<String, Object>> accounts(@RequestHeader(name = "Authorization", required = false) String authorization) {
        if (!service.isValid(authorization)) throw new InvalidSessionException();
        String admin = service.username();
        List<String> usernames = service.usernames();
        List<Map<String, Object>> result = new ArrayList<>(usernames.size());
        for (String username : usernames) {
            if (username.equals(admin)) continue; // 会议邀请下拉只面向业务账号，不含配置管理员
            Map<String, Object> row = new HashMap<>(2);
            row.put("username", username);
            row.put("online", presence.isOnline(username));
            result.add(row);
        }
        return result;
    }

    @GetMapping("/admin/accounts")
    public java.util.List<WebLoginService.AccountSummary> managedAccounts(@RequestHeader(name = "Authorization", required = false) String authorization) {
        return service.accountSummaries(authorization);
    }

    @PostMapping("/admin/accounts")
    @ResponseStatus(HttpStatus.CREATED)
    public WebLoginService.AccountSummary createAccount(
        @RequestHeader(name = "Authorization", required = false) String authorization,
        @Valid @RequestBody CreateAccountRequest request
    ) {
        return service.createAccount(authorization, request.username(), request.password(), request.displayName(), request.role());
    }

    @PatchMapping("/admin/accounts/{id}")
    public WebLoginService.AccountSummary updateAccount(
        @RequestHeader(name = "Authorization", required = false) String authorization,
        @PathVariable Long id,
        @Valid @RequestBody UpdateAccountRequest request
    ) {
        return service.updateAccount(authorization, id, request.displayName(), request.role(), request.enabled());
    }

    @PostMapping("/admin/accounts/{id}/reset-password")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void resetPassword(
        @RequestHeader(name = "Authorization", required = false) String authorization,
        @PathVariable Long id,
        @Valid @RequestBody ResetPasswordRequest request
    ) {
        service.resetPassword(authorization, id, request.newPassword());
    }

    @DeleteMapping("/admin/accounts/{id}")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void deleteAccount(
        @RequestHeader(name = "Authorization", required = false) String authorization,
        @PathVariable Long id
    ) {
        service.deleteAccount(authorization, id);
    }

    @PostMapping("/change-password")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void changePassword(
        @RequestHeader(name = "Authorization", required = false) String authorization,
        @Valid @RequestBody ChangePasswordRequest request
    ) {
        service.changePassword(authorization, request.currentPassword(), request.newPassword());
    }

    @ExceptionHandler(WebLoginService.InvalidCredentialsException.class)
    @ResponseStatus(HttpStatus.UNAUTHORIZED)
    Map<String, String> invalidCredentials() {
        return Map.of("message", "账号或密码不正确，请检查后重试。");
    }

    @ExceptionHandler(InvalidSessionException.class)
    @ResponseStatus(HttpStatus.UNAUTHORIZED)
    Map<String, String> invalidSession() {
        return Map.of("message", "登录会话已失效，请重新登录。");
    }

    public record LoginRequest(
        @NotBlank(message = "账号不能为空") @Size(max = 64, message = "账号长度不能超过 64 位") String username,
        @NotBlank(message = "密码不能为空") @Size(max = 128, message = "密码长度不能超过 128 位") String password
    ) { }

    public record RegisterRequest(
        @NotBlank(message = "账号不能为空") @Size(max = 64, message = "账号长度不能超过 64 位") String username,
        @NotBlank(message = "密码不能为空") @Size(max = 128, message = "密码长度不能超过 128 位") String password
    ) { }

    public record UpdateAccountRequest(
        @Size(max = 80, message = "显示名称不能超过 80 位") String displayName,
        WebUserRole role,
        Boolean enabled
    ) { }

    public record CreateAccountRequest(
        @NotBlank(message = "账号不能为空") @Size(max = 64, message = "账号长度不能超过 64 位") String username,
        @NotBlank(message = "密码不能为空") @Size(min = 8, max = 128, message = "密码长度需在 8-128 位之间") String password,
        @Size(max = 80, message = "显示名称不能超过 80 位") String displayName,
        WebUserRole role
    ) { }

    public record ResetPasswordRequest(
        @NotBlank(message = "新密码不能为空") @Size(min = 8, max = 128, message = "新密码长度需在 8-128 位之间") String newPassword
    ) { }

    public record ChangePasswordRequest(
        @NotBlank(message = "当前密码不能为空") String currentPassword,
        @NotBlank(message = "新密码不能为空") @Size(min = 8, max = 128, message = "新密码长度需在 8-128 位之间") String newPassword
    ) { }

    @ExceptionHandler(WebLoginService.UsernameExistsException.class)
    @ResponseStatus(HttpStatus.CONFLICT)
    Map<String, String> usernameExists() {
        return Map.of("message", "该账号已被注册，请更换账号名。");
    }

    @ExceptionHandler(WebLoginService.InvalidRegistrationException.class)
    @ResponseStatus(HttpStatus.BAD_REQUEST)
    Map<String, String> invalidRegistration(WebLoginService.InvalidRegistrationException ex) {
        return Map.of("message", ex.getMessage());
    }

    @ExceptionHandler(WebLoginService.InvalidSessionException.class)
    @ResponseStatus(HttpStatus.UNAUTHORIZED)
    Map<String, String> serviceInvalidSession() { return Map.of("message", "登录会话已失效，请重新登录。"); }

    @ExceptionHandler(WebLoginService.ForbiddenException.class)
    @ResponseStatus(HttpStatus.FORBIDDEN)
    Map<String, String> forbidden() { return Map.of("message", "当前账号没有账号管理权限。"); }

    @ExceptionHandler(WebLoginService.AccountNotFoundException.class)
    @ResponseStatus(HttpStatus.NOT_FOUND)
    Map<String, String> accountNotFound() { return Map.of("message", "账号不存在或已被删除。"); }

    @ExceptionHandler(WebLoginService.TooManyAttemptsException.class)
    @ResponseStatus(HttpStatus.TOO_MANY_REQUESTS)
    Map<String, String> tooManyAttempts() { return Map.of("message", "登录尝试次数过多，请 1 分钟后重试。"); }

    @ExceptionHandler(WebLoginService.TooManyIpAttemptsException.class)
    @ResponseStatus(HttpStatus.TOO_MANY_REQUESTS)
    Map<String, String> tooManyIpAttempts() { return Map.of("message", "当前来源登录失败次数过多，请稍后重试。"); }

    @ExceptionHandler(WebLoginService.ManagedAdminException.class)
    @ResponseStatus(HttpStatus.CONFLICT)
    Map<String, String> managedAdmin() { return Map.of("message", "配置管理员密码请通过 RESCUE_WEB_PASSWORD 修改并重启后端。"); }

    private static class InvalidSessionException extends RuntimeException { }
}
