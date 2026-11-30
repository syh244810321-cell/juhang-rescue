package cn.juhang.rescue.edgemedia;

import org.junit.jupiter.api.Test;
import static org.junit.jupiter.api.Assertions.*;

class EdgeMediaServiceTest {
    @Test void stoppedSessionsRejectLatePacketsAndClearQueuedSpeech() {
        EdgeMediaService service = new EdgeMediaService(new EdgeMediaProperties());
        String id = service.beginDownlink("helmet_01");
        service.enqueueSessionDownlink("helmet_01", id, new byte[]{1,2});
        service.endDownlink("helmet_01", id);
        assertNull(service.takeDownlink("helmet_01"));
        assertThrows(EdgeMediaService.ExpiredSessionException.class,
            () -> service.enqueueSessionDownlink("helmet_01", id, new byte[]{1,2}));
    }
    @Test void oldTabCannotStopOrWriteTheNewSession() {
        EdgeMediaService service = new EdgeMediaService(new EdgeMediaProperties());
        String old = service.beginDownlink("helmet_01"), next = service.beginDownlink("helmet_01");
        service.endDownlink("helmet_01", old);
        service.enqueueSessionDownlink("helmet_01", next, new byte[]{1,2});
        assertNotNull(service.takeDownlink("helmet_01"));
        assertThrows(EdgeMediaService.ExpiredSessionException.class,
            () -> service.enqueueSessionDownlink("helmet_01", old, new byte[]{1,2}));
    }
    @Test void staleAudioIsNeverReplayedAfterNetworkRecovery() {
        var clock = org.mockito.Mockito.mock(java.time.Clock.class);
        java.time.Instant now = java.time.Instant.parse("2026-10-02T10:00:00Z");
        org.mockito.Mockito.when(clock.instant()).thenReturn(now);
        EdgeMediaService service = new EdgeMediaService(new EdgeMediaProperties(), clock);
        service.acceptUplink("helmet_01", new byte[]{1,2}); service.enqueueDownlink("helmet_01", new byte[]{1,2});
        org.mockito.Mockito.when(clock.instant()).thenReturn(now.plusSeconds(4));
        assertNull(service.nextUplink("helmet_01", 0)); assertNull(service.takeDownlink("helmet_01"));
    }
    @Test
    void deviceUplinkIsAvailableToWebButNotAnotherDevice() {
        EdgeMediaService service = new EdgeMediaService(new EdgeMediaProperties());
        byte[] audio = {1, 2, 3, 4};
        service.acceptUplink("helmet_01", audio);
        assertArrayEquals(audio, service.nextUplink("helmet_01", 0).data());
        assertNull(service.nextUplink("helmet_02", 0));
        assertNull(service.takeDownlink("helmet_02"));
    }

    @Test
    void webDownlinkStillReachesOnlySelectedDevice() {
        EdgeMediaService service = new EdgeMediaService(new EdgeMediaProperties());
        byte[] audio = {1, 2};
        service.enqueueDownlink("helmet_01", audio);
        assertNull(service.takeDownlink("helmet_02"));
        assertArrayEquals(audio, service.takeDownlink("helmet_01").data());
        assertNull(service.takeDownlink("helmet_01"));
    }
}
