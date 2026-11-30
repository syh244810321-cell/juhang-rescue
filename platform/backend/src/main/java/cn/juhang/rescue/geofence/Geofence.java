package cn.juhang.rescue.geofence;

import com.fasterxml.jackson.core.type.TypeReference;
import com.fasterxml.jackson.databind.ObjectMapper;
import jakarta.persistence.*;
import java.time.OffsetDateTime;
import java.util.List;

/**
 * 电子围栏。CIRCLE：圆心+半径（老逻辑）；POLYGON：顶点列表（WGS-84，[lng,lat]）。
 * 多边形顶点存 pointsJson(TEXT)，后端射线法判定。
 */
@Entity
@Table(name = "geofences")
public class Geofence {
    private static final ObjectMapper JSON = new ObjectMapper();

    @Id @GeneratedValue(strategy = GenerationType.IDENTITY) private Long id;
    @Column(nullable = false, length = 80) private String name;
    @Column(nullable = false, length = 16) private String type;
    @Column(nullable = false, length = 8) private String shapeType = "CIRCLE";
    private double latitude;
    private double longitude;
    private double radiusMeters;
    @Column(columnDefinition = "TEXT") private String pointsJson;
    @Column(nullable = false) private boolean active = true;
    @Column(nullable = false) private OffsetDateTime updatedAt;

    protected Geofence() {}
    public Geofence(GeofenceRequest r) { update(r); }

    public void update(GeofenceRequest r) {
        name = r.name(); type = r.type(); active = r.active() == null || r.active(); updatedAt = OffsetDateTime.now();
        shapeType = "POLYGON".equals(r.shapeType()) ? "POLYGON" : "CIRCLE";
        if ("POLYGON".equals(shapeType)) {
            if (r.points() == null || r.points().size() < 3) throw new IllegalArgumentException("多边形围栏至少需要 3 个顶点");
            pointsJson = toJson(r.points());
            latitude = 0; longitude = 0; radiusMeters = 0;
        } else {
            if (r.latitude() == null || r.longitude() == null || r.radiusMeters() == null) throw new IllegalArgumentException("圆形围栏需要中心点与半径");
            latitude = r.latitude(); longitude = r.longitude(); radiusMeters = r.radiusMeters();
            pointsJson = null;
        }
    }

    /** 多边形顶点（[lng,lat] 数组），圆形返回 null。 */
    public List<double[]> points() {
        if (pointsJson == null) return null;
        try { return JSON.readValue(pointsJson, new TypeReference<List<double[]>>() {}); } catch (Exception e) { return null; }
    }

    public boolean isPolygon() { return "POLYGON".equals(shapeType); }

    private static String toJson(List<List<Double>> pts) {
        try { return JSON.writeValueAsString(pts); } catch (Exception e) { return null; }
    }

    public Long getId(){return id;} public String getName(){return name;} public String getType(){return type;}
    public String getShapeType(){return shapeType;} public double getLatitude(){return latitude;} public double getLongitude(){return longitude;}
    public double getRadiusMeters(){return radiusMeters;} public String getPointsJson(){return pointsJson;}
    public boolean isActive(){return active;} public OffsetDateTime getUpdatedAt(){return updatedAt;}
}
