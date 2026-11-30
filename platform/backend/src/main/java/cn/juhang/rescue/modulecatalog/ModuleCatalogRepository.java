package cn.juhang.rescue.modulecatalog;

import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;

public interface ModuleCatalogRepository extends JpaRepository<ModuleCatalogItem, Long> {
    List<ModuleCatalogItem> findByDeviceTypeOrderByLabelAsc(String deviceType);
    List<ModuleCatalogItem> findAllByOrderByDeviceTypeAscLabelAsc();
    boolean existsByDeviceTypeAndModuleKey(String deviceType, String moduleKey);
    void deleteByDeviceTypeAndModuleKey(String deviceType, String moduleKey);
}


