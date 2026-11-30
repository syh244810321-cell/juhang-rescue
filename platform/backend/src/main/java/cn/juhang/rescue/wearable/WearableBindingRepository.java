package cn.juhang.rescue.wearable;

import java.util.Optional;
import org.springframework.data.jpa.repository.JpaRepository;

interface WearableBindingRepository extends JpaRepository<WearableBinding, String> {
    Optional<WearableBinding> findByWristbandId(String wristbandId);
    Optional<WearableBinding> findByWearerAccount(String wearerAccount);
}
