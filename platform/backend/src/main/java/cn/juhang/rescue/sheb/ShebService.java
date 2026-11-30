package cn.juhang.rescue.sheb;

import cn.juhang.rescue.device.DevicePresenceService;
import cn.juhang.rescue.telemetry.TelemetryRequest;
import java.time.OffsetDateTime;
import java.util.List;
import java.util.Optional;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

/**
 * 设备模块自检（上线后各传感器/模块是否启动）的读写服务。
 *
 * 两条写入路径：
 *  1) 固件开机自检后，主动 POST /api/sheb 上报各模块 OK/FAIL（最权威，覆盖全部 7 个模块）。
 *  2) 后端在「设备离线→上线」跳变时，根据本次遥测实时派生 4 个可推断模块
 *     （温湿度/心率血氧/电量/GPS）写一行，作为未刷新固件时的兜底。
 */
@Service
public class ShebService {
    private final ShebRepository repository;
    private final DevicePresenceService presenceService;

    public ShebService(ShebRepository repository, DevicePresenceService presenceService) {
        this.repository = repository;
        this.presenceService = presenceService;
    }

    /** 路径 1：固件显式上报的自检结果。 */
    @Transactional
    public Sheb recordSelfCheck(SelfCheckDto dto) {
        presenceService.touch(dto.deviceId());
        Sheb s = new Sheb(dto.deviceId(), dto.recordTime());
        s.setTempHumiditySensor(trim(dto.tempHumiditySensor()));
        s.setHeartRateSpo2Sensor(trim(dto.heartRateSpo2Sensor()));
        s.setBatteryModule(trim(dto.batteryModule()));
        s.setGps(trim(dto.gps()));
        s.setCompass(trim(dto.compass()));
        s.setCamera(trim(dto.camera()));
        s.setGyroscope(trim(dto.gyroscope()));
        s.setLightSensor(trim(dto.lightSensor()));
        s.setWarningLight(trim(dto.warningLight()));
        return repository.save(s);
    }

    /** 路径 2：设备上线跳变时，按本次遥测派生可推断模块的状态写一行（兜底）。 */
    @Transactional
    public Sheb recordOnlineDerived(String deviceId, TelemetryRequest r) {
        Sheb s = new Sheb(deviceId, OffsetDateTime.now());
        fillDerivedFlags(s, r);
        // 摄像头/陀螺仪/光敏传感器不在遥测里，留空待固件显式上报
        // 警示灯：从遥测的 lightOn 派生（开=已启动 / 关=未启动）
        s.setWarningLight(flag(r.lightOn() != null && r.lightOn()));
        return repository.save(s);
    }

    /**
     * 路径 3：设备保持在线期间，每次收到遥测都把当前已有效的模块更新为 OK。
     * 解决上线那一刻某模块（GPS/心率血氧等）尚未就绪导致 sheb 永久显示 FAIL，
     * 而后续遥测已正常的问题。只升级不降级，避免传感器暂时无数据就被标为失败。
     */
    @Transactional
    public void updateDerivedFromTelemetry(String deviceId, TelemetryRequest r) {
        Optional<Sheb> opt = latestByDevice(deviceId);
        if (opt.isEmpty()) {
            recordOnlineDerived(deviceId, r);
            return;
        }
        Sheb s = opt.get();
        // 温湿度：当前有效则置 OK
        if (r.temperature() != null && !r.temperature().isNaN() && r.humidity() != null && !r.humidity().isNaN()) {
            s.setTempHumiditySensor("OK");
        }
        // 心率血氧：模块已初始化并上报则置 OK（读数为 0 仅表示当前未检测到手指，不代表模块未启动）
        if (r.heartRate() != null || r.spo2() != null) {
            s.setHeartRateSpo2Sensor("OK");
        }
        // 电量：当前有效则置 OK
        if (r.battery() != null && r.battery() > 0) {
            s.setBatteryModule("OK");
        }
        // GPS：当前有非零坐标则置 OK
        if (r.latitude() != null && r.longitude() != null && (r.latitude() != 0.0 || r.longitude() != 0.0)) {
            s.setGps("OK");
        }
        // 电子罗盘：当前有航向则置 OK
        if (r.heading() != null) {
            s.setCompass("OK");
        }
        // 警示灯：当前开关状态写回（开=已启动 / 关=未启动），只升级不降级
        if (r.lightOn() != null) {
            s.setWarningLight(r.lightOn() ? "OK" : "FAIL");
        }
        repository.save(s);
    }

    private static void fillDerivedFlags(Sheb s, TelemetryRequest r) {
        s.setTempHumiditySensor(flag(r.temperature() != null && !r.temperature().isNaN() && r.humidity() != null && !r.humidity().isNaN()));
        // 心率血氧模块：只要遥测里包含这两个字段（即使是 0）就说明模块已初始化；null 才表示未装/未启动
        s.setHeartRateSpo2Sensor(flag(r.heartRate() != null || r.spo2() != null));
        s.setBatteryModule(flag(r.battery() != null && r.battery() > 0));
        s.setGps(flag(r.latitude() != null && r.longitude() != null && (r.latitude() != 0.0 || r.longitude() != 0.0)));
        s.setCompass(flag(r.heading() != null));
    }

    @Transactional(readOnly = true)
    public List<Sheb> recent() { return repository.findTop100ByOrderByRecordTimeDesc(); }

    @Transactional(readOnly = true)
    public List<Sheb> recentByDevice(String deviceId) { return repository.findByDeviceIdOrderByRecordTimeDesc(deviceId); }

    @Transactional(readOnly = true)
    public Optional<Sheb> latestByDevice(String deviceId) {
        List<Sheb> list = repository.findByDeviceIdOrderByRecordTimeDesc(deviceId);
        return list.isEmpty() ? Optional.empty() : Optional.of(list.get(0));
    }

    private static String trim(String v) { return v == null ? null : v.trim(); }
    private static String flag(boolean ok) { return ok ? "OK" : "FAIL"; }
}
