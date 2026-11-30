package cn.juhang.rescue.ai;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface AiMessageRepository extends JpaRepository<AiMessage, Long> {
    List<AiMessage> findByConversationIdAndOwnerUsernameOrderByCreatedAtAsc(Long conversationId, String ownerUsername);
    long countByConversationIdAndOwnerUsername(Long conversationId, String ownerUsername);
    void deleteByConversationIdAndOwnerUsername(Long conversationId, String ownerUsername);
}
