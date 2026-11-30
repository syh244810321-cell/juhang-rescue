package cn.juhang.rescue.events;
import cn.juhang.rescue.auth.DeviceTokenVerifier;
import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.voice.VoiceProperties;
import jakarta.validation.Valid;
import java.util.List;
import java.util.Map;
import java.nio.charset.StandardCharsets;
import org.springframework.http.ContentDisposition;
import org.springframework.http.HttpHeaders;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
import org.springframework.web.server.ResponseStatusException;
@RestController @CrossOrigin @RequestMapping("/api/events")
public class RescueEventController {
    private final SosEventService sosEventService;
    private final EventTimelineService timelineService;
    private final EventEvidenceService evidenceService;
    private final WebLoginService loginService;
    private final VoiceProperties voiceProperties;
    public RescueEventController(SosEventService sosEventService, EventTimelineService timelineService, EventEvidenceService evidenceService,
                                 WebLoginService loginService, VoiceProperties voiceProperties) {
        this.sosEventService = sosEventService;
        this.timelineService = timelineService;
        this.evidenceService = evidenceService;
        this.loginService = loginService;
        this.voiceProperties = voiceProperties;
    }
    @PostMapping("/sos") @ResponseStatus(HttpStatus.CREATED) public RescueEvent sos(
            @RequestHeader(name = "X-Device-Token", required = false) String deviceToken,
            @Valid @RequestBody SosEventRequest request) {
        requireDevice(deviceToken);
        return sosEventService.record(request);
    }
    @GetMapping("/open") public List<RescueEvent> open() { return sosEventService.open(); }
    @GetMapping public List<RescueEvent> recent() { return sosEventService.recent(); }
    @PostMapping @ResponseStatus(HttpStatus.CREATED) public RescueEvent create(
            @RequestHeader(name = "Authorization", required = false) String authorization,
            @RequestHeader(name = "X-Device-Token", required = false) String deviceToken,
            @Valid @RequestBody RescueEventCreateRequest request) {
        return sosEventService.create(request, actor(authorization, deviceToken, request.deviceId()));
    }
    @PatchMapping("/{id}/status") public RescueEvent changeStatus(
            @RequestHeader(name = "Authorization", required = false) String authorization,
            @PathVariable Long id, @Valid @RequestBody RescueEventStatusRequest request) {
        return sosEventService.changeStatus(id, request, actor(authorization));
    }
    @GetMapping("/{id}/timeline") public List<EventTimeline> timeline(@PathVariable Long id) {
        return timelineService.list(id);
    }
    @GetMapping("/{id}/evidence") public List<EventEvidence> evidence(@PathVariable Long id) { return evidenceService.list(id); }
    @GetMapping("/{id}/evidence/export") public ResponseEntity<byte[]> exportEvidence(@PathVariable Long id) {
        return ResponseEntity.ok()
                .contentType(new MediaType("text", "csv", StandardCharsets.UTF_8))
                .header(HttpHeaders.CONTENT_DISPOSITION, ContentDisposition.attachment().filename("event-" + id + "-reviewed-evidence.csv").build().toString())
                .body(evidenceService.exportReviewedCsv(id));
    }
    @PatchMapping("/{id}/evidence/{evidenceId}/review") public EventEvidence reviewEvidence(
            @RequestHeader(name = "Authorization", required = false) String authorization,
            @PathVariable Long id, @PathVariable Long evidenceId, @Valid @RequestBody EventEvidenceReviewRequest request) {
        return evidenceService.review(id, evidenceId, request, actor(authorization));
    }
    @DeleteMapping("/{id}") @ResponseStatus(HttpStatus.NO_CONTENT) public void delete(
            @RequestHeader(name = "Authorization", required = false) String authorization,
            @PathVariable Long id) { sosEventService.delete(id, actor(authorization)); }
    @ExceptionHandler(SosEventService.DuplicateEventException.class) @ResponseStatus(HttpStatus.CONFLICT) void duplicate() {}
    @ExceptionHandler(SosEventService.EventNotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND) void notFound() {}
    @ExceptionHandler(InvalidStatusTransitionException.class)
    @ResponseStatus(HttpStatus.CONFLICT)
    Map<String, String> invalidTransition(InvalidStatusTransitionException exception) {
        return Map.of(
                "code", "INVALID_EVENT_TRANSITION",
                "message", exception.getMessage(),
                "from", exception.getFrom().name(),
                "to", exception.getTo().name());
    }
    private String actor(String authorization) {
        String username = loginService.usernameFor(authorization);
        return username == null ? "SYSTEM" : username;
    }
    private String actor(String authorization, String deviceToken, String deviceId) {
        String username = loginService.usernameFor(authorization);
        if (username != null) return username;
        if (DeviceTokenVerifier.matches(voiceProperties.deviceToken(), deviceToken)) return "DEVICE:" + deviceId;
        throw new ResponseStatusException(HttpStatus.UNAUTHORIZED, "设备或登录凭证无效");
    }
    private void requireDevice(String deviceToken) {
        if (!DeviceTokenVerifier.matches(voiceProperties.deviceToken(), deviceToken)) {
            throw new ResponseStatusException(HttpStatus.UNAUTHORIZED, "设备或登录凭证无效");
        }
    }
}
