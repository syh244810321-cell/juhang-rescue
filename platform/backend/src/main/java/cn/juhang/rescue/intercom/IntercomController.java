package cn.juhang.rescue.intercom;

import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.auth.DeviceTokenVerifier;
import cn.juhang.rescue.edgemedia.EdgeMediaProperties;
import java.util.Map;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;

/** Retired signalling API; authentication remains enforced for legacy callers. */
@RestController
@CrossOrigin
@RequestMapping("/api/intercom")
public class IntercomController {
    private final IntercomService service; private final WebLoginService loginService; private final EdgeMediaProperties mediaProperties;
    public IntercomController(IntercomService service, WebLoginService loginService, EdgeMediaProperties mediaProperties) { this.service = service; this.loginService = loginService; this.mediaProperties = mediaProperties; }
    @PostMapping("/calls") public IntercomService.Call request(@RequestHeader(name = "Authorization", required = false) String authorization, @RequestBody CallRequest request) { requireWeb(authorization); return service.request(request.initiatorDeviceId(), request.targetDeviceId()); }
    @GetMapping("/calls/{callId}") public IntercomService.Call status(@RequestHeader(name = "Authorization", required = false) String authorization, @PathVariable String callId) { requireWeb(authorization); return service.find(callId); }
    @PostMapping("/calls/{callId}/cancel") public IntercomService.Call cancel(@RequestHeader(name = "Authorization", required = false) String authorization, @PathVariable String callId, @RequestBody DeviceAction action) { requireWeb(authorization); return service.cancel(callId, action.deviceId()); }
    @GetMapping("/devices/{deviceId}/call") public IntercomService.Call deviceCall(@PathVariable String deviceId, @RequestHeader(name = "X-Edge-Device-Token", required = false) String token) { requireDevice(token); return service.findForDevice(deviceId); }
    @PostMapping("/calls/{callId}/accept") public IntercomService.Call accept(@PathVariable String callId, @RequestBody DeviceAction action, @RequestHeader(name = "X-Edge-Device-Token", required = false) String token) { requireDevice(token); return service.accept(callId, action.deviceId()); }
    @PostMapping("/calls/{callId}/decline") public IntercomService.Call decline(@PathVariable String callId, @RequestBody DeviceAction action, @RequestHeader(name = "X-Edge-Device-Token", required = false) String token) { requireDevice(token); return service.decline(callId, action.deviceId()); }
    @PostMapping("/calls/{callId}/end") public IntercomService.Call end(@PathVariable String callId, @RequestBody DeviceAction action, @RequestHeader(name = "X-Edge-Device-Token", required = false) String token) { requireDevice(token); return service.end(callId, action.deviceId()); }
    private void requireWeb(String authorization) { if (!loginService.isValid(authorization)) throw new UnauthorizedException(); }
    private void requireDevice(String supplied) { if (!DeviceTokenVerifier.matches(mediaProperties.getDeviceToken(), supplied)) throw new UnauthorizedException(); }
    @ExceptionHandler(UnauthorizedException.class) @ResponseStatus(HttpStatus.UNAUTHORIZED) Map<String, String> unauthorized() { return Map.of("message", "设备或登录凭证无效"); }
    @ExceptionHandler(IntercomService.InvalidCallException.class) @ResponseStatus(HttpStatus.BAD_REQUEST) Map<String, String> invalid(IntercomService.InvalidCallException exception) { return Map.of("message", exception.getMessage()); }
    @ExceptionHandler(IntercomService.DisabledCallException.class) @ResponseStatus(HttpStatus.GONE)
    Map<String, String> disabled(IntercomService.DisabledCallException exception) {
        return Map.of("code", "DEVICE_INTERCOM_RETIRED", "message", exception.getMessage());
    }
    private static class UnauthorizedException extends RuntimeException { }
    public record CallRequest(String initiatorDeviceId, String targetDeviceId) { }
    public record DeviceAction(String deviceId) { }
}
