package cn.juhang.rescue.mqtt;

import cn.juhang.rescue.events.SosEventRequest;
import cn.juhang.rescue.events.SosEventService;
import cn.juhang.rescue.events.VisionEventRequest;
import cn.juhang.rescue.events.VisionBatchEventRequest;
import cn.juhang.rescue.events.VisionEventService;
import cn.juhang.rescue.control.CommandAckRequest;
import cn.juhang.rescue.control.CommandService;
import cn.juhang.rescue.camera.CameraCaptureService;
import cn.juhang.rescue.device.DevicePresenceService;
import cn.juhang.rescue.dispatch.DispatchAckRequest;
import cn.juhang.rescue.dispatch.DispatchTaskService;
import cn.juhang.rescue.telemetry.TelemetryRequest;
import cn.juhang.rescue.telemetry.TelemetryService;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.nio.charset.StandardCharsets;
import org.springframework.beans.factory.annotation.Autowired;
import org.eclipse.paho.client.mqttv3.*;
import org.eclipse.paho.client.mqttv3.persist.MemoryPersistence;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.boot.autoconfigure.condition.ConditionalOnProperty;
import org.springframework.context.SmartLifecycle;
import org.springframework.stereotype.Component;

@Component
@ConditionalOnProperty(name = "rescue.mqtt.enabled", havingValue = "true")
public class MqttBridge implements SmartLifecycle {
    private static final Logger log = LoggerFactory.getLogger(MqttBridge.class);
    private final MqttProperties properties;
    private final ObjectMapper objectMapper;
    private final TelemetryService telemetryService;
    private final SosEventService sosEventService;
    private final VisionEventService visionEventService;
    private final CommandService commandService;
    private final CameraCaptureService cameraCaptureService;
    private final DevicePresenceService devicePresenceService;
    private final DispatchTaskService dispatchTaskService;
    @Autowired private org.springframework.beans.factory.ObjectProvider<cn.juhang.rescue.navigation.NavigationService> navigationServices;
    private final ClientFactory clientFactory;
    private volatile MqttClient client;
    private volatile boolean running;

    @Autowired
    public MqttBridge(MqttProperties properties, ObjectMapper objectMapper, TelemetryService telemetryService, SosEventService sosEventService, VisionEventService visionEventService, CommandService commandService, CameraCaptureService cameraCaptureService, DevicePresenceService devicePresenceService, DispatchTaskService dispatchTaskService) {
        this(properties, objectMapper, telemetryService, sosEventService, visionEventService, commandService,
                cameraCaptureService, devicePresenceService, dispatchTaskService,
                (broker, clientId) -> new MqttClient(broker, clientId, new MemoryPersistence()));
    }

    MqttBridge(MqttProperties properties, ObjectMapper objectMapper, TelemetryService telemetryService,
               SosEventService sosEventService, VisionEventService visionEventService, CommandService commandService,
               CameraCaptureService cameraCaptureService, DevicePresenceService devicePresenceService,
               DispatchTaskService dispatchTaskService, ClientFactory clientFactory) {
        this.properties = properties; this.objectMapper = objectMapper; this.telemetryService = telemetryService; this.sosEventService = sosEventService; this.visionEventService=visionEventService; this.commandService=commandService; this.cameraCaptureService=cameraCaptureService; this.devicePresenceService=devicePresenceService; this.dispatchTaskService=dispatchTaskService;
        this.clientFactory = clientFactory;
    }
    @Override public void start() {
        try {
            client = clientFactory.create(properties.broker(), properties.clientId());
            client.setCallback(new MqttCallbackExtended() {
                @Override public void connectionLost(Throwable cause) { log.warn("MQTT connection lost", cause); }
                @Override public void deliveryComplete(IMqttDeliveryToken token) { }
                @Override public void messageArrived(String topic, MqttMessage message) { handle(topic, new String(message.getPayload(), StandardCharsets.UTF_8)); }
                @Override public void connectComplete(boolean reconnect, String serverURI) {
                    // Mosquitto restarts drop broker sessions (persistence off), so the
                    // subscriptions must be re-issued on EVERY (re)connect, not just the
                    // first one, or the backend silently stops receiving device messages.
                    try { subscribeAll(); log.info("MQTT bridge (re)connected to {}", serverURI); }
                    catch (MqttException e) { log.warn("MQTT re-subscribe failed", e); }
                }
            });
            MqttConnectOptions options = new MqttConnectOptions();
            // 演示期使用匿名 MQTT：未配置密码时，不同时下发 username/password，避免 broker 将其当作认证请求拒绝。
            if (properties.password() != null && !properties.password().isBlank()) {
                if (properties.username() != null && !properties.username().isBlank()) options.setUserName(properties.username());
                options.setPassword(properties.password().toCharArray());
            }
            options.setAutomaticReconnect(true); options.setCleanSession(false);
            client.connect(options);
            running = true;
            log.info("MQTT bridge connected to {}", properties.broker());
        } catch (Exception e) { throw new IllegalStateException("Unable to start MQTT bridge", e); }
    }
    private void subscribeAll() throws MqttException {
        // The partner device is a rescue vest (vest_01), so subscribe its topics
        // too; the firmware subscribes rescue/+/+/event/sos directly for peer
        // linkage, but the backend still needs the vest's events/telemetry.
        client.subscribe(new String[] {
            "rescue/helmet/+/telemetry", "rescue/helmet/+/event/sos", "rescue/helmet/+/ack", "rescue/helmet/+/status", "rescue/helmet/+/dispatch/ack",
            "rescue/vest/+/telemetry", "rescue/vest/+/event/sos", "rescue/vest/+/ack", "rescue/vest/+/status", "rescue/vest/+/dispatch/ack",
            "rescue/+/+/event/sos/resolve",
            "rescue/camera/+/ack",
            "rescue/camera/+/event"
        }, new int[] { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 });
    }
    private void handle(String topic, String payload) {
        try {
            // The CT511N 4G module passes AT+MPUB's escaped quotes through
            // literally (\" instead of "), which would invalidate the JSON.
            // Normalize before parsing; safe for the helmet's simple payloads.
            payload = normalizeJson(payload);
            String[] parts = topic.split("/");
            if (parts.length < 4 || !"rescue".equals(parts[0])) return;
            if ("camera".equals(parts[1])) {
                if (topic.endsWith("/ack")) cameraCaptureService.acknowledge(parts[2], objectMapper.readValue(payload, CommandAckRequest.class));
                else if (topic.endsWith("/event")) {
                    if (objectMapper.readTree(payload).has("detections")) visionEventService.recordBatch(objectMapper.readValue(payload, VisionBatchEventRequest.class));
                    else visionEventService.record(objectMapper.readValue(payload, VisionEventRequest.class));
                }
                return;
            }
            if (!"helmet".equals(parts[1]) && !"vest".equals(parts[1])) return;
            String deviceId = parts[2];
            if (topic.endsWith("/status") && payload.contains("\"offline\"")) { devicePresenceService.markOffline(deviceId); return; }
            devicePresenceService.touch(deviceId);
            if (topic.endsWith("/status") && navigationServices != null) {
                var state = objectMapper.readTree(payload);
                if (state.has("navigationConfirmed") && !state.path("navigationConfirmed").asBoolean(true))
                    navigationServices.ifAvailable(service -> service.reconcileAfterRestart(deviceId));
            }
            if (topic.endsWith("/event/sos/resolve")) {
                // Device-side SOS cancel: resolve all OPEN SOS events for it.
                sosEventService.resolveOpenForDevice(deviceId);
                return;
            }
            if (topic.endsWith("/telemetry")) {
                TelemetryRequest request = objectMapper.readValue(payload, TelemetryRequest.class);
                if (!deviceId.equals(request.deviceId())) throw new IllegalArgumentException("topic deviceId does not match payload");
                telemetryService.accept(request);
            } else if (topic.endsWith("/event/sos")) {
                SosEventRequest request = objectMapper.readValue(payload, SosEventRequest.class);
                if (!deviceId.equals(request.deviceId())) throw new IllegalArgumentException("topic deviceId does not match payload");
                sosEventService.record(request);
            } else if (topic.endsWith("/dispatch/ack")) {
                dispatchTaskService.acknowledge(deviceId, objectMapper.readValue(payload, DispatchAckRequest.class));
            } else if (topic.endsWith("/ack")) {
                CommandAckRequest ack = objectMapper.readValue(payload, CommandAckRequest.class);
                if (navigationServices != null && ("NAVIGATE".equals(ack.command()) || "NAV_CANCEL".equals(ack.command())))
                    navigationServices.ifAvailable(service -> service.acknowledge(deviceId, ack));
                else commandService.acknowledge(deviceId, ack);
            }
        } catch (Exception e) { log.warn("Ignored invalid MQTT message on {}: {}", topic, e.getMessage()); }
    }
    private static String normalizeJson(String raw) {
        // The CT511N 4G module sends AT+MPUB message bytes verbatim, so a JSON
        // payload typed with escaped quotes arrives as \"...\" instead of "...".
        // Replace the sequence; the helmet's telemetry/events are simple
        // numbers + short strings, so no legitimate \" escapes are affected.
        return raw == null ? raw : raw.replace("\\\"", "\"");
    }
    @Override public void stop() { try { if (client != null && client.isConnected()) client.disconnect(); } catch (MqttException e) { log.warn("MQTT disconnect failed", e); } finally { running = false; } }
    @Override public boolean isRunning() { return running; }
    public void publish(String topic, String payload) { try { if (client == null || !client.isConnected()) throw new IllegalStateException("MQTT bridge is disconnected"); client.publish(topic, new MqttMessage(payload.getBytes(StandardCharsets.UTF_8))); } catch (MqttException e) { throw new IllegalStateException("MQTT publish failed", e); } }
    @Override public boolean isAutoStartup() { return true; }
    @Override public int getPhase() { return 0; }

    @FunctionalInterface
    interface ClientFactory {
        MqttClient create(String broker, String clientId) throws MqttException;
    }
}
