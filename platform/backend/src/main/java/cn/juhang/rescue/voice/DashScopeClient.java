package cn.juhang.rescue.voice;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ArrayNode;
import com.fasterxml.jackson.databind.node.ObjectNode;
import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.List;
import java.util.Map;
import org.springframework.stereotype.Component;

/**
 * Direct DashScope (Aliyun Model Studio) client: ASR (qwen3-asr-flash), chat
 * (qwen-flash) and TTS (qwen3-tts-flash). Replicates the requests the legacy
 * Node cloud-relay made, so the firmware API surface is unchanged.
 */
@Component
public class DashScopeClient {
  private static final String ASR_MODEL = "qwen3-asr-flash";
  private static final String CHAT_MODEL = "qwen-flash";

  private final VoiceProperties props;
  private final ObjectMapper mapper = new ObjectMapper();
  private final HttpClient http =
      HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(10)).build();

  public DashScopeClient(VoiceProperties props) {
    this.props = props;
  }

  private JsonNode postJson(String url, JsonNode body) throws Exception {
    if (props.dashscopeApiKey() == null || props.dashscopeApiKey().isBlank()) {
      throw new IllegalStateException("DASHSCOPE_API_KEY is missing.");
    }
    HttpRequest request = HttpRequest.newBuilder(URI.create(url))
        .timeout(Duration.ofSeconds(30))
        .header("Authorization", "Bearer " + props.dashscopeApiKey())
        .header("Content-Type", "application/json")
        .POST(HttpRequest.BodyPublishers.ofString(mapper.writeValueAsString(body), StandardCharsets.UTF_8))
        .build();
    HttpResponse<String> response = http.send(request, HttpResponse.BodyHandlers.ofString());
    if (response.statusCode() >= 400) {
      throw new IllegalStateException("DashScope HTTP " + response.statusCode() + ": " + response.body());
    }
    return mapper.readTree(response.body());
  }

  /** ASR: base64 WAV -> Chinese transcript. */
  public String transcribe(String audioBase64, String mimeType) throws Exception {
    String supported = "audio/wav".equals(mimeType) ? "audio/wav" : "audio/mpeg";
    ObjectNode body = mapper.createObjectNode();
    body.put("model", ASR_MODEL);
    ObjectNode input = body.putObject("input");
    ArrayNode messages = input.putArray("messages");
    ObjectNode msg = messages.addObject();
    msg.put("role", "user");
    ArrayNode content = msg.putArray("content");
    content.addObject().put("audio", "data:" + supported + ";base64," + audioBase64);
    ObjectNode parameters = body.putObject("parameters");
    parameters.put("result_format", "message");
    ObjectNode asr = parameters.putObject("asr_options");
    asr.put("language", "zh");
    asr.put("enable_itn", true);

    JsonNode response = postJson(props.dashscopeApiBaseUrl() + "/services/aigc/multimodal-generation/generation", body);
    JsonNode contentNode = response.path("output").path("choices").path(0).path("message").path("content");
    StringBuilder transcript = new StringBuilder();
    if (contentNode.isTextual()) {
      transcript.append(contentNode.asText());
    } else if (contentNode.isArray()) {
      contentNode.forEach(item -> { if (item.has("text")) transcript.append(item.get("text").asText()); });
    }
    return transcript.toString().trim();
  }

  /** Chat: system prompt + history + question -> concise reply. */
  public String chat(String systemPrompt, List<Map<String, String>> history, String question) throws Exception {
    ObjectNode body = mapper.createObjectNode();
    body.put("model", CHAT_MODEL);
    ObjectNode input = body.putObject("input");
    ArrayNode messages = input.putArray("messages");
    messages.addObject().put("role", "system").put("content", systemPrompt);
    for (Map<String, String> turn : history) {
      messages.addObject().put("role", turn.get("role")).put("content", turn.get("content"));
    }
    messages.addObject().put("role", "user").put("content", question);
    ObjectNode parameters = body.putObject("parameters");
    parameters.put("result_format", "message");
    parameters.put("temperature", 0.3);
    parameters.put("max_tokens", 100);

    JsonNode response = postJson(props.dashscopeApiBaseUrl() + "/services/aigc/text-generation/generation", body);
    String reply = response.path("output").path("choices").path(0).path("message").path("content").asText("").trim();
    if (reply.isEmpty()) {
      throw new IllegalStateException("The language model returned no usable reply.");
    }
    return clip(reply, props.maxTtsTextLength());
  }

  /** Web command-centre chat. Kept separate from the helmet voice model so
   * changing web quality does not alter the firmware's voice behaviour. */
  public String webChat(String systemPrompt, String question, String model) throws Exception {
    return webChat(systemPrompt, List.of(), question, model);
  }

  /** Web chat with a short, explicitly scoped conversation history. The caller
   * is responsible for filtering sensitive fields before passing history. */
  public String webChat(String systemPrompt, List<Map<String, String>> history, String question, String model) throws Exception {
    ObjectNode body = mapper.createObjectNode();
    body.put("model", model == null || model.isBlank() ? "qwen-plus" : model);
    ObjectNode input = body.putObject("input");
    ArrayNode messages = input.putArray("messages");
    messages.addObject().put("role", "system").put("content", systemPrompt);
    if (history != null) {
      for (Map<String, String> turn : history) {
        String role = turn.get("role");
        String content = turn.get("content");
        if (("user".equals(role) || "assistant".equals(role)) && content != null && !content.isBlank()) {
          messages.addObject().put("role", role).put("content", content);
        }
      }
    }
    messages.addObject().put("role", "user").put("content", question);
    ObjectNode parameters = body.putObject("parameters");
    parameters.put("result_format", "message");
    parameters.put("temperature", 0.25);
    parameters.put("max_tokens", 900);
    JsonNode response = postJson(props.dashscopeApiBaseUrl() + "/services/aigc/text-generation/generation", body);
    String reply = response.path("output").path("choices").path(0).path("message").path("content").asText("").trim();
    if (reply.isEmpty()) throw new IllegalStateException("The language model returned no usable reply.");
    return reply;
  }

  /** On-demand single-image analysis for the command centre. */
  public String visionChat(String systemPrompt, String imageDescription, String imageDataUri, String model) throws Exception {
    ObjectNode body = mapper.createObjectNode();
    body.put("model", model == null || model.isBlank() ? "qwen-vl-plus" : model);
    ObjectNode input = body.putObject("input");
    ArrayNode messages = input.putArray("messages");
    messages.addObject().put("role", "system").put("content", systemPrompt);
    ObjectNode user = messages.addObject(); user.put("role", "user");
    ArrayNode content = user.putArray("content");
    content.addObject().put("image", imageDataUri);
    content.addObject().put("text", imageDescription);
    ObjectNode parameters = body.putObject("parameters");
    parameters.put("result_format", "message");
    parameters.put("temperature", 0.2);
    parameters.put("max_tokens", 900);
    JsonNode response = postJson(props.dashscopeApiBaseUrl() + "/services/aigc/multimodal-generation/generation", body);
    JsonNode contentNode = response.path("output").path("choices").path(0).path("message").path("content");
    if (contentNode.isTextual()) return contentNode.asText();
    if (contentNode.isArray()) {
      StringBuilder text = new StringBuilder();
      contentNode.forEach(item -> { if (item.has("text")) text.append(item.get("text").asText()); });
      if (text.length() > 0) return text.toString();
    }
    throw new IllegalStateException("The vision model returned no usable reply.");
  }

  /** TTS: text -> temporary audio URL. */
  public Map<String, Object> synthesize(String text) throws Exception {
    return synthesize(text, props.ttsVoice());
  }

  /** TTS with an explicit voice, keeping web and helmet voices independent. */
  public Map<String, Object> synthesize(String text, String voice) throws Exception {
    ObjectNode body = mapper.createObjectNode();
    body.put("model", props.ttsModel());
    ObjectNode input = body.putObject("input");
    input.put("text", text);
    input.put("voice", voice == null || voice.isBlank() ? props.ttsVoice() : voice);
    input.put("language_type", "Chinese");

    JsonNode response = postJson(props.dashscopeTtsBaseUrl() + "/services/aigc/multimodal-generation/generation", body);
    String url = response.path("output").path("audio").path("url").asText("");
    if (url.isEmpty()) {
      throw new IllegalStateException("The TTS service returned no audio URL.");
    }
    return Map.of(
        "url", url,
        "expiresAt", String.valueOf(response.path("output").path("audio").path("expires_at").asLong()));
  }

  private String clip(String value, int limit) {
    return value.length() > limit ? value.substring(0, limit) : value;
  }
}
