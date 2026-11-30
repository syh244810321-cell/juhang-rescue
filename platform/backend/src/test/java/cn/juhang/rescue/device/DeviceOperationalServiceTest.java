package cn.juhang.rescue.device;

import cn.juhang.rescue.dispatch.DispatchTaskService;
import cn.juhang.rescue.dispatch.DispatchTaskRequest;
import cn.juhang.rescue.sheb.SelfCheckDto;
import cn.juhang.rescue.sheb.ShebService;
import cn.juhang.rescue.telemetry.TelemetryRequest;
import cn.juhang.rescue.telemetry.TelemetryService;
import java.time.OffsetDateTime;
import java.util.UUID;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

@SpringBootTest
class DeviceOperationalServiceTest {
    @Autowired private DeviceOperationalService operationalService;
    @Autowired private TelemetryService telemetryService;
    @Autowired private ShebService shebService;
    @Autowired private DispatchTaskService dispatchService;

    @Test
    void separatesConnectionFreshnessModuleFaultAndActiveTask() {
        String deviceId = "vest-operational-" + UUID.randomUUID();
        telemetryService.accept(new TelemetryRequest(deviceId, OffsetDateTime.now(), 28.0068, 120.6744,
                120.0, 81, 97, 31.2, 54.0, false, 72));
        shebService.recordSelfCheck(new SelfCheckDto(deviceId, "OK", "OK", "OK", "OK", "OK", null, null, null, "FAIL", OffsetDateTime.now()));
        dispatchService.create(new DispatchTaskRequest("聚合状态测试任务", "验证在途任务", "HIGH", deviceId, null));

        DeviceOperationalSummary summary = operationalService.list().stream()
                .filter(item -> deviceId.equals(item.deviceId())).findFirst().orElseThrow();
        assertEquals("VEST", summary.deviceType());
        assertEquals("ONLINE", summary.connectivityStatus());
        assertEquals("FRESH", summary.dataFreshness());
        assertEquals(72, summary.battery());
        assertEquals("NORMAL", summary.powerStatus());
        assertEquals("FAULT", summary.moduleHealth());
        assertEquals("FAIL", summary.moduleStates().get("warningLight"));
        assertEquals(1, summary.activeTasks().size());
    }

    @Test
    void marksOldTelemetryStaleEvenWhenConnectionWasJustTouched() {
        String deviceId = "helmet-stale-" + UUID.randomUUID();
        telemetryService.accept(new TelemetryRequest(deviceId, OffsetDateTime.now().minusMinutes(3), 28.0101, 120.6712,
                null, null, null, null, null, null, null));
        DeviceOperationalSummary summary = operationalService.list().stream()
                .filter(item -> deviceId.equals(item.deviceId())).findFirst().orElseThrow();
        assertEquals("ONLINE", summary.connectivityStatus());
        assertEquals("STALE", summary.dataFreshness());
        assertTrue(summary.telemetryAgeSeconds() >= 180);
    }

    @Test
    void flagsLowBatteryFromPersistedTelemetryRatherThanPresence() {
        String deviceId = "helmet-low-battery-" + UUID.randomUUID();
        telemetryService.accept(new TelemetryRequest(deviceId, OffsetDateTime.now(), 28.0101, 120.6712,
                null, null, null, null, null, null, 15));

        DeviceOperationalSummary summary = operationalService.list().stream()
                .filter(item -> deviceId.equals(item.deviceId())).findFirst().orElseThrow();
        assertEquals(15, summary.battery());
        assertEquals("LOW_BATTERY", summary.powerStatus());
    }
}
