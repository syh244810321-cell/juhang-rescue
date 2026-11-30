package cn.juhang.rescue.voice;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.net.URI;
import java.net.URLEncoder;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.concurrent.atomic.AtomicLong;
import org.springframework.stereotype.Component;

/**
 * 百度语音合成（TTS）客户端，用于把“远程语音指导”等下发文本合成音频。
 *
 * <p>关键设计：本客户端直接把百度返回的 <b>MP3 原始字节</b>透传给设备播放，
 * <b>不做任何解码</b>。原因：① ESP32 固件的 {@code AudioManager::set_voice} 走
 * ESP8266Audio，已实测能直接播放百度 MP3（设备端“询问天气”等本地播报即用此路径，声音正常）；
 * 而早期把 MP3 用 jlayer 解码成 PCM16 WAV 后再下发时，解码产出的 PCM 全为 0（静音），
 * 导致网页端下发的语音指导播放无声。透传 MP3 既彻底规避该静音 bug，又省去设备端本就紧张的
 * DRAM（解码 MP3 需连续内存，易触发 SSL OOM），且文件更小、下载更快。
 * </p>
 *
 * <p>统一用 {@code aue=3}(MP3)：百度 WAV(aue=6) 短文本会偶发返回空音频，MP3 输出稳定。</p>
 *
 * <p>注意：百度要求 {@code tex} 以 GBK 编码后再做 URL 编码，否则中文会变成乱码。</p>
 */
@Component
public class BaiduTtsClient {

  private static final String TOKEN_URL = "https://aip.baidubce.com/oauth/2.0/token";
  // 短文本在线合成（<1024 GBK 字节，约 60 汉字/次）。字段用 lan/tok，tex 需 GBK 编码后 URL 编码。
  private static final String TTS_URL = "https://tsn.baidu.com/text2audio";
  private static final Charset GBK = Charset.forName("GBK");

  private final VoiceProperties props;
  private final ObjectMapper mapper = new ObjectMapper();
  private final HttpClient http =
      HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(10)).build();

  private volatile String cachedToken;
  private final AtomicLong tokenExpiry = new AtomicLong(0);

  public BaiduTtsClient(VoiceProperties props) {
    this.props = props;
  }

  /** 是否已配置百度凭证（缺其一即视为未配置，回退到 DashScope）。 */
  public boolean isConfigured() {
    return props.baiduApiKey() != null && !props.baiduApiKey().isBlank()
        && props.baiduSecretKey() != null && !props.baiduSecretKey().isBlank();
  }

  private String getToken() throws Exception {
    long now = System.currentTimeMillis();
    if (cachedToken != null && now < tokenExpiry.get()) {
      return cachedToken;
    }
    String url = TOKEN_URL + "?grant_type=client_credentials"
        + "&client_id=" + props.baiduApiKey()
        + "&client_secret=" + props.baiduSecretKey();
    HttpRequest req = HttpRequest.newBuilder(URI.create(url))
        .timeout(Duration.ofSeconds(15)).GET().build();
    HttpResponse<String> resp = http.send(req, HttpResponse.BodyHandlers.ofString(StandardCharsets.UTF_8));
    if (resp.statusCode() >= 400) {
      throw new IllegalStateException("百度 token 请求 HTTP " + resp.statusCode());
    }
    JsonNode node = mapper.readTree(resp.body());
    if (node.has("error") || node.has("error_description")) {
      throw new IllegalStateException("百度 token 失败："
          + node.path("error_description").asText(node.path("error").asText("")));
    }
    String token = node.path("access_token").asText("");
    if (token.isEmpty()) {
      throw new IllegalStateException("百度 token 返回为空：" + resp.body());
    }
    long expiresIn = node.path("expires_in").asLong(0);
    // 提前 1 小时过期，避免边界时刻恰好失效导致下发失败
    tokenExpiry.set(now + Math.max(0, expiresIn - 3600) * 1000);
    cachedToken = token;
    return token;
  }

  /**
   * 合成语音，直接返回百度 {@code aue=3} 的 MP3 原始字节（设备端 ESP8266Audio 原生可播）。
   * 失败时百度返回 JSON（content-type 为 application/json，或首字节为 '{'），据此抛错。
   */
  public byte[] synthesizeMp3(String text) throws Exception {
    String token = getToken();
    String tex = URLEncoder.encode(text, "GBK");
    StringBuilder body = new StringBuilder();
    body.append("tex=").append(tex);
    body.append("&lan=zh");
    body.append("&cuid=rescue-command");
    body.append("&ctp=1");
    body.append("&tok=").append(token);
    body.append("&spd=").append(props.baiduTtsSpd());
    body.append("&pit=").append(props.baiduTtsPit());
    body.append("&vol=").append(props.baiduTtsVol());
    body.append("&per=").append(props.baiduTtsPer());
    body.append("&aue=3"); // mp3（设备原生支持，避免后端解码成静音）
    HttpRequest req = HttpRequest.newBuilder(URI.create(TTS_URL))
        .timeout(Duration.ofSeconds(30))
        .header("Content-Type", "application/x-www-form-urlencoded")
        .POST(HttpRequest.BodyPublishers.ofString(body.toString(), GBK))
        .build();
    HttpResponse<byte[]> resp = http.send(req, HttpResponse.BodyHandlers.ofByteArray());
    byte[] raw = resp.body();
    if (raw == null || raw.length == 0) {
      throw new IllegalStateException("百度 TTS 返回空音频");
    }
    // 失败时百度返回 JSON（content-type 为 application/json，或首字节为 '{'）
    String ct = resp.headers().firstValue("content-type").orElse("");
    boolean looksJson = ct.contains("application/json") || (raw.length > 1 && raw[0] == '{');
    if (looksJson) {
      String msg = mapper.readTree(raw).path("err_msg").asText(
          mapper.readTree(raw).path("err_detail").asText("未知错误"));
      throw new IllegalStateException("百度 TTS 合成失败：" + msg);
    }
    // raw 即 MP3，直接透传给设备播放。简单校验帧头，避免把非音频字节下发。
    boolean looksMp3 = (raw.length >= 3 && raw[0] == 'I' && raw[1] == 'D' && raw[2] == '3')
        || (raw.length >= 2 && (raw[0] & 0xFF) == 0xFF && (raw[1] & 0xE0) == 0xE0);
    if (!looksMp3) {
      throw new IllegalStateException("百度 TTS 返回非 MP3 数据（长度 " + raw.length + "）");
    }
    return raw;
  }
}
