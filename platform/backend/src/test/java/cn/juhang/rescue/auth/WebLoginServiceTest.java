package cn.juhang.rescue.auth;

import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

import java.util.ArrayList;
import java.util.List;
import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;

@SpringBootTest(properties = {
    "rescue.web-login.username=operator",
    "rescue.web-login.password=operator-pass",
    "rescue.web-login.session-ttl=30m"
})
class WebLoginServiceTest {
    @Autowired private WebLoginService service;
    @Autowired private cn.juhang.rescue.audit.AuditLogRepository auditLogRepository;

    @Test
    void issuesAndValidatesSessionToken() {
        WebLoginService.LoginSession session = service.login("operator", "operator-pass");
        assertTrue(service.isValid("Bearer " + session.token()));
        service.logout("Bearer " + session.token());
        assertFalse(service.isValid("Bearer " + session.token()));
    }

    @Test
    void rejectsWrongPassword() {
        assertThrows(WebLoginService.InvalidCredentialsException.class, () -> service.login("operator", "wrong"));
    }

    @Test
    void recordsAdminAccountMutation() {
        WebLoginService.LoginSession session = service.login("operator", "operator-pass");
        String username = "audit-account-" + UUID.randomUUID().toString().substring(0, 8);
        service.createAccount("Bearer " + session.token(), username, "audit-pass-123", "审计测试账号", WebUserRole.FIELD);

        assertTrue(auditLogRepository.findTop200ByOrderByCreatedAtDesc().stream()
                .anyMatch(log -> "ACCOUNT_CREATED".equals(log.getAction()) && username.equals(log.getTargetId())
                        && "operator".equals(log.getActor())));
        assertEquals("SUCCESS", auditLogRepository.findTop200ByOrderByCreatedAtDesc().stream()
                .filter(log -> "ACCOUNT_CREATED".equals(log.getAction()) && username.equals(log.getTargetId()))
                .findFirst().orElseThrow().getResult());
    }

    @Test
    void disablingAccountRevokesExistingSession() {
        WebLoginService.LoginSession admin = service.login("operator", "operator-pass");
        String username = "disabled-account-" + UUID.randomUUID().toString().substring(0, 8);
        WebLoginService.AccountSummary created = service.createAccount("Bearer " + admin.token(), username,
                "disable-pass-123", "待停用账号", WebUserRole.FIELD);
        WebLoginService.LoginSession user = service.login(username, "disable-pass-123");
        assertTrue(service.isValid("Bearer " + user.token()));

        service.updateAccount("Bearer " + admin.token(), created.id(), null, null, false);

        assertFalse(service.isValid("Bearer " + user.token()));
    }

    @Test
    void locksAnAccountAfterRepeatedFailedLogins() {
        String username = "locked-account-" + UUID.randomUUID().toString().substring(0, 8);
        for (int attempt = 0; attempt < 5; attempt++) {
            assertThrows(WebLoginService.InvalidCredentialsException.class, () -> service.login(username, "wrong-pass"));
        }
        assertThrows(WebLoginService.TooManyAttemptsException.class, () -> service.login(username, "wrong-pass"));
    }

    @Test
    void limitsFailedLoginsByClientAddress() {
        String clientAddress = "198.51.100." + (10 + (int) (Math.random() * 200));
        for (int attempt = 0; attempt < 30; attempt++) {
            String username = "ip-limit-" + UUID.randomUUID().toString().substring(0, 8);
            assertThrows(WebLoginService.InvalidCredentialsException.class,
                    () -> service.login(username, "wrong-pass", clientAddress));
        }
        assertThrows(WebLoginService.TooManyIpAttemptsException.class,
                () -> service.login("another-user", "wrong-pass", clientAddress));
    }

    @Test
    void concurrentFailuresCannotRacePastClientAddressLimit() throws Exception {
        String clientAddress = "2001:db8::" + UUID.randomUUID();
        for (int attempt = 0; attempt < 29; attempt++) {
            String username = "ip-race-prime-" + UUID.randomUUID().toString().substring(0, 8);
            assertThrows(WebLoginService.InvalidCredentialsException.class,
                    () -> service.login(username, "wrong-pass", clientAddress));
        }

        int concurrentAttempts = 8;
        ExecutorService executor = Executors.newFixedThreadPool(concurrentAttempts);
        CountDownLatch ready = new CountDownLatch(concurrentAttempts);
        CountDownLatch start = new CountDownLatch(1);
        List<Future<String>> attempts = new ArrayList<>();
        try {
            for (int i = 0; i < concurrentAttempts; i++) {
                String username = "ip-race-" + UUID.randomUUID().toString().substring(0, 8);
                attempts.add(executor.submit(() -> {
                    ready.countDown();
                    if (!start.await(5, TimeUnit.SECONDS)) throw new IllegalStateException("login race did not start");
                    try {
                        service.login(username, "wrong-pass", clientAddress);
                        return "unexpected-success";
                    } catch (WebLoginService.InvalidCredentialsException e) {
                        return "invalid-credentials";
                    } catch (WebLoginService.TooManyIpAttemptsException e) {
                        return "rate-limited";
                    }
                }));
            }
            assertTrue(ready.await(5, TimeUnit.SECONDS));
            start.countDown();

            int invalidCredentials = 0;
            int rateLimited = 0;
            for (Future<String> attempt : attempts) {
                String result = attempt.get(20, TimeUnit.SECONDS);
                if ("invalid-credentials".equals(result)) invalidCredentials++;
                else if ("rate-limited".equals(result)) rateLimited++;
                else throw new AssertionError("Unexpected login result: " + result);
            }
            assertEquals(1, invalidCredentials);
            assertEquals(concurrentAttempts - 1, rateLimited);
        } finally {
            start.countDown();
            executor.shutdownNow();
        }
    }
}
