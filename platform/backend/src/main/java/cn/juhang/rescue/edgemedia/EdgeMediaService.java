package cn.juhang.rescue.edgemedia;

import java.time.Instant;
import java.util.ArrayDeque;
import java.util.Deque;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicLong;
import org.springframework.stereotype.Service;

/**
 * A deliberately small PCM relay for bench/LAN verification.  It is not a
 * recording service and keeps only a few seconds in memory.  The public API
 * keeps device IDs stable so a later LiveKit/gateway adapter can replace this
 * service without changing the helmet or command UI identity model.
 */
@Service
public class EdgeMediaService {
    private static final int SAMPLE_RATE = 16_000;
    private static final int MAX_UPLINK_CHUNKS = 24;
    private static final int MAX_DOWNLINK_CHUNKS = 32;
    private final Map<String, DevicePipe> pipes = new ConcurrentHashMap<>();
    private final EdgeMediaProperties properties;
    private final java.time.Clock clock;

    @org.springframework.beans.factory.annotation.Autowired
    public EdgeMediaService(EdgeMediaProperties properties) { this(properties, java.time.Clock.systemUTC()); }
    EdgeMediaService(EdgeMediaProperties properties, java.time.Clock clock) { this.properties = properties; this.clock = clock; }

    public void acceptUplink(String deviceId, byte[] pcm) {
        validate(deviceId, pcm);
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) {
            pipe.lastUplinkAt = clock.instant();
            pipe.uplink.addLast(new Chunk(pipe.nextUplink.incrementAndGet(), pcm.clone(), clock.instant()));
            trim(pipe.uplink, MAX_UPLINK_CHUNKS);
        }
        // Uplink belongs only to the web monitor. Device-to-device forwarding
        // is retired; web-originated downlink remains available separately.
    }

    public Chunk nextUplink(String deviceId, long after) {
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) {
            expire(pipe.uplink);
            // This is a live monitor, not a recorder.  Returning the newest
            // frame prevents a slow browser poll from replaying seconds of
            // stale helmet audio after the wearer has stopped speaking.
            return pipe.uplink.stream().filter(chunk -> chunk.sequence() > after).reduce((ignored, newest) -> newest).orElse(null);
        }
    }

    public void enqueueDownlink(String deviceId, byte[] pcm) {
        validate(deviceId, pcm);
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) {
            pipe.downlink.addLast(new Chunk(pipe.nextDownlink.incrementAndGet(), pcm.clone(), clock.instant()));
            trim(pipe.downlink, MAX_DOWNLINK_CHUNKS);
        }
    }

    public Chunk takeDownlink(String deviceId) {
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) {
            expire(pipe.downlink);
            // The ESP speaker is intentionally half-duplex and may be busy
            // for one frame.  If the network fell behind, play the newest
            // command voice frame rather than preserving an ever-growing
            // delay.  Normally the deque has one item, so no samples are
            // discarded during a healthy LAN call.
            Chunk newest = pipe.downlink.pollLast();
            pipe.downlink.clear();
            return newest;
        }
    }

    public Status status(String deviceId) {
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) {
            expire(pipe.uplink); expire(pipe.downlink);
            return new Status(deviceId, SAMPLE_RATE, pipe.lastUplinkAt, pipe.uplink.size(), pipe.downlink.size());
        }
    }

    public int sampleRate() { return SAMPLE_RATE; }
    public String beginDownlink(String deviceId) {
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) { pipe.downlink.clear(); pipe.downlinkSession = java.util.UUID.randomUUID().toString(); return pipe.downlinkSession; }
    }
    public void enqueueSessionDownlink(String deviceId, String session, byte[] pcm) {
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) {
            if (session == null || !session.equals(pipe.downlinkSession)) throw new ExpiredSessionException();
            enqueueDownlink(deviceId, pcm);
        }
    }
    public void endDownlink(String deviceId, String session) {
        DevicePipe pipe = pipe(deviceId);
        synchronized (pipe) {
            if (session != null && session.equals(pipe.downlinkSession)) { pipe.downlinkSession = null; pipe.downlink.clear(); }
        }
    }
    private void expire(Deque<Chunk> chunks) {
        Instant cutoff = clock.instant().minusSeconds(3);
        while (!chunks.isEmpty() && !chunks.peekFirst().createdAt().isAfter(cutoff)) chunks.removeFirst();
    }

    private DevicePipe pipe(String deviceId) {
        if (deviceId == null || !deviceId.matches("[A-Za-z0-9_.-]{1,64}")) throw new InvalidDeviceException();
        return pipes.computeIfAbsent(deviceId, ignored -> new DevicePipe());
    }

    private void validate(String deviceId, byte[] pcm) {
        pipe(deviceId);
        if (pcm == null || pcm.length == 0 || pcm.length > properties.getMaxChunkBytes() || pcm.length % 2 != 0) {
            throw new InvalidPcmException();
        }
    }

    private static void trim(Deque<Chunk> chunks, int max) { while (chunks.size() > max) chunks.removeFirst(); }

    private static final class DevicePipe {
        private final AtomicLong nextUplink = new AtomicLong();
        private final AtomicLong nextDownlink = new AtomicLong();
        private final Deque<Chunk> uplink = new ArrayDeque<>();
        private final Deque<Chunk> downlink = new ArrayDeque<>();
        private Instant lastUplinkAt;
        private String downlinkSession;
    }

    public record Chunk(long sequence, byte[] data, Instant createdAt) { }
    public record Status(String deviceId, int sampleRate, Instant lastUplinkAt, int bufferedUplinkChunks, int queuedDownlinkChunks) { }
    public static class InvalidDeviceException extends RuntimeException { }
    public static class InvalidPcmException extends RuntimeException { }
    public static class ExpiredSessionException extends RuntimeException { }
}
