package cn.juhang.rescue.mission;

import cn.juhang.rescue.auth.DeviceTokenVerifier;
import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.edgemedia.EdgeMediaProperties;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.validation.Valid;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.CrossOrigin;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.ResponseStatus;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.server.ResponseStatusException;

@RestController
@CrossOrigin
@RequestMapping("/api/mission-context")
public class MissionContextController {
  private final MissionContextService missionContextService;
  private final WebLoginService loginService;
  private final EdgeMediaProperties edgeMediaProperties;

  public MissionContextController(MissionContextService missionContextService, WebLoginService loginService,
                                  EdgeMediaProperties edgeMediaProperties) {
    this.missionContextService = missionContextService;
    this.loginService = loginService;
    this.edgeMediaProperties = edgeMediaProperties;
  }

  @GetMapping
  public MissionContext get(HttpServletRequest request) {
    requireWebOrCamera(request);
    return missionContextService.get();
  }

  private void requireWebOrCamera(HttpServletRequest request) {
    if (loginService.isValid(request.getHeader("Authorization"))) return;
    if (DeviceTokenVerifier.matches(edgeMediaProperties.getDeviceToken(),
        request.getHeader("X-Edge-Device-Token"))) return;
    throw new ResponseStatusException(HttpStatus.UNAUTHORIZED, "设备或登录凭证无效");
  }

  @PutMapping
  public MissionContext update(@Valid @RequestBody MissionContextUpdateRequest request) {
    return missionContextService.update(request);
  }

  @DeleteMapping
  @ResponseStatus(HttpStatus.NO_CONTENT)
  public void clear() {
    missionContextService.clear();
  }
}
