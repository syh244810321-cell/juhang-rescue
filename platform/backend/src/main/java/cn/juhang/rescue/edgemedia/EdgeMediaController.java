package cn.juhang.rescue.edgemedia;

import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.auth.DeviceTokenVerifier;
import cn.juhang.rescue.device.DevicePresenceService;
import java.util.Map;
import org.springframework.http.HttpHeaders;
import org.springframework.http.HttpStatus;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.*;

/** HTTP bridge used only while the devices and the command computer are on the
 * same LAN.  The ESP32 endpoints authenticate with X-Edge-Device-Token; web
 * control/read endpoints require an existing command-platform login. */
@RestController
@CrossOrigin(exposedHeaders = {"X-Edge-Sequence", "X-Edge-Sample-Rate", "X-Edge-Captured-At"})
@RequestMapping("/api/edge-media/devices/{deviceId}")
public class EdgeMediaController {
    private final EdgeMediaService service;
    private final EdgeMediaProperties properties;
    private final WebLoginService loginService;
    private final DevicePresenceService presenceService;

    public EdgeMediaController(EdgeMediaService service, EdgeMediaProperties properties, WebLoginService loginService,
                               DevicePresenceService presenceService) {
        this.service = service; this.properties = properties; this.loginService = loginService; this.presenceService = presenceService;
    }

    @PostMapping(value = "/uplink", consumes = MediaType.APPLICATION_OCTET_STREAM_VALUE)
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void uploadUplink(@PathVariable String deviceId,
                             @RequestHeader(name = "X-Edge-Device-Token", required = false) String token,
                             @RequestBody byte[] pcm) {
        requireDevice(token); service.acceptUplink(deviceId, pcm); presenceService.touch(deviceId);
    }

    /** Small authenticated heartbeat for LAN devices that have no telemetry or
     * media payload at the moment, for example the independent camera node. */
    @PostMapping("/heartbeat")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void heartbeat(@PathVariable String deviceId,
                          @RequestHeader(name = "X-Edge-Device-Token", required = false) String token) {
        requireDevice(token); presenceService.touch(deviceId);
    }

    @GetMapping(value = "/uplink", produces = MediaType.APPLICATION_OCTET_STREAM_VALUE)
    public ResponseEntity<byte[]> nextUplink(@PathVariable String deviceId,
                                              @RequestParam(defaultValue = "0") long after,
                                              @RequestHeader(name = "Authorization", required = false) String authorization) {
        requireWeb(authorization);
        EdgeMediaService.Chunk chunk = service.nextUplink(deviceId, after);
        return chunk == null ? ResponseEntity.noContent().build() : pcm(chunk);
    }

    @PostMapping(value = "/downlink", consumes = MediaType.APPLICATION_OCTET_STREAM_VALUE)
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void queueDownlink(@PathVariable String deviceId,
                              @RequestHeader(name = "Authorization", required = false) String authorization,
                              @RequestHeader(name = "X-Edge-Session", required = false) String session,
                              @RequestBody byte[] pcm) {
        requireCommander(authorization); service.enqueueSessionDownlink(deviceId, session, pcm);
    }
    @PostMapping("/downlink/session")
    public Map<String,String> beginDownlink(@PathVariable String deviceId,
            @RequestHeader(name = "Authorization", required = false) String authorization) {
        requireCommander(authorization); return Map.of("sessionId", service.beginDownlink(deviceId));
    }
    @DeleteMapping("/downlink/session") @ResponseStatus(HttpStatus.NO_CONTENT)
    public void endDownlink(@PathVariable String deviceId,
            @RequestHeader(name = "Authorization", required = false) String authorization,
            @RequestHeader(name = "X-Edge-Session", required = false) String session) {
        requireCommander(authorization); service.endDownlink(deviceId, session);
    }

    @GetMapping(value = "/downlink", produces = MediaType.APPLICATION_OCTET_STREAM_VALUE)
    public ResponseEntity<byte[]> nextDownlink(@PathVariable String deviceId,
                                                @RequestHeader(name = "X-Edge-Device-Token", required = false) String token) {
        requireDevice(token);
        EdgeMediaService.Chunk chunk = service.takeDownlink(deviceId);
        return chunk == null ? ResponseEntity.noContent().build() : pcm(chunk);
    }

    @GetMapping("/status")
    public EdgeMediaService.Status status(@PathVariable String deviceId,
                                          @RequestHeader(name = "Authorization", required = false) String authorization) {
        requireWeb(authorization); return service.status(deviceId);
    }

    private ResponseEntity<byte[]> pcm(EdgeMediaService.Chunk chunk) {
        return ResponseEntity.ok().contentType(MediaType.APPLICATION_OCTET_STREAM)
            .header("X-Edge-Sequence", Long.toString(chunk.sequence()))
            .header("X-Edge-Sample-Rate", Integer.toString(service.sampleRate()))
            .header("X-Edge-Captured-At", chunk.createdAt().toString())
            .header(HttpHeaders.CACHE_CONTROL, "no-store")
            .body(chunk.data());
    }

    private void requireWeb(String authorization) { if (!loginService.isValid(authorization)) throw new UnauthorizedException(); }
    private void requireCommander(String authorization) {
        requireWeb(authorization);
        var role = loginService.roleFor(authorization);
        if (role != cn.juhang.rescue.auth.WebUserRole.ADMIN && role != cn.juhang.rescue.auth.WebUserRole.COMMANDER)
            throw new org.springframework.web.server.ResponseStatusException(HttpStatus.FORBIDDEN, "仅指挥员或管理员可向设备传话");
    }
    private void requireDevice(String supplied) {
        if (!DeviceTokenVerifier.matches(properties.getDeviceToken(), supplied)) throw new UnauthorizedException();
    }

    @ExceptionHandler(UnauthorizedException.class) @ResponseStatus(HttpStatus.UNAUTHORIZED)
    Map<String, String> unauthorized() { return Map.of("message", "设备或登录凭证无效"); }
    @ExceptionHandler({EdgeMediaService.InvalidDeviceException.class, EdgeMediaService.InvalidPcmException.class}) @ResponseStatus(HttpStatus.BAD_REQUEST)
    Map<String, String> invalidMedia() { return Map.of("message", "设备编号或 PCM16 音频数据无效"); }
    private static class UnauthorizedException extends RuntimeException { }
    @ExceptionHandler(EdgeMediaService.ExpiredSessionException.class) @ResponseStatus(HttpStatus.CONFLICT)
    Map<String,String> expiredSession() { return Map.of("message", "传话会话已停止或被替换，请重新开始传话"); }
}
