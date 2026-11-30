package cn.juhang.rescue.geofence;
import jakarta.validation.constraints.*;
import java.util.List;
public record GeofenceRequest(
    @NotBlank @Size(max=80) String name,
    @Pattern(regexp="DANGER|SAFE|MISSION") String type,
    @Pattern(regexp="CIRCLE|POLYGON") String shapeType,
    @DecimalMin("-90.0") @DecimalMax("90.0") Double latitude,
    @DecimalMin("-180.0") @DecimalMax("180.0") Double longitude,
    @DecimalMin("10.0") @DecimalMax("10000.0") Double radiusMeters,
    List<List<Double>> points,
    Boolean active) {}
