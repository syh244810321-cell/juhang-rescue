package cn.juhang.rescue.telemetry;
import jakarta.validation.Valid;
import java.util.Collection;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
@RestController @CrossOrigin @RequestMapping("/api")
public class TelemetryController {
  private final TelemetryService telemetryService;
  public TelemetryController(TelemetryService telemetryService) { this.telemetryService = telemetryService; }
  @PostMapping("/telemetry") @ResponseStatus(HttpStatus.CREATED)
  public DeviceSnapshot report(@Valid @RequestBody TelemetryRequest request) { return telemetryService.accept(request); }
  @GetMapping("/devices/latest") public Collection<DeviceSnapshot> latest() { return telemetryService.latest(); }
  @GetMapping("/devices/{deviceId}/track")
  public Collection<TelemetryTrackPoint> track(@PathVariable String deviceId, @RequestParam(defaultValue = "6") int hours) {
    return telemetryService.track(deviceId, hours);
  }
  @GetMapping("/devices/{deviceId}/sensor-history")
  public Collection<TelemetrySensorPoint> sensorHistory(@PathVariable String deviceId, @RequestParam(defaultValue = "6") int hours) {
    return telemetryService.sensorHistory(deviceId, hours);
  }
}
