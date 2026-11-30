package cn.juhang.rescue.livekit;

import java.util.Collections;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ConcurrentMap;
import org.springframework.stereotype.Component;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

/**
 * 会议在线状态中心。
 *
 * 维护所有已建立 SSE 会议邀请订阅连接的用户，为「邀请人员」列表提供在线标记，
 * 同时让 LiveKitController 统一读写，避免多份 emitter 副本不同步。
 */
@Component
public class MeetingPresence {
    private final ConcurrentMap<String, SseEmitter> emitters = new ConcurrentHashMap<>();

    public SseEmitter get(String username) {
        return emitters.get(username);
    }

    /**
     * 注册或替换某用户的 SSE 连接，返回旧连接（若有）。
     */
    public SseEmitter put(String username, SseEmitter emitter) {
        return emitters.put(username, emitter);
    }

    /**
     * 仅在传入的 emitter 仍是当前保存值时才移除，避免误删用户重连后的新连接。
     */
    public boolean remove(String username, SseEmitter emitter) {
        return emitters.remove(username, emitter);
    }

    /**
     * 返回当前在线（SSE 订阅中）的用户名集合，只读快照。
     */
    public Set<String> onlineUsernames() {
        return Collections.unmodifiableSet(Set.copyOf(emitters.keySet()));
    }

    public boolean isOnline(String username) {
        return username != null && emitters.containsKey(username);
    }
}
