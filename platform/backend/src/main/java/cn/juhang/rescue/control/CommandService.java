package cn.juhang.rescue.control;

import java.time.OffsetDateTime;
import java.util.List;
import java.util.UUID;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class CommandService {
    private final DeviceCommandRepository repository;
    public CommandService(DeviceCommandRepository repository) { this.repository = repository; }
    @Transactional public DeviceCommand create(ControlRequest request) { return repository.save(new DeviceCommand(UUID.randomUUID().toString(), request.deviceId(), request.command())); }
    @Transactional(readOnly = true) public DeviceCommand find(String requestId) { return repository.findById(requestId).orElseThrow(CommandNotFoundException::new); }
    @Transactional(readOnly = true) public List<DeviceCommand> findPendingByDevice(String deviceId) { return repository.findByDeviceIdAndStatusOrderByCreatedAtAsc(deviceId, "PENDING"); }
    @Transactional public void acknowledge(String deviceId, CommandAckRequest ack) { repository.findById(ack.requestId()).filter(command -> command.getDeviceId().equals(deviceId) && command.getCommand().equals(ack.command())).ifPresent(command -> command.acknowledge(ack)); }
    @Transactional public void acknowledgeHttp(CommandAckRequest ack) { repository.findById(ack.requestId()).filter(command -> command.getCommand().equals(ack.command())).ifPresent(command -> command.acknowledge(ack)); }
    @Scheduled(fixedDelay = 1000) @Transactional public void timeoutPending() { repository.findByStatusAndCreatedAtBefore("PENDING", OffsetDateTime.now().minusSeconds(10)).forEach(DeviceCommand::timeout); }
    public static class CommandNotFoundException extends RuntimeException {}
}
