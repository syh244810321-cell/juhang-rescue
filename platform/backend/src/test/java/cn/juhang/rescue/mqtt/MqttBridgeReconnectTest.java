package cn.juhang.rescue.mqtt;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertInstanceOf;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import cn.juhang.rescue.camera.CameraCaptureService;
import cn.juhang.rescue.control.CommandService;
import cn.juhang.rescue.device.DevicePresenceService;
import cn.juhang.rescue.dispatch.DispatchTaskService;
import cn.juhang.rescue.events.SosEventService;
import cn.juhang.rescue.events.VisionEventService;
import cn.juhang.rescue.telemetry.TelemetryService;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.util.Arrays;
import java.util.List;
import org.eclipse.paho.client.mqttv3.MqttCallback;
import org.eclipse.paho.client.mqttv3.MqttCallbackExtended;
import org.eclipse.paho.client.mqttv3.MqttClient;
import org.junit.jupiter.api.Test;
import org.mockito.ArgumentCaptor;

class MqttBridgeReconnectTest {
    @Test
    void resubscribesAllDeviceTopicsAfterEveryConnection() throws Exception {
        MqttClient client = mock(MqttClient.class);
        String broker = "tcp://localhost:1883";
        MqttBridge bridge = new MqttBridge(
                new MqttProperties(true, broker, "reconnect-test", null, null),
                new ObjectMapper(),
                mock(TelemetryService.class),
                mock(SosEventService.class),
                mock(VisionEventService.class),
                mock(CommandService.class),
                mock(CameraCaptureService.class),
                mock(DevicePresenceService.class),
                mock(DispatchTaskService.class),
                (ignoredBroker, ignoredClientId) -> client);

        bridge.start();
        ArgumentCaptor<MqttCallback> callbackCaptor = ArgumentCaptor.forClass(MqttCallback.class);
        verify(client).setCallback(callbackCaptor.capture());
        MqttCallback callback = callbackCaptor.getValue();
        assertInstanceOf(MqttCallbackExtended.class, callback);

        try {
            MqttCallbackExtended extended = (MqttCallbackExtended) callback;
            extended.connectComplete(false, broker);
            extended.connectComplete(true, broker);

            ArgumentCaptor<String[]> topicsCaptor = ArgumentCaptor.forClass(String[].class);
            verify(client, times(2)).subscribe(topicsCaptor.capture(), any(int[].class));
            List<String[]> subscriptionSets = topicsCaptor.getAllValues();
            assertEquals(13, subscriptionSets.get(0).length);
            assertArrayEquals(subscriptionSets.get(0), subscriptionSets.get(1));
            assertTrue(Arrays.asList(subscriptionSets.get(0)).contains("rescue/helmet/+/telemetry"));
            assertTrue(Arrays.asList(subscriptionSets.get(0)).contains("rescue/vest/+/telemetry"));
        } finally {
            bridge.stop();
        }
    }
}
