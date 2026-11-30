package cn.juhang.rescue.camera;

import cn.juhang.rescue.auth.DeviceTokenVerifier;
import cn.juhang.rescue.edgemedia.EdgeMediaProperties;
import cn.juhang.rescue.mqtt.MqttBridge;
import com.fasterxml.jackson.databind.ObjectMapper;
import jakarta.validation.Valid;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Map;
import org.springframework.beans.factory.ObjectProvider;
import org.springframework.format.annotation.DateTimeFormat;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
import org.springframework.web.multipart.MultipartFile;
import org.springframework.web.server.ResponseStatusException;

@RestController
@CrossOrigin
@RequestMapping("/api/cameras")
public class CameraCaptureController {
    private final CameraCaptureService cameraCaptureService;
    private final ObjectProvider<MqttBridge> mqttBridge;
    private final ObjectMapper objectMapper;
    private final EdgeMediaProperties edgeMediaProperties;
    public CameraCaptureController(CameraCaptureService cameraCaptureService, ObjectProvider<MqttBridge> mqttBridge,
                                   ObjectMapper objectMapper, EdgeMediaProperties edgeMediaProperties) {
        this.cameraCaptureService = cameraCaptureService; this.mqttBridge = mqttBridge; this.objectMapper = objectMapper;
        this.edgeMediaProperties = edgeMediaProperties;
    }

    @GetMapping
    public List<CameraCaptureService.CameraDevice> cameras() { return cameraCaptureService.cameras(); }

    @PostMapping("/{cameraId}/capture")
    @ResponseStatus(HttpStatus.ACCEPTED)
    public CameraCaptureTask capture(@PathVariable String cameraId, @Valid @RequestBody CameraCaptureRequest request) {
        CameraCaptureTask task = cameraCaptureService.requestCapture(cameraId, request);
        Map<String, String> payload = Map.of("requestId", task.getRequestId(), "command", "CAMERA_CAPTURE", "reason", task.getReason(), "eventId", task.getEventId() == null ? "" : task.getEventId());
        mqttBridge.ifAvailable(bridge -> bridge.publish("rescue/camera/" + cameraId + "/command", objectMapper.valueToTree(payload).toString()));
        return task;
    }

    @GetMapping("/capture-tasks/{requestId}")
    public CameraCaptureTask task(@PathVariable String requestId) { return cameraCaptureService.findTask(requestId); }

    @PostMapping(value = "/{cameraId}/snapshots", consumes = "multipart/form-data")
    @ResponseStatus(HttpStatus.CREATED)
    public CameraSnapshot upload(@PathVariable String cameraId,
                                 @RequestHeader(name = "X-Edge-Device-Token", required = false) String deviceToken,
                                 @RequestParam MultipartFile image,
                                 @RequestParam(required = false) String requestId,
                                 @RequestParam(required = false) String eventId,
                                 @RequestParam(required = false) @DateTimeFormat(iso = DateTimeFormat.ISO.DATE_TIME) OffsetDateTime capturedAt) {
        if (!DeviceTokenVerifier.matches(edgeMediaProperties.getDeviceToken(), deviceToken)) {
            throw new ResponseStatusException(HttpStatus.UNAUTHORIZED, "Unauthorized camera device.");
        }
        return cameraCaptureService.storeSnapshot(cameraId, requestId, eventId, capturedAt, image);
    }

    @GetMapping("/helmets/{helmetId}/snapshots")
    public List<CameraSnapshot> recent(@PathVariable String helmetId) { return cameraCaptureService.recentSnapshots(helmetId); }

    @DeleteMapping("/{cameraId}/snapshots/{snapshotId}")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void deleteSnapshot(@PathVariable String cameraId, @PathVariable Long snapshotId) {
        cameraCaptureService.deleteSnapshot(snapshotId);
    }

    @DeleteMapping("/{cameraId}/snapshots")
    public Map<String, Integer> clearSnapshots(@PathVariable String cameraId) {
        return Map.of("deleted", cameraCaptureService.deleteAllSnapshots(cameraId));
    }

    @ExceptionHandler(CameraCaptureService.CameraNotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND) void cameraNotFound() { }
    @ExceptionHandler(CameraCaptureService.CaptureTaskNotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND) void taskNotFound() { }
    @ExceptionHandler(CameraCaptureService.SnapshotNotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND) void snapshotNotFound() { }
    @ExceptionHandler(CameraCaptureService.InvalidImageException.class) @ResponseStatus(HttpStatus.BAD_REQUEST) Map<String, String> invalidImage(RuntimeException error) { return Map.of("message", error.getMessage()); }
    @ExceptionHandler(CameraCaptureService.SnapshotStorageException.class) @ResponseStatus(HttpStatus.INTERNAL_SERVER_ERROR) Map<String, String> storageError() { return Map.of("message", "图片存储失败"); }
}
