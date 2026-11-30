package cn.juhang.rescue.geofence;
import java.util.List;
import org.springframework.data.jpa.repository.JpaRepository;
public interface GeofenceRepository extends JpaRepository<Geofence, Long> { List<Geofence> findByActiveTrueOrderByUpdatedAtDesc(); }
