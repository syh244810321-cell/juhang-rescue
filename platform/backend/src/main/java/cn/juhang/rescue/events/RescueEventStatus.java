package cn.juhang.rescue.events;

import java.util.EnumSet;
import java.util.List;
import java.util.Set;

/**
 * Authoritative lifecycle for rescue events.
 *
 * <p>The database keeps the status as text for compatibility with the current
 * schema, while all writes pass through this enum so unsupported values and
 * backwards transitions cannot be persisted.</p>
 */
public enum RescueEventStatus {
    OPEN,
    ACKNOWLEDGED,
    DISPATCHED,
    IN_PROGRESS,
    RESOLVED,
    FALSE_ALARM,
    CANCELLED;

    private static final Set<RescueEventStatus> TERMINAL =
            EnumSet.of(RESOLVED, FALSE_ALARM, CANCELLED);

    public boolean isTerminal() {
        return TERMINAL.contains(this);
    }

    /**
     * Same-state transitions are accepted to make retries idempotent. Direct
     * resolution from OPEN/ACKNOWLEDGED is intentionally retained for the
     * existing mobile client and device-side SOS cancellation flow.
     */
    public boolean canTransitionTo(RescueEventStatus target) {
        if (target == null) return false;
        if (this == target) return true;
        return switch (this) {
            case OPEN -> target == ACKNOWLEDGED || target == RESOLVED
                    || target == FALSE_ALARM || target == CANCELLED;
            case ACKNOWLEDGED -> target == DISPATCHED || target == IN_PROGRESS
                    || target == RESOLVED || target == FALSE_ALARM || target == CANCELLED;
            case DISPATCHED -> target == IN_PROGRESS || target == RESOLVED || target == CANCELLED;
            case IN_PROGRESS -> target == RESOLVED || target == CANCELLED;
            case RESOLVED, FALSE_ALARM, CANCELLED -> false;
        };
    }

    public static boolean isTerminal(String value) {
        if (value == null) return false;
        try {
            return valueOf(value).isTerminal();
        } catch (IllegalArgumentException ignored) {
            return false;
        }
    }

    public static List<String> terminalNames() {
        return TERMINAL.stream().map(Enum::name).toList();
    }
}
