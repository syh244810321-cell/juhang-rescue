package cn.juhang.rescue.auth;

import java.util.Optional;
import org.springframework.data.jpa.repository.JpaRepository;

public interface WebUserRepository extends JpaRepository<WebUser, Long> {
    Optional<WebUser> findByUsername(String username);
    boolean existsByUsername(String username);
}
