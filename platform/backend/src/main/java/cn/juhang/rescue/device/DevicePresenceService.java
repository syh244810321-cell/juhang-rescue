package cn.juhang.rescue.device;

import java.time.OffsetDateTime;
import java.util.List;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class DevicePresenceService {
    private static final int OFFLINE_SECONDS = 30;
    private final DevicePresenceRepository repository;
    public DevicePresenceService(DevicePresenceRepository repository) { this.repository = repository; }
    @Transactional public void touch(String deviceId) { repository.findById(deviceId).ifPresentOrElse(p -> p.touch(OffsetDateTime.now()), () -> repository.save(new DevicePresence(deviceId, OffsetDateTime.now(), "ONLINE"))); }
    @Transactional public void markOffline(String deviceId) { repository.findById(deviceId).ifPresent(DevicePresence::offline); }
    @Transactional(readOnly = true) public List<DevicePresence> all() { return repository.findAll(); }
    @Scheduled(fixedDelay = 15000) @Transactional
    public void detectOfflineDevices() { OffsetDateTime cutoff=OffsetDateTime.now().minusSeconds(OFFLINE_SECONDS); repository.findByStatus("ONLINE").stream().filter(p -> p.getLastSeenAt().isBefore(cutoff)).forEach(DevicePresence::offline); }
}
