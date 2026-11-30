package cn.juhang.rescue.intercom;

import java.time.Instant;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.ConcurrentHashMap;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;

/**
 * Historical device-intercom implementation, retired from the delivery scope.
 * Creation/acceptance and peer routing are disabled; authenticated callers
 * may still end/read historical calls. Device-to-web media is independent.
 */
@Service
public class IntercomService {
    private static final long REQUEST_TTL_MS = 30_000;
    private static final long FINISHED_TTL_MS = 120_000;
    private final Map<String, Call> calls = new ConcurrentHashMap<>();
    private final Map<String, String> activePeerByDevice = new ConcurrentHashMap<>();

    public synchronized Call request(String initiatorDeviceId, String targetDeviceId) {
        requireEnabled();
        validateDevice(initiatorDeviceId); validateDevice(targetDeviceId);
        if (initiatorDeviceId.equals(targetDeviceId)) throw new InvalidCallException("不能呼叫同一台设备");
        ensureAvailable(initiatorDeviceId); ensureAvailable(targetDeviceId);
        Call call = new Call(UUID.randomUUID().toString(), initiatorDeviceId, targetDeviceId,
                CallState.RINGING, Instant.now(), null, null);
        calls.put(call.id(), call);
        return call;
    }

    public synchronized Call accept(String callId, String targetDeviceId) {
        requireEnabled();
        Call call = require(callId);
        if (!call.targetDeviceId().equals(targetDeviceId)) throw new InvalidCallException("仅被叫设备可以接听");
        if (call.state() != CallState.RINGING) throw new InvalidCallException("该呼叫已不在等待接听状态");
        if (call.createdAt().plusMillis(REQUEST_TTL_MS).isBefore(Instant.now())) {
            calls.put(call.id(), call.withState(CallState.MISSED));
            throw new InvalidCallException("呼叫已超时");
        }
        activePeerByDevice.put(call.initiatorDeviceId(), call.targetDeviceId());
        activePeerByDevice.put(call.targetDeviceId(), call.initiatorDeviceId());
        Call active = call.withState(CallState.ACTIVE); calls.put(active.id(), active);
        return active;
    }

    public synchronized Call decline(String callId, String targetDeviceId) {
        Call call = require(callId);
        if (!call.targetDeviceId().equals(targetDeviceId)) throw new InvalidCallException("仅被叫设备可以拒绝");
        if (call.state() != CallState.RINGING) throw new InvalidCallException("该呼叫已结束");
        Call declined = call.withState(CallState.DECLINED); calls.put(declined.id(), declined);
        return declined;
    }

    public synchronized Call cancel(String callId, String initiatorDeviceId) {
        Call call = require(callId);
        if (!call.initiatorDeviceId().equals(initiatorDeviceId)) throw new InvalidCallException("仅主叫设备可以取消");
        if (call.state() != CallState.RINGING) throw new InvalidCallException("对讲已接通，请从设备端结束");
        Call ended = call.withState(CallState.ENDED); calls.put(ended.id(), ended);
        return ended;
    }

    public synchronized Call end(String callId, String deviceId) {
        Call call = require(callId);
        if (!call.initiatorDeviceId().equals(deviceId) && !call.targetDeviceId().equals(deviceId)) throw new InvalidCallException("该设备不属于当前呼叫");
        activePeerByDevice.remove(call.initiatorDeviceId()); activePeerByDevice.remove(call.targetDeviceId());
        Call ended = call.withState(CallState.ENDED); calls.put(ended.id(), ended);
        return ended;
    }

    public Call find(String callId) { return require(callId); }
    public synchronized Call findForDevice(String deviceId) {
        validateDevice(deviceId);
        retireActiveCalls();
        return null;
    }
    /** Never expose a media peer after retirement, even for an old active call. */
    public synchronized String activePeerFor(String deviceId) { retireActiveCalls(); return null; }

    private void requireEnabled() {
        retireActiveCalls();
        throw new DisabledCallException();
    }

    private void retireActiveCalls() {
        activePeerByDevice.clear();
        calls.replaceAll((id, call) -> call.state() == CallState.RINGING || call.state() == CallState.ACTIVE
                ? call.withState(CallState.ENDED) : call);
    }

    @Scheduled(fixedDelay = 15_000)
    synchronized void expireCalls() {
        retireActiveCalls();
        Instant now = Instant.now();
        calls.replaceAll((id, call) -> call.state() == CallState.RINGING && call.createdAt().plusMillis(REQUEST_TTL_MS).isBefore(now) ? call.withState(CallState.MISSED) : call);
        calls.values().stream().filter(call -> call.state() != CallState.ACTIVE && call.endedAt() != null && call.endedAt().plusMillis(FINISHED_TTL_MS).isBefore(now)).map(Call::id).toList().forEach(calls::remove);
    }

    private Call require(String callId) { Call call = calls.get(callId); if (call == null) throw new InvalidCallException("未找到该呼叫"); return call; }
    private void ensureAvailable(String deviceId) { if (findForDevice(deviceId) != null) throw new InvalidCallException("设备正在另一场对讲中"); }
    private void validateDevice(String deviceId) { if (deviceId == null || !deviceId.matches("[A-Za-z0-9_.-]{1,64}")) throw new InvalidCallException("设备编号无效"); }

    public enum CallState { RINGING, ACTIVE, DECLINED, MISSED, ENDED }
    public record Call(String id, String initiatorDeviceId, String targetDeviceId, CallState state, Instant createdAt, Instant acceptedAt, Instant endedAt) {
        Call withState(CallState next) { Instant now = Instant.now(); return new Call(id, initiatorDeviceId, targetDeviceId, next, createdAt, next == CallState.ACTIVE ? now : acceptedAt, (next == CallState.ENDED || next == CallState.DECLINED || next == CallState.MISSED) ? now : endedAt); }
    }
    public static class InvalidCallException extends RuntimeException { public InvalidCallException(String message) { super(message); } }
    public static class DisabledCallException extends RuntimeException {
        public DisabledCallException() { super("设备间通话已停用，请使用设备与网站通信"); }
    }
}
