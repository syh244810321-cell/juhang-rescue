package cn.juhang.rescue.auth;

import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;

/** Shared constant-time comparison for credentials carried by device requests. */
public final class DeviceTokenVerifier {
    private DeviceTokenVerifier() { }

    public static boolean matches(String configuredToken, String suppliedToken) {
        if (configuredToken == null || configuredToken.isBlank()
                || suppliedToken == null || suppliedToken.isBlank()) {
            return false;
        }
        return MessageDigest.isEqual(
                configuredToken.getBytes(StandardCharsets.UTF_8),
                suppliedToken.getBytes(StandardCharsets.UTF_8));
    }
}
