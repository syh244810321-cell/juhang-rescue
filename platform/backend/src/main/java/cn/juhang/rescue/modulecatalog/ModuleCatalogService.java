package cn.juhang.rescue.modulecatalog;

import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class ModuleCatalogService {
    private final ModuleCatalogRepository repository;

    public ModuleCatalogService(ModuleCatalogRepository repository) {
        this.repository = repository;
    }

    /** 全部元件目录（按类型、名称排序）。 */
    public List<ModuleCatalogItem> listAll() {
        return repository.findAllByOrderByDeviceTypeAscLabelAsc();
    }

    /** 按设备类型查询。 */
    public List<ModuleCatalogItem> listByType(String deviceType) {
        return repository.findByDeviceTypeOrderByLabelAsc(deviceType);
    }

    /** 新增元件；同类型 moduleKey 已存在则抛异常。 */
    @Transactional
    public ModuleCatalogItem add(String deviceType, String moduleKey, String label, String description) {
        if (deviceType == null || deviceType.isBlank()) throw new IllegalArgumentException("设备类型必填");
        if (moduleKey == null || moduleKey.isBlank()) throw new IllegalArgumentException("元件标识必填");
        if (label == null || label.isBlank()) throw new IllegalArgumentException("元件名称必填");
        if (repository.existsByDeviceTypeAndModuleKey(deviceType, moduleKey)) {
            throw new IllegalArgumentException("该类型已存在元件标识：" + moduleKey);
        }
        ModuleCatalogItem item = new ModuleCatalogItem(deviceType, moduleKey.trim(), label.trim(),
                description == null ? "" : description.trim());
        return repository.save(item);
    }

    /** 删除元件（按 deviceType + moduleKey）。 */
    @Transactional
    public void remove(String deviceType, String moduleKey) {
        repository.deleteByDeviceTypeAndModuleKey(deviceType, moduleKey);
    }
}


