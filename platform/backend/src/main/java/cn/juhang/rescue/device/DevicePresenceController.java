package cn.juhang.rescue.device;

import java.util.List;
import org.springframework.web.bind.annotation.*;
@RestController @CrossOrigin @RequestMapping("/api/devices")
public class DevicePresenceController {
    private final DevicePresenceService service;
    private final DeviceOperationalService operationalService;
    public DevicePresenceController(DevicePresenceService service, DeviceOperationalService operationalService) { this.service = service; this.operationalService = operationalService; }
    @GetMapping("/presence") public List<DevicePresence> presence() { return service.all(); }
    @GetMapping("/operational") public List<DeviceOperationalSummary> operational() { return operationalService.list(); }
}
