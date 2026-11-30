package cn.juhang.rescue.audit;

import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class AuditLogService {
    private final AuditLogRepository repository;

    public AuditLogService(AuditLogRepository repository) {
        this.repository = repository;
    }

    @Transactional
    public AuditLog record(String actor, String action, String targetType, String targetId,
                           String result, String detail) {
        return repository.save(new AuditLog(actor, action, targetType, targetId, result, detail));
    }

    @Transactional(readOnly = true)
    public List<AuditLog> recent() {
        return repository.findTop200ByOrderByCreatedAtDesc();
    }
    // Denials must survive the surrounding business transaction's rollback.
    @Transactional(propagation = org.springframework.transaction.annotation.Propagation.REQUIRES_NEW)
    public AuditLog recordDenied(String actor, String action, String targetType, String targetId, String detail) {
        return repository.save(new AuditLog(actor, action, targetType, targetId, "DENIED", detail));
    }
}
