package cn.juhang.rescue.livekit;

import cn.juhang.rescue.auth.WebLoginService;
import io.livekit.server.AccessToken;
import io.livekit.server.CanPublish;
import io.livekit.server.CanPublishData;
import io.livekit.server.CanSubscribe;
import io.livekit.server.RoomJoin;
import io.livekit.server.RoomName;
import io.livekit.server.RoomServiceClient;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.validation.Valid;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Pattern;
import java.util.Map;
import java.util.HashMap;
import java.util.List;
import java.util.LinkedHashSet;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.TimeUnit;
import java.time.OffsetDateTime;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ConcurrentMap;
import org.springframework.http.HttpStatus;
import org.springframework.http.MediaType;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;
import org.springframework.web.bind.annotation.CrossOrigin;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestHeader;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.ResponseStatus;
import org.springframework.web.bind.annotation.RestController;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

@RestController
@CrossOrigin
@RequestMapping("/api/livekit")
public class LiveKitController {
    private static final Logger log = LoggerFactory.getLogger(LiveKitController.class);

    private final LiveKitProperties properties;
    private final WebLoginService loginService;
    private final HyMeetingRepository meetingRepository;
    private final MeetingPresence presence;
    private final ConcurrentMap<String, Handoff> handoffs = new ConcurrentHashMap<>();
    private final ConcurrentMap<String, RoomPolicy> policies = new ConcurrentHashMap<>();

    public LiveKitController(LiveKitProperties properties, WebLoginService loginService, HyMeetingRepository meetingRepository, MeetingPresence presence) {
        this.properties = properties;
        this.loginService = loginService;
        this.meetingRepository = meetingRepository;
        this.presence = presence;
    }

    /** 当前登录用户订阅会议邀请推送。一个用户同时只保留一个 SSE 连接。
     * 浏览器 EventSource 不支持自定义 header，故 token 通过 ?access_token= 传递。 */
    @GetMapping(value = "/meeting/subscribe", produces = MediaType.TEXT_EVENT_STREAM_VALUE)
    public SseEmitter subscribe(@RequestParam(name = "access_token", required = false) String accessToken,
                                @RequestHeader(name = "Authorization", required = false) String authorization) {
        // 浏览器 EventSource 不支持自定义 header，token 通过 ?access_token= 传递时为裸 token，
        // 这里统一补上 "Bearer " 前缀以兼容 usernameFor 的解析。
        String token = accessToken != null && !accessToken.isBlank() ? "Bearer " + accessToken : authorization;
        String username = loginService.usernameFor(token);
        if (username == null) throw new InvalidSessionException();
        SseEmitter emitter = new SseEmitter(0L);
        SseEmitter old = presence.put(username, emitter);
        if (old != null) {
            try { old.complete(); } catch (Exception ignored) { }
        }
        // 仅在连接真正结束时清理（完成 / 超时 / 错误）。使用 value-based remove，避免误删用户重连后产生的新 emitter。
        // 注意：绝不能因为某次普通推送（notifyInvitation）的瞬时发送异常而移除 emitter —— 旧逻辑正是因此导致约 50% 的
        // 会议邀请被永久静默丢弃，而浏览器 EventSource 连接其实仍开着，永远等不到弹窗事件。
        Runnable cleanup = () -> presence.remove(username, emitter);
        emitter.onCompletion(cleanup);
        emitter.onTimeout(cleanup);
        emitter.onError(e -> cleanup.run());
        // 首条 connected 握手：同步发送，失败说明连接已坏，直接结束并由 onCompletion 清理
        synchronized (emitter) {
            try {
                emitter.send(SseEmitter.event().name("connected").data(Map.of("type", "connected", "username", username)));
            } catch (Exception e) {
                log.warn("SSE 连接建立握手失败（连接已坏）：user={}", username, e);
                try { emitter.complete(); } catch (Exception ignored) { }
                presence.remove(username, emitter);
            }
        }
        return emitter;
    }

    /** 返回当前建立了 SSE 会议邀请订阅的在线用户列表，供邀请人员弹窗刷新在线状态。 */
    @GetMapping("/meeting/online")
    public Set<String> onlineUsers(@RequestHeader(name = "Authorization", required = false) String authorization) {
        if (loginService.usernameFor(authorization) == null) throw new InvalidSessionException();
        return presence.onlineUsernames();
    }

    private void notifyInvitation(String roomId, String host, String invitedUser) {
        SseEmitter emitter = presence.get(invitedUser);
        if (emitter == null) {
            log.debug("邀请推送：被邀请方 {} 当前无活跃 SSE 连接，跳过（可能未登录网页端或连接已断开）", invitedUser);
            return;
        }
        // 同步发送，避免与 subscribe 的首条握手或上一次推送发生并发写冲突（SseEmitter 非线程安全）。
        synchronized (emitter) {
            try {
                Map<String, Object> payload = new HashMap<>();
                payload.put("type", "invitation");
                payload.put("roomId", roomId);
                payload.put("host", host);
                payload.put("at", OffsetDateTime.now().toString());
                emitter.send(SseEmitter.event().name("meeting-invitation").data(payload));
            } catch (Exception e) {
                // 关键修复：此处【绝不】移除 emitter。
                // SseEmitter.send 在异步写入尚未就绪 / 与前一次 send 存在竞态 / 瞬时网络抖动时都可能抛异常，
                // 但这不代表连接已死 —— 浏览器 EventSource 仍保持连接，下一次邀请还应能送达。
                // 真正的连接断开由 onCompletion / onTimeout / onError 回调统一清理（value-based remove）。
                // 旧逻辑在此处 emitters.remove() 导致约 50% 的邀请被永久静默丢弃，而前端永远收不到弹窗。
                log.warn("邀请推送瞬时失败（连接可能仍存活，未移除 emitter）：user={}, room={}", invitedUser, roomId, e);
            }
        }
    }

    @PostMapping("/token")
    public TokenResponse token(@RequestHeader(name = "Authorization", required = false) String authorization,
                               @Valid @RequestBody TokenRequest request,
                               HttpServletRequest http) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        return issueFor(username, request, publicWebSocketUrl(http));
    }

    @PostMapping("/handoff")
    public HandoffResponse handoff(@RequestHeader(name = "Authorization", required = false) String authorization,
                                   @Valid @RequestBody TokenRequest request) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        if (isBlank(properties.url()) || isBlank(properties.apiKey()) || isBlank(properties.apiSecret())) {
            return new HandoffResponse(false, null, null, "LiveKit 尚未配置，请设置 LIVEKIT_URL、LIVEKIT_API_KEY、LIVEKIT_API_SECRET");
        }
        String code = UUID.randomUUID().toString();
        if (!allowed(username, request)) return new HandoffResponse(false, null, null, "当前账号不在该会议的受邀名单中");
        policies.putIfAbsent(request.roomId(), new RoomPolicy(username, request.invitedUsers(), request.requireApproval()));
        handoffs.put(code, new Handoff(username, request.roomId(), request.callType(), request.clientType(), request.participantName(), request.maxParticipants(), request.startWithMic(), request.startWithCamera(), OffsetDateTime.now().plusSeconds(60)));
        return new HandoffResponse(true, code, 60, null);
    }

    @PostMapping("/exchange")
    public TokenResponse exchange(@Valid @RequestBody HandoffRequest request, HttpServletRequest http) {
        Handoff handoff = handoffs.remove(request.code());
        if (handoff == null || handoff.expiresAt().isBefore(OffsetDateTime.now())) {
            throw new InvalidHandoffException();
        }
        return createTokenFor(handoff.username(), handoff.roomId(), handoff.callType(), handoff.clientType(), handoff.participantName(), handoff.maxParticipants(), handoff.startWithMic(), handoff.startWithCamera(), publicWebSocketUrl(http));
    }

    /** 按客户端实际访问入口动态推导 LiveKit 信令地址。
     * 系统同时支持两个入口：域名（Let's Encrypt 受信证书）与固定公网 IP（自签证书，供手机网络解析不了域名时使用）。
     * 若固定下发同一个地址，从另一个入口进来的浏览器会因证书与主机名不匹配而直接拒绝 WebSocket 连接，
     * 因此这里以请求的 Origin / Referer / X-Forwarded-Host 为准，回推同 scheme、同 host、同 port 的 ws 地址。 */
    private String publicWebSocketUrl(HttpServletRequest http) {
        if (http == null) return properties.url();
        String origin = http.getHeader("Origin");
        String derived = null;
        if (origin != null && !origin.isBlank() && !"null".equalsIgnoreCase(origin.trim())) {
            derived = toWebSocketUrl(origin.trim());
        }
        if (derived == null) {
            String referer = http.getHeader("Referer");
            if (referer != null && !referer.isBlank()) derived = toWebSocketUrl(referer.trim());
        }
        if (derived == null) {
            String forwardedHost = http.getHeader("X-Forwarded-Host");
            if (forwardedHost != null && !forwardedHost.isBlank()) {
                String proto = http.getHeader("X-Forwarded-Proto");
                derived = toWebSocketUrl(((proto == null || proto.isBlank()) ? "https" : proto.trim()) + "://" + forwardedHost.trim());
            }
        }
        // 只允许白名单内的公网入口回推地址。两个原因：
        // 1) 本机/内网访问（https://localhost:8443）若也回推，会把信令指向后端自己的 HTTPS 端口而非 LiveKit 7880，本地视频必挂；
        // 2) Origin 是客户端可控头，不校验就采信等于允许把客户端引导到任意 ws 服务器去泄露 token。
        return derived != null && isPublicEntry(derived) ? derived : properties.url();
    }

    private boolean isPublicEntry(String wsUrl) {
        try {
            String host = java.net.URI.create(wsUrl).getHost();
            if (host == null) return false;
            return properties.publicHosts().stream()
                    .anyMatch(candidate -> candidate != null && !candidate.isBlank() && candidate.trim().equalsIgnoreCase(host));
        } catch (Exception e) {
            return false;
        }
    }

    private String toWebSocketUrl(String source) {
        try {
            java.net.URI uri = java.net.URI.create(source);
            String scheme = uri.getScheme();
            String host = uri.getHost();
            if (scheme == null || host == null) return null;
            String ws;
            if ("https".equalsIgnoreCase(scheme)) ws = "wss";
            else if ("http".equalsIgnoreCase(scheme)) ws = "ws";
            else ws = scheme;
            int port = uri.getPort();
            return ws + "://" + (port > 0 ? host + ":" + port : host);
        } catch (Exception e) {
            log.warn("无法从请求来源推导 LiveKit 地址，回退配置值：{}", source, e);
            return null;
        }
    }

    @PostMapping("/meeting/start")
    public MeetingRecordResponse startMeeting(@RequestHeader(name = "Authorization", required = false) String authorization,
                                              @Valid @RequestBody MeetingRecordRequest request) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        if (!Boolean.TRUE.equals(request.create())) {
            // 加入者：仅返回当前进行中的会议记录（若有）
            return meetingRepository.findTopByRoomIdAndStatusOrderByCreatedAtDesc(request.roomId(), 1)
                    .map(this::toMeetingRecordResponse)
                    .orElse(new MeetingRecordResponse(false, null, null, null, null, null, null, "当前房间暂无进行中的会议记录"));
        }
        // 创建者：每次「创建并进入会议」都新插入一条会议记录，保证历史可见、不复用旧行
        HyMeeting meeting = new HyMeeting(request.roomId(), username, request.participantName(), request.maxParticipants());
        meetingRepository.save(meeting);
        // 权威登记房间策略：主持人为 host，受邀名单为 invitedUsers，"仅允许受邀账号入会"开关为 requireApproval。
        // 用 put（而非 putIfAbsent）覆盖任何提前由他人（如陌生人抢先按房间号入会）创建的开放策略，保证限制不会被降级。
        List<String> invited = request.invitedUsers() == null ? List.of() : request.invitedUsers();
        policies.put(request.roomId(), new RoomPolicy(username, invited, request.requireApproval()));
        // 向被邀请的在线用户推送会议邀请（主持人自己不会被邀请）
        for (String target : invited) {
            if (!target.equals(username)) {
                notifyInvitation(request.roomId(), username, target);
            }
        }
        return toMeetingRecordResponse(meeting);
    }

    @PostMapping("/meeting/invite")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void inviteUsers(@RequestHeader(name = "Authorization", required = false) String authorization,
                            @Valid @RequestBody MeetingInviteRequest request) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        RoomPolicy policy = policies.get(request.roomId());
        // 只有会议创建人（host）可以中途邀请；房间策略不存在时也不允许邀请
        if (policy == null || !policy.host().equals(username)) throw new ForbiddenException();
        List<String> targets = request.invitedUsers() == null ? List.of() : request.invitedUsers();
        if (targets.isEmpty()) return;
        // 若开启「仅允许受邀入会」，必须把新成员追加进房间受邀名单，否则对方收到邀请也进不来
        if (Boolean.TRUE.equals(policy.requireApproval())) {
            Set<String> merged = new LinkedHashSet<>(policy.invited() == null ? List.of() : policy.invited());
            merged.addAll(targets);
            policies.put(request.roomId(), new RoomPolicy(policy.host(), List.copyOf(merged), policy.requireApproval()));
        }
        for (String target : targets) {
            if (!target.equals(username)) notifyInvitation(request.roomId(), username, target);
        }
    }

    @PostMapping("/meeting/end")
    public MeetingRecordResponse endMeeting(@RequestHeader(name = "Authorization", required = false) String authorization,
                                            @Valid @RequestBody MeetingEndRequest request) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        return meetingRepository.findTopByRoomIdAndStatusOrderByCreatedAtDesc(request.roomId(), 1)
                .map(meeting -> {
                    if (username.equals(meeting.getHost())) {
                        meeting.end();
                        meetingRepository.save(meeting);
                    }
                    return toMeetingRecordResponse(meeting);
                })
                .orElse(new MeetingRecordResponse(false, null, request.roomId(), null, null, null, null, "未找到进行中的会议记录"));
    }

    @PostMapping("/meeting/close")
    public MeetingRecordResponse closeMeeting(@RequestHeader(name = "Authorization", required = false) String authorization,
                                              @Valid @RequestBody MeetingEndRequest request) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        return meetingRepository.findTopByRoomIdAndStatusOrderByCreatedAtDesc(request.roomId(), 1)
                .map(meeting -> {
                    if (!username.equals(meeting.getHost())) {
                        return new MeetingRecordResponse(false, meeting.getId(), request.roomId(), meeting.getTopic(),
                                meeting.getHost(), meeting.getParticipantCount(), meeting.getStatus(), "只有会议创建人可以结束会议");
                    }
                    try {
                        String serviceUrl = properties.url().replaceFirst("^wss", "https").replaceFirst("^ws", "http");
                        RoomServiceClient.create(serviceUrl, properties.apiKey(), properties.apiSecret())
                                .deleteRoom("rescue-" + request.roomId()).execute();
                    } catch (Exception e) {
                        // 即使 LiveKit 删房失败也继续落库，避免主持人卡在会议中
                    }
                    meeting.end();
                    meetingRepository.save(meeting);
                    return toMeetingRecordResponse(meeting);
                })
                .orElse(new MeetingRecordResponse(false, null, request.roomId(), null, null, null, null, "未找到进行中的会议记录"));
    }

    @GetMapping("/meeting/list")
    public List<MeetingListItem> listMeetings(@RequestHeader(name = "Authorization", required = false) String authorization) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new InvalidSessionException();
        return meetingRepository.findAllByOrderByCreatedAtDesc().stream()
                .limit(60)
                .peek(m -> { if (m.getStatus() != null && m.getStatus() == 1) refreshMeetingStatus(m); })
                .map(m -> new MeetingListItem(
                        m.getId(), m.getRoomId(), m.getTopic(), m.getHost(),
                        m.getStartedAt() == null ? null : m.getStartedAt().toString(),
                        m.getEndedAt() == null ? null : m.getEndedAt().toString(),
                        m.getParticipantCount(), m.getParticipants(), m.getStatus(),
                        m.getCreatedAt() == null ? null : m.getCreatedAt().toString(), m.getRemark()
                )).toList();
    }

    /** 把数据库里仍标记为「进行中」的会议与 LiveKit 真实房间状态对齐：
     *  若房间已无参与者，或会议开始时间已超过 12 小时，则自动结束。
     *  查询失败时不修改状态，避免误标。 */
    private void refreshMeetingStatus(HyMeeting meeting) {
        // 兜底：超过 12 小时强制结束，避免页面长期显示「进行中」
        if (meeting.getStartedAt() != null && meeting.getStartedAt().plusHours(12).isBefore(OffsetDateTime.now())) {
            meeting.end();
            meetingRepository.save(meeting);
            return;
        }
        // LiveKit 未配置时无法进一步判断
        if (isBlank(properties.url()) || isBlank(properties.apiKey()) || isBlank(properties.apiSecret())) {
            return;
        }
        try {
            String serviceUrl = properties.url().replaceFirst("^wss", "https").replaceFirst("^ws", "http");
            RoomServiceClient client = RoomServiceClient.create(serviceUrl, properties.apiKey(), properties.apiSecret());
            var participants = client.listParticipants("rescue-" + meeting.getRoomId()).execute().body();
            if (participants == null || participants.isEmpty()) {
                meeting.end();
                meetingRepository.save(meeting);
            }
        } catch (Exception ignored) {
            // LiveKit 查询失败时保持原状态，避免误判
        }
    }

    private MeetingRecordResponse toMeetingRecordResponse(HyMeeting meeting) {
        return new MeetingRecordResponse(true, meeting.getId(), meeting.getRoomId(), meeting.getTopic(),
                meeting.getHost(), meeting.getParticipantCount(), meeting.getStatus(), null);
    }

    private TokenResponse issueFor(String username, TokenRequest request, String wsUrl) {
        if (!allowed(username, request)) return new TokenResponse(false, null, null, "rescue-" + request.roomId(), "当前账号不在该会议的受邀名单中，请联系主持人邀请。");
        RoomPolicy existing = policies.get(request.roomId());
        if (existing == null) { policies.putIfAbsent(request.roomId(), new RoomPolicy(username, request.invitedUsers(), request.requireApproval())); }
        return createTokenFor(username, request.roomId(), request.callType(), request.clientType(), request.participantName(), request.maxParticipants(), request.startWithMic(), request.startWithCamera(), wsUrl);
    }

    private boolean allowed(String username, TokenRequest request) {
        RoomPolicy policy = policies.get(request.roomId());
        return policy == null || !Boolean.TRUE.equals(policy.requireApproval()) || policy.host().equals(username) || policy.invited().contains(username);
    }

    private TokenResponse createTokenFor(String username, String roomId, String callType, String clientType, String participantName, Integer maxParticipants, Boolean startWithMic, Boolean startWithCamera, String wsUrl) {
        if (isBlank(properties.url()) || isBlank(properties.apiKey()) || isBlank(properties.apiSecret())) {
            return new TokenResponse(false, null, null, null,
                    "LiveKit 尚未配置，请设置 LIVEKIT_URL、LIVEKIT_API_KEY、LIVEKIT_API_SECRET");
        }
        String room = "rescue-" + roomId;
        ensureRoomCapacity(room, maxParticipants);
        if (roomAtCapacity(room, maxParticipants)) {
            return new TokenResponse(false, null, null, room, "该会议房间已达到人数上限，请新建房间或提高容量。");
        }
        AccessToken accessToken = new AccessToken(properties.apiKey(), properties.apiSecret());
        accessToken.setTtl(Math.max(TimeUnit.MINUTES.toMillis(5), properties.tokenTtl().toMillis()));
        accessToken.setIdentity(("app".equals(clientType) ? "app-" : "web-") + UUID.randomUUID());
        accessToken.setName(participantName);
        accessToken.addGrants(new RoomJoin(true), new RoomName(room), new CanPublish(true),
                new CanSubscribe(true), new CanPublishData(true));
        return new TokenResponse(true, (wsUrl == null || wsUrl.isBlank()) ? properties.url() : wsUrl, accessToken.toJwt(), room, null);
    }

    /** Pre-create the room with a capacity when the LiveKit server supports room service.
     * The room is still created lazily by LiveKit if room service is unavailable. */
    private void ensureRoomCapacity(String room, Integer maxParticipants) {
        if (maxParticipants == null || maxParticipants <= 0) return;
        try {
            String serviceUrl = properties.url().replaceFirst("^wss", "https").replaceFirst("^ws", "http");
            RoomServiceClient.create(serviceUrl, properties.apiKey(), properties.apiSecret())
                    .createRoom(room, 300, maxParticipants).execute();
        } catch (Exception ignored) {
            // Do not block token issuance when a room already exists or the deployment
            // exposes only the websocket endpoint; the UI still shows the requested cap.
        }
    }

    private boolean roomAtCapacity(String room, Integer maxParticipants) {
        if (maxParticipants == null || maxParticipants <= 0) return false;
        try {
            var response = RoomServiceClient.create(properties.url().replaceFirst("^wss", "https").replaceFirst("^ws", "http"), properties.apiKey(), properties.apiSecret()).listParticipants(room).execute();
            var current = response == null ? null : response.body();
            return current != null && current.size() >= maxParticipants;
        } catch (Exception ignored) {
            return false;
        }
    }

    private boolean isBlank(String value) { return value == null || value.isBlank(); }

    @ExceptionHandler(ForbiddenException.class)
    @ResponseStatus(HttpStatus.FORBIDDEN)
    Map<String, String> forbidden() { return Map.of("message", "只有会议创建人可以邀请成员。"); }

    @ExceptionHandler(InvalidSessionException.class)
    @ResponseStatus(HttpStatus.UNAUTHORIZED)
    Map<String, String> invalidSession() { return Map.of("message", "登录会话已失效，请重新登录。"); }

    @ExceptionHandler(InvalidHandoffException.class)
    @ResponseStatus(HttpStatus.UNAUTHORIZED)
    Map<String, String> invalidHandoff() { return Map.of("message", "通话链接已失效，请重新发起通话。"); }

    public record TokenRequest(
            @NotBlank(message = "房间标识不能为空")
            @Pattern(regexp = "[A-Za-z0-9_-]{1,64}", message = "房间标识只允许字母、数字、下划线和短横线")
            String roomId,
            String callType,
            String clientType,
            String participantName,
            Integer maxParticipants,
            Boolean startWithMic,
            Boolean startWithCamera,
            List<String> invitedUsers,
            Boolean requireApproval) {
        public TokenRequest {
            callType = isBlankValue(callType) ? "WEB_APP" : callType.trim().toUpperCase();
            clientType = isBlankValue(clientType) ? "web" : clientType.trim().toLowerCase();
            participantName = isBlankValue(participantName) ? "指挥员" : participantName.trim().substring(0, Math.min(24, participantName.trim().length()));
            maxParticipants = maxParticipants == null ? 6 : (maxParticipants <= 0 ? 0 : Math.max(2, Math.min(20, maxParticipants)));
            // 摄像头与麦克风默认关闭，由用户入会后手动开启；仅当明确传 true 时才默认开启
            startWithMic = startWithMic != null && startWithMic;
            startWithCamera = startWithCamera != null && startWithCamera;
            invitedUsers = invitedUsers == null ? List.of() : List.copyOf(new LinkedHashSet<>(invitedUsers.stream().filter(value -> value != null && !value.isBlank()).map(String::trim).limit(20).toList()));
            requireApproval = requireApproval != null && requireApproval;
        }
        private static boolean isBlankValue(String value) { return value == null || value.isBlank(); }
    }

    public record TokenResponse(boolean enabled, String url, String token, String room, String message) { }
    public record HandoffResponse(boolean enabled, String code, Integer expiresInSeconds, String message) { }
    public record HandoffRequest(@NotBlank String code) { }
    public record MeetingRecordRequest(
            @NotBlank(message = "房间标识不能为空")
            @Pattern(regexp = "[A-Za-z0-9_-]{1,64}", message = "房间标识只允许字母、数字、下划线和短横线")
            String roomId,
            String participantName,
            Integer maxParticipants,
            Boolean create,
            List<String> invitedUsers,
            Boolean requireApproval) {
        public MeetingRecordRequest {
            create = create != null && create;
            participantName = (participantName == null || participantName.isBlank()) ? "指挥员" : participantName.trim().substring(0, Math.min(24, participantName.trim().length()));
            maxParticipants = maxParticipants == null ? 6 : (maxParticipants <= 0 ? 0 : Math.max(2, Math.min(20, maxParticipants)));
            invitedUsers = invitedUsers == null ? List.of() : List.copyOf(new LinkedHashSet<>(invitedUsers.stream().filter(value -> value != null && !value.isBlank()).map(String::trim).limit(20).toList()));
            requireApproval = requireApproval != null && requireApproval;
        }
    }
    public record MeetingEndRequest(
            @NotBlank(message = "房间标识不能为空")
            @Pattern(regexp = "[A-Za-z0-9_-]{1,64}", message = "房间标识只允许字母、数字、下划线和短横线")
            String roomId) { }
    public record MeetingInviteRequest(
            @NotBlank(message = "房间标识不能为空")
            @Pattern(regexp = "[A-Za-z0-9_-]{1,64}", message = "房间标识只允许字母、数字、下划线和短横线")
            String roomId,
            List<String> invitedUsers) {
        public MeetingInviteRequest {
            invitedUsers = invitedUsers == null ? List.of() : List.copyOf(new LinkedHashSet<>(invitedUsers.stream().filter(value -> value != null && !value.isBlank()).map(String::trim).limit(20).toList()));
        }
    }
    public record MeetingRecordResponse(boolean success, Long id, String roomId, String topic, String host, Integer participantCount, Integer status, String message) { }
    public record MeetingListItem(Long id, String roomId, String topic, String host, String startedAt, String endedAt, Integer participantCount, String participants, Integer status, String createdAt, String remark) { }
    private record Handoff(String username, String roomId, String callType, String clientType, String participantName, Integer maxParticipants, Boolean startWithMic, Boolean startWithCamera, OffsetDateTime expiresAt) { }
    private record RoomPolicy(String host, List<String> invited, Boolean requireApproval) { }
    private static class InvalidSessionException extends RuntimeException { }
    private static class InvalidHandoffException extends RuntimeException { }
    private static class ForbiddenException extends RuntimeException { }
}
