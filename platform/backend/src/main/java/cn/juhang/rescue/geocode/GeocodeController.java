package cn.juhang.rescue.geocode;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.net.URI;
import java.net.URLEncoder;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import org.springframework.beans.factory.annotation.Value;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.CrossOrigin;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RequestParam;
import org.springframework.web.bind.annotation.RestController;

/**
 * 高德「Web 服务」地理编码代理：前端通过本接口把地址名解析为 GCJ-02 经纬度，
 * 避免在前端直接暴露 Web 服务 Key，也绕开浏览器跨域限制。
 * 高德 Web 服务 Key 在 application.yml 的 amap.web.key 配置，可用环境变量 AMAP_WEB_KEY 覆盖。
 */
@RestController
@CrossOrigin
@RequestMapping("/api/geocode")
public class GeocodeController {
    private final String amapKey;
    private final ObjectMapper mapper = new ObjectMapper();
    private final HttpClient http = HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(10)).build();

    public GeocodeController(@Value("${rescue.amap.web.key:}") String amapKey) {
        this.amapKey = amapKey;
    }

    /** 地址名 -> 候选经纬度（GCJ-02）。优先 inputtips 联想（可按 location 地域偏置就近排序），无结果再用 geocode 精确编码兜底。 */
    @GetMapping("/search")
    public ResponseEntity<GeocodeResult> search(@RequestParam("keyword") String keyword,
            @RequestParam(value = "location", required = false) String location) {
        if (amapKey == null || amapKey.isBlank()) {
            return ResponseEntity.ok(new GeocodeResult("error", List.of(), "后端未配置高德 Web 服务 Key（amap.web.key）"));
        }
        if (keyword == null || keyword.isBlank()) {
            return ResponseEntity.ok(new GeocodeResult("ok", List.of(), null));
        }
        List<GeocodeItem> items = new ArrayList<>();
        String lastError = null;
        try {
            appendInputTips(keyword, location, items);   // 输入联想（POI 级），按 location 偏置就近
        } catch (Exception e) {
            lastError = e.getMessage();
        }
        if (items.isEmpty()) {
            try {
                appendGeocode(keyword, items); // 精确地址兜底
            } catch (Exception e) {
                lastError = e.getMessage();
            }
        }
        if (items.isEmpty() && lastError != null) {
            return ResponseEntity.ok(new GeocodeResult("error", List.of(), "地址解析失败：" + lastError));
        }
        return ResponseEntity.ok(new GeocodeResult("ok", items, null));
    }

    private void appendInputTips(String keyword, String location, List<GeocodeItem> items) throws Exception {
        String url = "https://restapi.amap.com/v3/assistant/inputtips?key=" + amapKey
                + "&datatype=all&citylimit=false&keywords=" + URLEncoder.encode(keyword, StandardCharsets.UTF_8);
        // 地域偏置：带 location（GCJ-02 经度,纬度）时，高德会按距离就近排序并提升附近同名地点权重，
        // 避免全国重名（如「下街村」）默认命中远处的同名村。
        if (location != null && !location.isBlank()) {
            url += "&location=" + URLEncoder.encode(location, StandardCharsets.UTF_8);
        }
        JsonNode root = getJson(url);
        if (!"1".equals(root.path("status").asText())) {
            throw new IllegalStateException(root.path("info").asText("高德返回错误") + " (" + root.path("infocode").asText("?") + ")");
        }
        JsonNode tips = root.path("tips");
        if (tips.isArray()) {
            for (JsonNode t : tips) {
                String name = t.path("name").asText("");
                String address = (t.path("district").asText("") + " " + t.path("address").asText("")).trim();
                GeocodeItem it = parseLocation(name, address, t.path("location").asText(""));
                if (it != null) items.add(it);
            }
        }
    }

    private void appendGeocode(String keyword, List<GeocodeItem> items) throws Exception {
        String url = "https://restapi.amap.com/v3/geocode/geo?key=" + amapKey
                + "&address=" + URLEncoder.encode(keyword, StandardCharsets.UTF_8);
        JsonNode root = getJson(url);
        if (!"1".equals(root.path("status").asText())) {
            throw new IllegalStateException(root.path("info").asText("高德返回错误") + " (" + root.path("infocode").asText("?") + ")");
        }
        JsonNode geocodes = root.path("geocodes");
        if (geocodes.isArray()) {
            for (JsonNode g : geocodes) {
                String name = g.path("formatted_address").asText("");
                GeocodeItem it = parseLocation(name, "", g.path("location").asText(""));
                if (it != null) items.add(it);
            }
        }
    }

    private GeocodeItem parseLocation(String name, String address, String loc) {
        if (loc == null || loc.isBlank()) return null;
        String[] parts = loc.split(",");
        if (parts.length != 2) return null;
        try {
            double lng = Double.parseDouble(parts[0].trim());
            double lat = Double.parseDouble(parts[1].trim());
            if (!(lng > 0) || !(lat > 0)) return null;       // 区域级结果无精确坐标则跳过
            return new GeocodeItem(name, address.trim(), lng, lat);
        } catch (NumberFormatException e) {
            return null;
        }
    }

    private JsonNode getJson(String url) throws Exception {
        HttpRequest request = HttpRequest.newBuilder(URI.create(url))
                .timeout(Duration.ofSeconds(10))
                .GET()
                .build();
        HttpResponse<String> resp = http.send(request, HttpResponse.BodyHandlers.ofString());
        if (resp.statusCode() >= 400) {
            throw new IllegalStateException("高德 HTTP " + resp.statusCode());
        }
        return mapper.readTree(resp.body());
    }

    public record GeocodeItem(String name, String address, double lng, double lat) {}
    public record GeocodeResult(String status, List<GeocodeItem> results, String message) {}
}
