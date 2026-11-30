package cn.juhang.rescue.guidance;
import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.events.SosEventService;
import jakarta.validation.Valid;
import java.util.List;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
@RestController @CrossOrigin @RequestMapping("/api/guidance") public class GuidanceController {
 private final GuidanceService service; private final WebLoginService loginService;
 public GuidanceController(GuidanceService service, WebLoginService loginService){this.service=service;this.loginService=loginService;}
 @GetMapping public List<GuidanceMessage> list(@RequestParam(required=false) String deviceId){return service.list(deviceId);}
 @PostMapping @ResponseStatus(HttpStatus.CREATED) public GuidanceMessage send(
     @RequestHeader(name="Authorization", required=false) String authorization,
     @Valid @RequestBody GuidanceRequest r){return service.send(r, actor(authorization));}
 @ExceptionHandler(SosEventService.EventNotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND)
 java.util.Map<String,String> eventNotFound(){return java.util.Map.of("message", "关联事件不存在。");}
 private String actor(String authorization){String username=loginService.usernameFor(authorization);return username==null?"SYSTEM":username;}
}
