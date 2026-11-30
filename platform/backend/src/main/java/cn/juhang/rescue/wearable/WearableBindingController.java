package cn.juhang.rescue.wearable;

import java.util.List;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PutMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.server.ResponseStatusException;

@RestController
@RequestMapping("/api/wearable-bindings")
public class WearableBindingController {
    private final WearableBindingService service;
    public WearableBindingController(WearableBindingService service) { this.service = service; }

    @GetMapping
    public List<WearableBinding> all() { return service.all(); }

    @PutMapping("/{helmetId}")
    public WearableBinding bind(@PathVariable String helmetId, @RequestBody BindRequest request) {
        try { return service.bind(helmetId, request.wristbandId(), request.wearerAccount()); }
        catch (IllegalArgumentException exception) { throw new ResponseStatusException(HttpStatus.BAD_REQUEST, exception.getMessage()); }
    }

    @DeleteMapping("/{helmetId}")
    public void unbind(@PathVariable String helmetId) { service.unbind(helmetId); }

    public record BindRequest(String wristbandId, String wearerAccount) { }
}
