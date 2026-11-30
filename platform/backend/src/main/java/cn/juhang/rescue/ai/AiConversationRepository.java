package cn.juhang.rescue.ai;

import java.util.List;
import java.util.Optional;
import org.springframework.data.jpa.repository.JpaRepository;

public interface AiConversationRepository extends JpaRepository<AiConversation, Long> {
    List<AiConversation> findTop50ByOwnerUsernameOrderByUpdatedAtDesc(String ownerUsername);
    Optional<AiConversation> findByIdAndOwnerUsername(Long id, String ownerUsername);
}
