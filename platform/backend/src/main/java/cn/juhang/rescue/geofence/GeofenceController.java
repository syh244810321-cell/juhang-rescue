package cn.juhang.rescue.geofence;
import jakarta.validation.Valid;
import java.util.List;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
@RestController @CrossOrigin @RequestMapping("/api/geofences")
public class GeofenceController {
 private final GeofenceService service; public GeofenceController(GeofenceService service){this.service=service;}
 @GetMapping public List<Geofence> list(){return service.list();}
 @PostMapping @ResponseStatus(HttpStatus.CREATED) public Geofence create(@Valid @RequestBody GeofenceRequest r){return service.create(r);}
 @PutMapping("/{id}") public Geofence update(@PathVariable Long id,@Valid @RequestBody GeofenceRequest r){return service.update(id,r);}
 @DeleteMapping("/{id}") @ResponseStatus(HttpStatus.NO_CONTENT) public void delete(@PathVariable Long id){service.delete(id);}
 @ExceptionHandler(GeofenceService.NotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND) void notFound(){}
}
