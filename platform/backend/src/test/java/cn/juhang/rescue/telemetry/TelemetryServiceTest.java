package cn.juhang.rescue.telemetry;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

import java.time.OffsetDateTime;
import java.util.UUID;
import org.junit.jupiter.api.Test;
import org.springframework.beans.factory.annotation.Autowired;
import org.springframework.boot.test.context.SpringBootTest;

@SpringBootTest
class TelemetryServiceTest {
    @Autowired private TelemetryService telemetryService;
    @Autowired private TelemetryRepository telemetryRepository;

    @Test
    void acceptsZeroCoordinateAsOnlineButExcludesItFromMapTrack() {
        long before = telemetryRepository.count();
        TelemetryRequest missingFix = new TelemetryRequest(
            "helmet_test", OffsetDateTime.now(), 0.0, 0.0,
            null, null, null, null, null, null, null);

        DeviceSnapshot accepted = telemetryService.accept(missingFix);

        assertEquals("helmet_test", accepted.deviceId());
        assertEquals(before + 1, telemetryRepository.count());
        assertTrue(telemetryService.latest().stream().anyMatch(item -> "helmet_test".equals(item.deviceId())));
        assertTrue(telemetryService.track("helmet_test", 1).isEmpty(), "0,0 must never reach map tracks");
    }

    @Test
    void ignoresExactDuplicatePacketInsteadOfWritingTwice() {
        String deviceId = "helmet-duplicate-" + UUID.randomUUID();
        OffsetDateTime timestamp = OffsetDateTime.now();
        TelemetryRequest packet = new TelemetryRequest(deviceId, timestamp, 28.0068, 120.6744,
            90.0, 80, 97, 30.0, 50.0, false, 66);
        long before = telemetryRepository.count();

        telemetryService.accept(packet);
        telemetryService.accept(packet);

        assertEquals(before + 1, telemetryRepository.count());
    }

    @Test
    void keepsNewestTelemetryAsCurrentWhenOlderPacketIsBackfilled() {
        String deviceId = "helmet-out-of-order-" + UUID.randomUUID();
        OffsetDateTime now = OffsetDateTime.now();
        telemetryService.accept(new TelemetryRequest(deviceId, now, 28.0068, 120.6744,
            90.0, 88, 98, 30.0, 50.0, false, 70));
        telemetryService.accept(new TelemetryRequest(deviceId, now.minusMinutes(5), 28.0050, 120.6700,
            180.0, 55, 91, 26.0, 40.0, false, 18));

        DeviceSnapshot latest = telemetryService.latest().stream()
            .filter(item -> deviceId.equals(item.deviceId())).findFirst().orElseThrow();
        assertEquals(now.withNano((now.getNano() / 1_000) * 1_000), latest.timestamp());
        assertEquals(88, latest.heartRate());
        assertEquals(2, telemetryService.track(deviceId, 1).size(), "older packet remains auditable history");
    }
}
