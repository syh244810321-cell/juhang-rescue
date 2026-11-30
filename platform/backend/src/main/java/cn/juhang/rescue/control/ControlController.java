package cn.juhang.rescue.control;
import jakarta.validation.Valid;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Map;
import cn.juhang.rescue.mqtt.MqttBridge;
import com.fasterxml.jackson.databind.ObjectMapper;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.web.bind.annotation.*;
@RestController @CrossOrigin @RequestMapping("/api/commands")
public class ControlController {
  private final CommandService commandService; private final ObjectProvider<MqttBridge> mqttBridge; private final ObjectMapper objectMapper;
  public ControlController(CommandService commandService, ObjectProvider<MqttBridge> mqttBridge, ObjectMapper objectMapper) { this.commandService=commandService; this.mqttBridge=mqttBridge; this.objectMapper=objectMapper; }

  private static String deviceTypeOf(String deviceId) {
    if (deviceId == null) return "helmet";
    String lower = deviceId.toLowerCase();
    if (lower.startsWith("clothes_") || lower.startsWith("vest_")) return "vest";
    return "helmet";
  }

  @PostMapping public Map<String,Object> create(@Valid @RequestBody ControlRequest request) {
    DeviceCommand command=commandService.create(request);
    String topic = "rescue/" + deviceTypeOf(command.getDeviceId()) + "/" + command.getDeviceId() + "/command";
    mqttBridge.ifAvailable(bridge -> bridge.publish(topic, objectMapper.valueToTree(Map.of("requestId",command.getRequestId(),"command",command.getCommand())).toString()));
    return Map.of("requestId",command.getRequestId(),"deviceId",command.getDeviceId(),"command",command.getCommand(),"createdAt",command.getCreatedAt().toString(),"status",command.getStatus());
  }
  @GetMapping("/{requestId}") public DeviceCommand find(@PathVariable String requestId) { return commandService.find(requestId); }
  @GetMapping("/pending/{deviceId}") public List<DeviceCommand> pending(@PathVariable String deviceId) { return commandService.findPendingByDevice(deviceId); }
  @PostMapping("/ack") public void ack(@Valid @RequestBody CommandAckRequest request) { commandService.acknowledgeHttp(request); }
  @ExceptionHandler(CommandService.CommandNotFoundException.class) @ResponseStatus(org.springframework.http.HttpStatus.NOT_FOUND)
  void commandNotFound() {}
}
