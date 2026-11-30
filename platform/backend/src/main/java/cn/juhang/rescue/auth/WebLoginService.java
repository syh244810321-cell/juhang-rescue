package cn.juhang.rescue.auth;

import cn.juhang.rescue.audit.AuditLogService;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.security.SecureRandom;
import java.time.Duration;
import java.time.OffsetDateTime;
import java.time.Instant;
import java.util.Base64;
import java.util.Map;
import java.util.Optional;
import java.util.List;
import java.util.ArrayList;
import java.util.concurrent.ConcurrentHashMap;
import org.springframework.security.crypto.bcrypt.BCryptPasswordEncoder;
import org.springframework.security.crypto.password.PasswordEncoder;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class WebLoginService {
    private static final int MAX_FAILED_ATTEMPTS = 5;
    private static final long LOCK_SECONDS = 60;
    private static final int IP_LOGIN_LOCK_STRIPES = 1024;
    private final WebLoginProperties properties;
    private final WebUserRepository userRepository;
    private final AuditLogService auditLogService;
    private final PasswordEncoder passwordEncoder = new BCryptPasswordEncoder(11);
    private final SecureRandom secureRandom = new SecureRandom();
    private final Map<String, OffsetDateTime> sessions = new ConcurrentHashMap<>();
    private final Map<String, String> sessionUsers = new ConcurrentHashMap<>();
    private final Map<String, FailedAttempt> failedAttempts = new ConcurrentHashMap<>();
    private final Map<String, List<OffsetDateTime>> ipFailedAttempts = new ConcurrentHashMap<>();
    private final Object[] ipLoginLocks;

    public WebLoginService(WebLoginProperties properties, WebUserRepository userRepository,
                           AuditLogService auditLogService) {
        this.properties = properties;
        this.userRepository = userRepository;
        this.auditLogService = auditLogService;
        this.ipLoginLocks = new Object[IP_LOGIN_LOCK_STRIPES];
        for (int i = 0; i < ipLoginLocks.length; i++) ipLoginLocks[i] = new Object();
    }

    @Transactional
    public LoginSession login(String rawUsername, String password) {
        return login(rawUsername, password, null);
    }

    @Transactional
    public LoginSession login(String rawUsername, String password, String clientAddress) {
        String username = normalizeUsername(rawUsername);
        if (clientAddress == null || clientAddress.isBlank()) {
            return authenticate(username, password, null);
        }
        // Serialize a source's limit check, credential verification, and failure
        // record so parallel requests cannot race through the same allowance.
        // Fixed stripes bound memory even if requests arrive from many addresses.
        Object lock = ipLoginLocks[Math.floorMod(clientAddress.hashCode(), ipLoginLocks.length)];
        synchronized (lock) {
            return authenticate(username, password, clientAddress);
        }
    }

    private LoginSession authenticate(String username, String password, String clientAddress) {
        ensureIpNotLimited(clientAddress);
        ensureNotLocked(username);
        if (matches(properties.getUsername(), username) && matches(properties.getPassword(), password)) {
            failedAttempts.remove(username);
            return createSession(username, username, WebUserRole.ADMIN);
        }
        Optional<WebUser> found = userRepository.findByUsername(username);
        if (found.isEmpty() || !found.get().isEnabled() || !verifyPassword(password, found.get().getPasswordHash())) {
            recordFailedAttempt(username);
            recordIpFailedAttempt(clientAddress);
            throw new InvalidCredentialsException();
        }
        WebUser user = found.get();
        if (isLegacyHash(user.getPasswordHash())) user.setPasswordHash(passwordEncoder.encode(password));
        user.setLastLoginAt(Instant.now());
        userRepository.save(user);
        failedAttempts.remove(username);
        return createSession(user.getUsername(), user.getDisplayName(), user.getRole());
    }

    /** 公开注册默认创建现场队员账号；角色与状态由管理员后续调整。 */
    @Transactional
    public void register(String rawUsername, String password) {
        String username = normalizeUsername(rawUsername);
        validateUsername(username);
        validatePassword(password);
        if (matches(properties.getUsername(), username) || userRepository.existsByUsername(username)) {
            throw new UsernameExistsException();
        }
        userRepository.save(new WebUser(username, passwordEncoder.encode(password)));
        auditLogService.record(username, "ACCOUNT_REGISTERED", "ACCOUNT", username, "SUCCESS", "公开注册现场队员账号");
    }

    public boolean isValid(String authorization) {
        String token = bearerToken(authorization);
        if (token == null) return false;
        OffsetDateTime expiresAt = sessions.get(token);
        if (expiresAt == null || !expiresAt.isAfter(OffsetDateTime.now())) { removeSession(token); return false; }
        String username = sessionUsers.get(token);
        if (username == null) { removeSession(token); return false; }
        if (matches(properties.getUsername(), username)) return true;
        boolean enabled = userRepository.findByUsername(username).map(WebUser::isEnabled).orElse(false);
        if (!enabled) removeSession(token);
        return enabled;
    }

    public String username() { return properties.getUsername(); }

    public List<String> usernames() {
        return java.util.stream.Stream.concat(java.util.stream.Stream.of(properties.getUsername()), userRepository.findAll().stream().filter(WebUser::isEnabled).map(WebUser::getUsername))
                .distinct().sorted().toList();
    }

    /** The current deployment has one configured web account; returning it only
     * after token validation keeps persisted AI records scoped to a valid login. */
    public String usernameFor(String authorization) {
        String token = bearerToken(authorization);
        return token != null && isValid(authorization) ? sessionUsers.get(token) : null;
    }

    public WebUserRole roleFor(String authorization) {
        String username = usernameFor(authorization);
        if (username == null) return null;
        if (matches(properties.getUsername(), username)) return WebUserRole.ADMIN;
        return userRepository.findByUsername(username).map(WebUser::getRole).orElse(null);
    }

    public UserProfile profileFor(String authorization) {
        String username = usernameFor(authorization);
        if (username == null) return null;
        if (matches(properties.getUsername(), username)) {
            return new UserProfile(username, username, WebUserRole.ADMIN, true, true);
        }
        return userRepository.findByUsername(username)
            .map(user -> new UserProfile(user.getUsername(), user.getDisplayName(), user.getRole(), user.isEnabled(), false))
            .orElse(null);
    }

    public boolean isAdmin(String authorization) { return roleFor(authorization) == WebUserRole.ADMIN; }

    public void requireAdmin(String authorization) {
        if (!isValid(authorization)) throw new InvalidSessionException();
        if (!isAdmin(authorization)) throw new ForbiddenException();
    }

    public List<AccountSummary> accountSummaries(String authorization) {
        requireAdmin(authorization);
        List<AccountSummary> rows = new java.util.ArrayList<>();
        rows.add(new AccountSummary(null, properties.getUsername(), properties.getUsername(), WebUserRole.ADMIN, true, null, null, false));
        userRepository.findAll().stream()
            .sorted(java.util.Comparator.comparing(WebUser::getCreatedAt).reversed())
            .map(this::toSummary)
            .forEach(rows::add);
        return rows;
    }

    @Transactional
    public AccountSummary createAccount(String authorization, String rawUsername, String password, String displayName, WebUserRole role) {
        requireAdmin(authorization);
        String username = normalizeUsername(rawUsername);
        validateUsername(username);
        validatePassword(password);
        if (matches(properties.getUsername(), username) || userRepository.existsByUsername(username)) throw new UsernameExistsException();
        WebUser user = new WebUser(username, passwordEncoder.encode(password));
        if (displayName != null && !displayName.isBlank()) {
            String normalized = displayName.trim();
            if (normalized.length() > 80) throw new InvalidRegistrationException("显示名称不能超过 80 位");
            user.setDisplayName(normalized);
        }
        user.setRole(role == null ? WebUserRole.FIELD : role);
        WebUser saved = userRepository.save(user);
        auditLogService.record(actor(authorization), "ACCOUNT_CREATED", "ACCOUNT", saved.getUsername(), "SUCCESS",
                "创建账号，角色：" + saved.getRole());
        return toSummary(saved);
    }

    @Transactional
    public AccountSummary updateAccount(String authorization, Long id, String displayName, WebUserRole role, Boolean enabled) {
        requireAdmin(authorization);
        WebUser user = findAccount(id);
        if (displayName != null) {
            String normalized = displayName.trim();
            if (normalized.length() > 80) throw new InvalidRegistrationException("显示名称不能超过 80 位");
            user.setDisplayName(normalized.isBlank() ? null : normalized);
        }
        if (role != null) user.setRole(role);
        if (enabled != null) {
            user.setEnabled(enabled);
            if (!enabled) revokeSessionsFor(user.getUsername());
        }
        WebUser saved = userRepository.save(user);
        auditLogService.record(actor(authorization), "ACCOUNT_UPDATED", "ACCOUNT", saved.getUsername(), "SUCCESS",
                "更新账号资料、角色或启用状态");
        return toSummary(saved);
    }

    @Transactional
    public void resetPassword(String authorization, Long id, String newPassword) {
        requireAdmin(authorization);
        validatePassword(newPassword);
        WebUser user = findAccount(id);
        user.setPasswordHash(passwordEncoder.encode(newPassword));
        userRepository.save(user);
        revokeSessionsFor(user.getUsername());
        auditLogService.record(actor(authorization), "ACCOUNT_PASSWORD_RESET", "ACCOUNT", user.getUsername(), "SUCCESS",
                "管理员重置账号密码并使既有会话失效");
    }

    @Transactional
    public void deleteAccount(String authorization, Long id) {
        requireAdmin(authorization);
        WebUser user = findAccount(id);
        revokeSessionsFor(user.getUsername());
        userRepository.delete(user);
        auditLogService.record(actor(authorization), "ACCOUNT_DELETED", "ACCOUNT", user.getUsername(), "SUCCESS", "删除业务账号");
    }

    @Transactional
    public void changePassword(String authorization, String currentPassword, String newPassword) {
        String username = usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        if (matches(properties.getUsername(), username)) throw new ManagedAdminException();
        validatePassword(newPassword);
        WebUser user = userRepository.findByUsername(username).orElseThrow(AccountNotFoundException::new);
        if (!verifyPassword(currentPassword, user.getPasswordHash())) throw new InvalidCredentialsException();
        user.setPasswordHash(passwordEncoder.encode(newPassword));
        userRepository.save(user);
        revokeSessionsFor(username);
        auditLogService.record(username, "ACCOUNT_PASSWORD_CHANGED", "ACCOUNT", username, "SUCCESS",
                "用户主动修改密码并使既有会话失效");
    }

    public void logout(String authorization) {
        String token = bearerToken(authorization);
        if (token != null) removeSession(token);
    }

    @Scheduled(fixedDelay = 600_000)
    void removeExpiredSessions() {
        OffsetDateTime now = OffsetDateTime.now();
        sessions.entrySet().removeIf(entry -> !entry.getValue().isAfter(now));
        sessionUsers.keySet().removeIf(token -> !sessions.containsKey(token));
        failedAttempts.entrySet().removeIf(entry -> entry.getValue().lastFailedAt().plusSeconds(LOCK_SECONDS * 2).isBefore(now));
        ipFailedAttempts.forEach((address, attempts) -> {
            synchronized (attempts) {
                pruneIpAttempts(attempts, now);
                if (attempts.isEmpty()) ipFailedAttempts.remove(address, attempts);
            }
        });
    }

    private LoginSession createSession(String username, String displayName, WebUserRole role) {
        OffsetDateTime expiresAt = OffsetDateTime.now().plus(properties.getSessionTtl());
        String token = nextToken();
        sessions.put(token, expiresAt);
        sessionUsers.put(token, username);
        return new LoginSession(token, username, displayName, role, expiresAt);
    }

    private AccountSummary toSummary(WebUser user) {
        return new AccountSummary(user.getId(), user.getUsername(), user.getDisplayName(), user.getRole(), user.isEnabled(), user.getCreatedAt(), user.getLastLoginAt(), true);
    }

    private WebUser findAccount(Long id) {
        if (id == null) throw new AccountNotFoundException();
        return userRepository.findById(id).orElseThrow(AccountNotFoundException::new);
    }

    private String actor(String authorization) {
        String username = usernameFor(authorization);
        return username == null ? "SYSTEM" : username;
    }

    private void revokeSessionsFor(String username) {
        sessionUsers.entrySet().removeIf(entry -> {
            boolean matched = matches(username, entry.getValue());
            if (matched) sessions.remove(entry.getKey());
            return matched;
        });
    }

    private void removeSession(String token) {
        sessions.remove(token);
        sessionUsers.remove(token);
    }

    private String normalizeUsername(String username) { return username == null ? "" : username.trim(); }

    private void validateUsername(String username) {
        if (username.isBlank() || username.length() > 64) throw new InvalidRegistrationException("账号长度需在 1-64 位之间");
        if (!username.matches("[A-Za-z0-9_.@\\-\\u4e00-\\u9fa5]+")) throw new InvalidRegistrationException("账号仅支持中英文、数字及 . _ - @");
    }

    private void validatePassword(String password) {
        if (password == null || password.length() < 8 || password.length() > 128) throw new InvalidRegistrationException("密码长度需在 8-128 位之间");
    }

    private void ensureNotLocked(String username) {
        FailedAttempt failed = failedAttempts.get(username);
        if (failed != null && failed.count() >= MAX_FAILED_ATTEMPTS && failed.lastFailedAt().plusSeconds(LOCK_SECONDS).isAfter(OffsetDateTime.now())) {
            throw new TooManyAttemptsException();
        }
    }

    private void recordFailedAttempt(String username) {
        OffsetDateTime now = OffsetDateTime.now();
        failedAttempts.compute(username, (key, old) -> old == null || old.lastFailedAt().plusSeconds(LOCK_SECONDS).isBefore(now)
            ? new FailedAttempt(1, now)
            : new FailedAttempt(old.count() + 1, now));
    }

    private void ensureIpNotLimited(String clientAddress) {
        if (clientAddress == null || clientAddress.isBlank()) return;
        List<OffsetDateTime> attempts = ipFailedAttempts.get(clientAddress);
        if (attempts == null) return;
        OffsetDateTime now = OffsetDateTime.now();
        synchronized (attempts) {
            pruneIpAttempts(attempts, now);
            if (attempts.size() >= Math.max(1, properties.getIpMaxFailedAttempts())) {
                throw new TooManyIpAttemptsException();
            }
        }
    }

    private void recordIpFailedAttempt(String clientAddress) {
        if (clientAddress == null || clientAddress.isBlank()) return;
        List<OffsetDateTime> attempts = ipFailedAttempts.computeIfAbsent(clientAddress, ignored -> new ArrayList<>());
        synchronized (attempts) {
            OffsetDateTime now = OffsetDateTime.now();
            pruneIpAttempts(attempts, now);
            attempts.add(now);
        }
    }

    private void pruneIpAttempts(List<OffsetDateTime> attempts, OffsetDateTime now) {
        Duration window = properties.getIpWindow() == null ? Duration.ofMinutes(1) : properties.getIpWindow();
        OffsetDateTime threshold = now.minus(window.isNegative() || window.isZero() ? Duration.ofMinutes(1) : window);
        attempts.removeIf(time -> time == null || !time.isAfter(threshold));
    }

    private String nextToken() {
        byte[] bytes = new byte[32];
        secureRandom.nextBytes(bytes);
        return Base64.getUrlEncoder().withoutPadding().encodeToString(bytes);
    }

    private boolean matches(String expected, String actual) {
        if (expected == null || actual == null) return false;
        return MessageDigest.isEqual(expected.getBytes(StandardCharsets.UTF_8), actual.getBytes(StandardCharsets.UTF_8));
    }

    private String bearerToken(String authorization) {
        if (authorization == null || !authorization.startsWith("Bearer ")) return null;
        String token = authorization.substring("Bearer ".length()).trim();
        return token.isEmpty() ? null : token;
    }

    private boolean verifyPassword(String password, String stored) {
        if (password == null || stored == null) return false;
        if (stored.startsWith("$2")) return passwordEncoder.matches(password, stored);
        int sep = stored.indexOf('$');
        if (sep <= 0 || sep >= stored.length() - 1) return false;
        byte[] salt = fromHex(stored.substring(0, sep));
        byte[] hash = fromHex(stored.substring(sep + 1));
        if (salt == null || hash == null) return false;
        byte[] calc = sha256(salt, password);
        return MessageDigest.isEqual(hash, calc);
    }

    private boolean isLegacyHash(String stored) { return stored != null && stored.contains("$") && !stored.startsWith("$2"); }

    private byte[] sha256(byte[] salt, String password) {
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            md.update(salt);
            md.update(password.getBytes(StandardCharsets.UTF_8));
            return md.digest();
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }

    private static byte[] fromHex(String hex) {
        if (hex.length() % 2 != 0) return null;
        byte[] out = new byte[hex.length() / 2];
        for (int i = 0; i < out.length; i++) {
            try {
                out[i] = (byte) Integer.parseInt(hex.substring(i * 2, i * 2 + 2), 16);
            } catch (NumberFormatException e) {
                return null;
            }
        }
        return out;
    }

    private record FailedAttempt(int count, OffsetDateTime lastFailedAt) { }
    public record LoginSession(String token, String username, String displayName, WebUserRole role, OffsetDateTime expiresAt) { }
    public record UserProfile(String username, String displayName, WebUserRole role, boolean enabled, boolean managedByEnvironment) { }
    public record AccountSummary(Long id, String username, String displayName, WebUserRole role, boolean enabled, Instant createdAt, Instant lastLoginAt, boolean editable) { }
    public static class InvalidCredentialsException extends RuntimeException { }
    public static class UsernameExistsException extends RuntimeException { }
    public static class InvalidSessionException extends RuntimeException { }
    public static class ForbiddenException extends RuntimeException { }
    public static class AccountNotFoundException extends RuntimeException { }
    public static class TooManyAttemptsException extends RuntimeException { }
    public static class TooManyIpAttemptsException extends RuntimeException { }
    public static class ManagedAdminException extends RuntimeException { }
    public static class InvalidRegistrationException extends RuntimeException {
        public InvalidRegistrationException(String message) { super(message); }
    }
}
