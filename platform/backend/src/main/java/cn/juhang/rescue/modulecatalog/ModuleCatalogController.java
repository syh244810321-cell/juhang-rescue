package cn.juhang.rescue.modulecatalog;

import jakarta.validation.Valid;
import jakarta.validation.constraints.NotBlank;
import java.util.List;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.CrossOrigin;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.ResponseStatus;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.server.ResponseStatusException;

@RestController
@RequestMapping("/api/module-catalog")
@CrossOrigin
public class ModuleCatalogController {
    private final ModuleCatalogService service;
    public ModuleCatalogController(ModuleCatalogService service) { this.service = service; }

    /** 查询：不传 deviceType 返回全部，传了返回该类型。 */
    @GetMapping
    public List<ModuleCatalogItem> list(@RequestParam(required = false) String deviceType) {
        return deviceType == null || deviceType.isBlank() ? service.listAll() : service.listByType(deviceType);
    }

    /** 新增元件。 */
    @PostMapping
    @ResponseStatus(HttpStatus.CREATED)
    public ModuleCatalogItem add(@Valid @RequestBody ModuleCatalogRequest req) {
        try {
            return service.add(req.deviceType, req.moduleKey, req.label, req.description);
        } catch (IllegalArgumentException e) {
            throw new ResponseStatusException(HttpStatus.BAD_REQUEST, e.getMessage());
        }
    }

    /** 删除元件（按类型 + 标识）。 */
    @DeleteMapping("/{deviceType}/{moduleKey}")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void remove(@PathVariable String deviceType, @PathVariable String moduleKey) {
        service.remove(deviceType, moduleKey);
    }

    /** 新增请求体。 */
    public static class ModuleCatalogRequest {
        @NotBlank public String deviceType;
        @NotBlank public String moduleKey;
        @NotBlank public String label;
        public String description;
    }
}


