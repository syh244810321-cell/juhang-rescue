package cn.juhang.rescue.rescuetask;

import java.util.List;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;

@RestController
@CrossOrigin
@RequestMapping("/api/rescue-tasks")
public class RescueTaskController {
    private final RescueTaskService service;

    public RescueTaskController(RescueTaskService service) {
        this.service = service;
    }

    @GetMapping
    public List<RescueTask> list() {
        return service.list();
    }

    @PatchMapping("/{id}/finish")
    public RescueTask finish(@PathVariable Long id) {
        return service.finish(id);
    }

    @DeleteMapping("/{id}")
    @ResponseStatus(HttpStatus.NO_CONTENT)
    public void delete(@PathVariable Long id) {
        service.delete(id);
    }

    @ExceptionHandler(RescueTaskService.NotFoundException.class)
    @ResponseStatus(HttpStatus.NOT_FOUND)
    void notFound() {}
}
