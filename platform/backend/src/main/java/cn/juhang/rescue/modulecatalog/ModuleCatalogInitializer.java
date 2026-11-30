package cn.juhang.rescue.modulecatalog;

import java.util.List;
import org.springframework.boot.ApplicationArguments;
import org.springframework.boot.ApplicationRunner;
import org.springframework.stereotype.Component;

/**
 * 启动时空表则写入平台默认元件目录（与前端原静态清单一致）。
 * 已存在数据时不再覆盖，保证用户在界面上的增删持久生效。
 */
@Component
public class ModuleCatalogInitializer implements ApplicationRunner {
    private final ModuleCatalogRepository repository;

    public ModuleCatalogInitializer(ModuleCatalogRepository repository) {
        this.repository = repository;
    }

    @Override
    public void run(ApplicationArguments args) {
        if (repository.count() > 0) return;
        List<ModuleCatalogItem> defaults = List.of(
            // 救援衣
            new ModuleCatalogItem("VEST", "tempHumiditySensor", "温湿度传感器", "采集环境温湿度"),
            new ModuleCatalogItem("VEST", "heartRateSpo2Sensor", "心率血氧传感器", "采集心率与血氧"),
            new ModuleCatalogItem("VEST", "batteryModule", "电量检测模块", "采集电池电压 / 电量"),
            new ModuleCatalogItem("VEST", "gps", "GPS 定位", "卫星定位与授时"),
            new ModuleCatalogItem("VEST", "compass", "电子罗盘", "航向 / 方位指示"),
            new ModuleCatalogItem("VEST", "warningLight", "警示灯", "声光警示 / 状态指示"),
            // 救援头盔
            new ModuleCatalogItem("HELMET", "gps", "GPS 定位", "卫星定位与授时"),
            new ModuleCatalogItem("HELMET", "camera", "摄像头", "现场影像采集"),
            new ModuleCatalogItem("HELMET", "gyroscope", "陀螺仪", "姿态 / 跌倒检测"),
            new ModuleCatalogItem("HELMET", "lightSensor", "光敏传感器", "环境光照采集"),
            new ModuleCatalogItem("HELMET", "warningLight", "警示灯", "声光警示 / 状态指示")
        );
        repository.saveAll(defaults);
    }
}


