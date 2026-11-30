package cn.juhang.rescue.navigation;

import cn.juhang.rescue.audit.AuditLogService;
import java.util.UUID;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;
import org.springframework.transaction.PlatformTransactionManager;
import org.springframework.transaction.support.TransactionTemplate;
import static org.junit.jupiter.api.Assertions.*;

/** A denied-operation audit must remain after its enclosing operation fails. */
@SpringBootTest
class AuditDenialPersistenceTest {
    @Autowired AuditLogService audit;
    @Autowired PlatformTransactionManager transactions;

    @Test void denialSurvivesBusinessRollback() {
        String actor = "denial-test-" + UUID.randomUUID();
        assertThrows(IllegalStateException.class, () ->
            new TransactionTemplate(transactions).executeWithoutResult(status -> {
                audit.recordDenied(actor, "FIELD_FEEDBACK", "DISPATCH", "test", "not bound");
                throw new IllegalStateException("business operation rejected");
            }));
        assertTrue(audit.recent().stream().anyMatch(entry -> actor.equals(entry.getActor())
            && "DENIED".equals(entry.getResult())));
    }
}
