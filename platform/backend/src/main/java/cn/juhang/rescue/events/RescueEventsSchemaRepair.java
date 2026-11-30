package cn.juhang.rescue.events;

import javax.sql.DataSource;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.boot.CommandLineRunner;
import org.springframework.stereotype.Component;

import java.sql.Connection;
import java.sql.Statement;

/**
 * 幂等修复：rescue_events 表在历史演进中混入了多批实体未映射的「幽灵列」，插入时
 * 因 NOT NULL 无默认值而触发 Field 'xxx' doesn't have a default value (SQL 1364) → HTTP 500。
 * 需要清理的残留列分两类：
 *   1) 早期 Hibernate ddl-auto=update 按英文属性自动补建的英文列（device_id / external_event_id /
 *      type / source / status / occurred_at / updated_at / severity / summary / latitude / longitude）；
 *   2) 中途把 type 误映射成「事件类型」、把 severity 误映射成「严重级别」时留下的中文错名列
 *      （事件类型 / 严重级别），而实体最终映射的是「类型」/「严重程度」，这些错名列从未被写入。
 * 本机 MySQL 8.0.30 不支持 DROP COLUMN IF EXISTS 语法，故逐列独立 DROP COLUMN 并用 try/catch
 * 忽略「列不存在」，保证可重复幂等运行。
 */
@Component
public class RescueEventsSchemaRepair implements CommandLineRunner {
    private static final Logger log = LoggerFactory.getLogger(RescueEventsSchemaRepair.class);
    private final DataSource dataSource;

    public RescueEventsSchemaRepair(DataSource dataSource) {
        this.dataSource = dataSource;
    }

    @Override
    public void run(String... args) {
        String[] columns = {
            // 1) 早期 Hibernate 按英文属性自动补建的残留英文列
            "device_id", "external_event_id", "type", "source", "status",
            "occurred_at", "updated_at", "severity", "summary", "latitude", "longitude",
            // 2) 中途误映射留下的中文错名列（实体最终映射为「类型」/「严重程度」）
            "事件类型", "严重级别"
        };
        try (Connection conn = dataSource.getConnection()) {
            for (String col : columns) {
                try (Statement stmt = conn.createStatement()) {
                    stmt.execute("ALTER TABLE rescue_events DROP COLUMN " + col);
                    log.info("已删除 rescue_events 残留列：{}", col);
                } catch (Exception ignored) {
                    // 列不存在或无法删除时忽略（幂等，可重复运行）
                    log.debug("rescue_events 列 {} 不存在或无需删除，跳过", col);
                }
            }
        } catch (Exception e) {
            log.warn("rescue_events 残留列清理初始化失败：{}", e.getMessage());
        }
    }
}
