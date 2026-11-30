package cn.juhang.rescue.wearable;

import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class WearableBindingService {
    private final WearableBindingRepository repository;
    public WearableBindingService(WearableBindingRepository repository) { this.repository = repository; }
    public List<WearableBinding> all() { return repository.findAll(); }
    public List<String> devicesFor(String account) {
        if (account == null || account.isBlank()) return List.of();
        return repository.findByWearerAccount(account)
            .map(binding -> List.of(binding.getHelmetId(), binding.getWristbandId())).orElse(List.of());
    }

    @Transactional
    public WearableBinding bind(String helmetId, String wristbandId, String wearerAccount) {
        validate(helmetId, wristbandId, wearerAccount);
        repository.findByWristbandId(wristbandId)
            .filter(binding -> !binding.getHelmetId().equals(helmetId))
            .ifPresent(repository::delete);
        repository.findByWearerAccount(wearerAccount)
            .filter(binding -> !binding.getHelmetId().equals(helmetId))
            .ifPresent(repository::delete);
        WearableBinding binding = repository.findById(helmetId)
            .orElseGet(() -> new WearableBinding(helmetId, wristbandId, wearerAccount));
        binding.rebind(wristbandId, wearerAccount);
        return repository.save(binding);
    }

    public void unbind(String helmetId) { repository.deleteById(helmetId); }

    private void validate(String helmetId, String wristbandId, String wearerAccount) {
        String helmet = helmetId == null ? "" : helmetId.trim().toLowerCase();
        String wristband = wristbandId == null ? "" : wristbandId.trim().toLowerCase();
        if (!helmet.startsWith("helmet")) throw new IllegalArgumentException("只能把救援头盔作为主设备");
        if (!(wristband.startsWith("wristband") || wristband.startsWith("band") || wristband.startsWith("vest") || wristband.startsWith("clothes"))) {
            throw new IllegalArgumentException("只能把手环作为副设备，不能绑定头盔与头盔或手环与手环");
        }
        if (wearerAccount == null || wearerAccount.isBlank()) throw new IllegalArgumentException("请先选择已注册的现场人员");
    }
}
