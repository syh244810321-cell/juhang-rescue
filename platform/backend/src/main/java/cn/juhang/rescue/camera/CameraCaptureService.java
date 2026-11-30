package cn.juhang.rescue.camera;

import cn.juhang.rescue.control.CommandAckRequest;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.OffsetDateTime;
import java.time.format.DateTimeFormatter;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import org.springframework.beans.factory.annotation.Value;
import org.springframework.scheduling.annotation.Scheduled;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
import org.springframework.web.multipart.MultipartFile;

@Service
public class CameraCaptureService {
    private static final Map<String, String> CAMERA_HELMET_PAIRS = Map.of("camera_01", "helmet_01");
    private final CameraCaptureTaskRepository taskRepository;
    private final CameraSnapshotRepository snapshotRepository;
    private final CameraStorageProperties storageProperties;

    public CameraCaptureService(CameraCaptureTaskRepository taskRepository, CameraSnapshotRepository snapshotRepository, CameraStorageProperties storageProperties) {
        this.taskRepository = taskRepository; this.snapshotRepository = snapshotRepository; this.storageProperties = storageProperties;
    }

    @Transactional
    public CameraCaptureTask requestCapture(String cameraId, CameraCaptureRequest request) {
        return taskRepository.save(new CameraCaptureTask(UUID.randomUUID().toString(), cameraId, helmetFor(cameraId), request));
    }

    @Transactional(readOnly = true)
    public CameraCaptureTask findTask(String requestId) {
        return taskRepository.findById(requestId).orElseThrow(CaptureTaskNotFoundException::new);
    }

    @Transactional
    public void acknowledge(String cameraId, CommandAckRequest acknowledgement) {
        taskRepository.findById(acknowledgement.requestId())
                .filter(task -> task.getCameraId().equals(cameraId) && "CAMERA_CAPTURE".equals(acknowledgement.command()))
                .ifPresent(task -> task.acknowledge(acknowledgement));
    }

    @Transactional
    public CameraSnapshot storeSnapshot(String cameraId, String requestId, String eventId, OffsetDateTime capturedAt, MultipartFile image) {
        if (image == null || image.isEmpty()) throw new InvalidImageException("图片不能为空");
        if (image.getSize() > 5 * 1024 * 1024) throw new InvalidImageException("图片不能超过 5 MB");
        String helmetId = helmetFor(cameraId);
        if (requestId != null && !requestId.isBlank()) {
            CameraCaptureTask task = findTask(requestId);
            if (!task.getCameraId().equals(cameraId)) throw new InvalidImageException("拍摄任务与相机不匹配");
            if (eventId == null || eventId.isBlank()) eventId = task.getEventId();
        }
        String storedName = cameraId + "_" + DateTimeFormatter.ofPattern("yyyyMMdd_HHmmss_SSS").format(OffsetDateTime.now()) + "_" + UUID.randomUUID() + ".jpg";
        Path root = Path.of(storageProperties.getDirectory()).toAbsolutePath().normalize();
        Path destination = root.resolve(storedName).normalize();
        if (!destination.startsWith(root)) throw new InvalidImageException("非法图片路径");
        try {
            Files.createDirectories(root);
            image.transferTo(destination);
        } catch (IOException e) {
            throw new SnapshotStorageException(e);
        }
        String contentType = image.getContentType() == null ? "image/jpeg" : image.getContentType();
        return snapshotRepository.save(new CameraSnapshot(cameraId, helmetId, blankToNull(requestId), blankToNull(eventId), storedName, contentType, image.getSize(), capturedAt == null ? OffsetDateTime.now() : capturedAt));
    }

    @Transactional(readOnly = true)
    public List<CameraSnapshot> recentSnapshots(String helmetId) { return snapshotRepository.findTop20ByHelmetIdOrderByCapturedAtDesc(helmetId); }

    /** 已配置的摄像头与头盔关系，供指挥网页动态选择影像源。 */
    public List<CameraDevice> cameras() {
        return CAMERA_HELMET_PAIRS.entrySet().stream()
                .sorted(Map.Entry.comparingByKey())
                .map(entry -> new CameraDevice(entry.getKey(), entry.getValue()))
                .toList();
    }

    @Transactional
    public void deleteSnapshot(Long snapshotId) {
        CameraSnapshot snapshot = snapshotRepository.findById(snapshotId).orElseThrow(SnapshotNotFoundException::new);
        deleteFile(snapshot.getMediaPath());
        snapshotRepository.delete(snapshot);
    }

    @Transactional
    public int deleteAllSnapshots(String cameraId) {
        List<CameraSnapshot> snapshots = snapshotRepository.findByCameraIdOrderByCapturedAtDesc(cameraId);
        for (CameraSnapshot snapshot : snapshots) deleteFile(snapshot.getMediaPath());
        snapshotRepository.deleteAll(snapshots);
        return snapshots.size();
    }

    private void deleteFile(String mediaPath) {
        try {
            Path root = Path.of(storageProperties.getDirectory()).toAbsolutePath().normalize();
            Files.deleteIfExists(root.resolve(mediaPath).normalize());
        } catch (IOException e) {
            throw new SnapshotStorageException(e);
        }
    }

    @Scheduled(fixedDelay = 1000)
    @Transactional
    public void timeoutPending() { taskRepository.findByStatusAndCreatedAtBefore("PENDING", OffsetDateTime.now().minusSeconds(15)).forEach(CameraCaptureTask::timeout); }

    /** 快照自动保留：每台相机只保留最近 retentionMax 张，旧的删文件+记录（防 data/camera 无限膨胀）。 */
    @Value("${rescue.camera.retention-max:70}")
    private int retentionMax;

    @Scheduled(fixedDelay = 60000)
    @Transactional
    public void enforceRetention() {
        for (String cameraId : CAMERA_HELMET_PAIRS.keySet()) {
            List<CameraSnapshot> snapshots = snapshotRepository.findByCameraIdOrderByCapturedAtDesc(cameraId);
            if (snapshots.size() <= retentionMax) continue;
            for (int i = retentionMax; i < snapshots.size(); i++) {
                CameraSnapshot s = snapshots.get(i);
                deleteFile(s.getMediaPath());
                snapshotRepository.delete(s);
            }
        }
    }

    public String helmetFor(String cameraId) {
        String helmetId = CAMERA_HELMET_PAIRS.get(cameraId);
        if (helmetId == null) throw new CameraNotFoundException();
        return helmetId;
    }
    public record CameraDevice(String cameraId, String helmetId) { }
    private String blankToNull(String value) { return value == null || value.isBlank() ? null : value; }
    public static class CameraNotFoundException extends RuntimeException { }
    public static class CaptureTaskNotFoundException extends RuntimeException { }
    public static class SnapshotNotFoundException extends RuntimeException { }
    public static class InvalidImageException extends RuntimeException { InvalidImageException(String message) { super(message); } }
    public static class SnapshotStorageException extends RuntimeException { SnapshotStorageException(Throwable cause) { super(cause); } }
}
