package cn.juhang.rescue.geofence;
import java.util.ArrayList;
import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
@Service
public class GeofenceService {
  private final GeofenceRepository repository;
  public GeofenceService(GeofenceRepository repository) { this.repository=repository; }
  @Transactional(readOnly=true) public List<Geofence> list() { return repository.findAll(); }
  @Transactional public Geofence create(GeofenceRequest r) { return repository.save(new Geofence(r)); }
  @Transactional public Geofence update(Long id, GeofenceRequest r) { Geofence f=repository.findById(id).orElseThrow(NotFoundException::new); f.update(r); return f; }
  @Transactional public void delete(Long id) { if (!repository.existsById(id)) throw new NotFoundException(); repository.deleteById(id); }
  @Transactional(readOnly=true) public List<String> warnings(double latitude, double longitude) {
    List<String> result = new ArrayList<>();
    for (Geofence f : repository.findByActiveTrueOrderByUpdatedAtDesc()) {
      if ("DANGER".equals(f.getType()) && isInside(f, latitude, longitude)) {
        result.add("进入危险围栏：" + f.getName());
      } else if ("MISSION".equals(f.getType()) && !isInside(f, latitude, longitude)) {
        result.add("离开任务执行区：" + f.getName());
      }
    }
    return result;
  }
  private static boolean isInside(Geofence f, double lat, double lng) {
    if (f.isPolygon()) return GeofenceEntryService.insidePolygon(lat, lng, f.points());
    return meters(lat, lng, f.getLatitude(), f.getLongitude()) <= f.getRadiusMeters();
  }
  private static double meters(double aLat, double aLon, double bLat, double bLon) { double x=Math.toRadians(bLon-aLon)*Math.cos(Math.toRadians((aLat+bLat)/2)); double y=Math.toRadians(bLat-aLat); return 6371000*Math.sqrt(x*x+y*y); }
  public static class NotFoundException extends RuntimeException {}
}
