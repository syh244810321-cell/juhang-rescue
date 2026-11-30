package cn.juhang.rescue.voice;

import cn.juhang.rescue.auth.WebLoginService;
import cn.juhang.rescue.auth.DeviceTokenVerifier;
import com.fasterxml.jackson.databind.JsonNode;
import jakarta.servlet.http.HttpServletRequest;
import java.util.LinkedHashMap;
import java.util.Map;
import org.springframework.http.HttpStatus;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestHeader;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.server.ResponseStatusException;

/**
 * Voice endpoints, API-compatible with the legacy Node cloud-relay so the ESP32
 * firmware only needs its base URL changed. Auth mirrors the relay's
 * X-Device-Token header check; a missing or blank server token fails closed.
 * Full paths are written on each method because /health must live at the root
 * (the firmware probes {base}/health), not under /api.
 */
@RestController
public class VoiceController {
  private final VoiceService service;
  private final VoiceProperties props;
  private final TtsAudioService ttsAudio;
  private final WebLoginService loginService;

  public VoiceController(VoiceService service, VoiceProperties props, TtsAudioService ttsAudio,
                         WebLoginService loginService) {
    this.service = service;
    this.props = props;
    this.ttsAudio = ttsAudio;
    this.loginService = loginService;
  }

  private void checkAuth(HttpServletRequest request) {
    if (!DeviceTokenVerifier.matches(props.deviceToken(), request.getHeader("X-Device-Token"))) {
      throw new ResponseStatusException(HttpStatus.UNAUTHORIZED, "Unauthorized device.");
    }
  }

  @PostMapping("/api/text-turn")
  public Map<String, Object> textTurn(HttpServletRequest request, @RequestBody JsonNode body) throws Exception {
    checkAuth(request);
    String question = body.path("question").asText("");
    if (question.isBlank()) throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "question is required.");
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("question", question);
    result.put("reply", service.textTurn(question, body.path("helmet"), body.path("vest")));
    return result;
  }

  @PostMapping("/api/tts")
  public Map<String, Object> tts(HttpServletRequest request, @RequestBody JsonNode body) throws Exception {
    checkAuth(request);
    String text = body.path("text").asText("");
    if (text.isBlank()) throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "text is required.");
    return service.tts(text);
  }

  @PostMapping("/api/ai/tts")
  public Map<String, Object> webTts(@RequestHeader(name = "Authorization", required = false) String authorization,
                                    @RequestBody JsonNode body) throws Exception {
    if (!loginService.isValid(authorization)) {
      throw new ResponseStatusException(HttpStatus.UNAUTHORIZED, "登录会话已失效，请重新登录。");
    }
    String text = body.path("text").asText("");
    if (text.isBlank()) throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "text is required.");
    return service.webTts(text);
  }

  @PostMapping("/api/text-voice")
  public Map<String, Object> textVoice(HttpServletRequest request, @RequestBody JsonNode body) throws Exception {
    checkAuth(request);
    String question = body.path("question").asText("");
    if (question.isBlank()) throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "question is required.");
    return service.textVoice(question, body.path("helmet"), body.path("vest"));
  }

  @PostMapping("/api/voice-turn")
  public Map<String, Object> voiceTurn(HttpServletRequest request, @RequestBody JsonNode body) throws Exception {
    checkAuth(request);
    String audioBase64 = body.path("audioBase64").asText("");
    if (audioBase64.isBlank()) {
      throw new ResponseStatusException(HttpStatus.BAD_REQUEST, "audioBase64 is required.");
    }
    String mimeType = body.path("mimeType").asText("audio/wav");
    String deviceKey = request.getHeader("X-Device-Token");
    if (deviceKey == null || deviceKey.isBlank()) deviceKey = "default";
    return service.voiceTurn(audioBase64, mimeType, body.path("helmet"), body.path("vest"), deviceKey);
  }

  /**
   * Serves a stored mu-law TTS clip. The helmet resolves the /tts-out path it
   * received in the voice-turn response against its own base URL (WiFi hotspot
   * or 4G Peanuthull tunnel), so this works on either transport.
   *
   * <p>同时挂载 /tts-out 与 /api/tts-out：固件 base 带 /api 前缀，会请求
   * {base}/tts-out/...；本地直连时也可能用不带 /api 的地址，两者都要覆盖。</p>
   */
  @GetMapping({"/tts-out/{name}", "/api/tts-out/{name}"})
  public ResponseEntity<byte[]> ttsOut(@PathVariable String name) {
    try {
      byte[] wav = ttsAudio.readStored(name);
      // 百度透传的语音指导为 MP3（设备原生可播）；浏览器用的历史片段为 WAV。按后缀给正确 MIME。
      String mime = name.toLowerCase().endsWith(".mp3") ? "audio/mpeg" : "audio/wav";
      return ResponseEntity.ok()
          .contentType(MediaType.parseMediaType(mime))
          .contentLength(wav.length)
          .body(wav);
    } catch (IllegalArgumentException e) {
      throw new ResponseStatusException(HttpStatus.NOT_FOUND, "Audio clip not found.");
    } catch (Exception e) {
      throw new ResponseStatusException(HttpStatus.INTERNAL_SERVER_ERROR, "Audio read failed.");
    }
  }

  /** Kept so the firmware's health probe works after pointing at this backend. */
  @GetMapping("/health")
  public Map<String, Object> health() {
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("ok", true);
    result.put("service", "rescue-command-backend");
    result.put("configured", props.dashscopeApiKey() != null && !props.dashscopeApiKey().isBlank());
    return result;
  }
}
