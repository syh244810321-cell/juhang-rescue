package cn.juhang.rescue.sheb;

import jakarta.validation.Valid;
import java.util.List;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
import org.springframework.transaction.annotation.Transactional;

@RestController
@RequestMapping("/api/sheb")
@CrossOrigin
public class ShebController {
    private final ShebService service;
    public ShebController(ShebService service) { this.service = service; }

    /** 固件开机自检后上报各模块启动状态。 */
    @PostMapping
    @ResponseStatus(HttpStatus.CREATED)
    @Transactional
    public Sheb report(@Valid @RequestBody SelfCheckDto dto) { return service.recordSelfCheck(dto); }

    /** 前端查询：不传 deviceId 返回最近 100 条，传了返回该设备全部历史。 */
    @GetMapping
    public List<Sheb> list(@RequestParam(required = false) String deviceId) {
        return deviceId == null || deviceId.isBlank() ? service.recent() : service.recentByDevice(deviceId);
    }
}
