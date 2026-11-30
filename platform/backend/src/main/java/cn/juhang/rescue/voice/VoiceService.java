package cn.juhang.rescue.voice;

import com.fasterxml.jackson.databind.JsonNode;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import org.springframework.stereotype.Service;

/** Voice orchestration for the four relay-compatible endpoints. */
@Service
public class VoiceService {
  private final DashScopeClient dash;
  private final BaiduTtsClient baidu;
  private final MissionPromptContextAppender promptAppender;
  private final TtsAudioService ttsAudio;
  private final VoiceProperties props;

  /** Multi-turn memory keyed by the device token (mirrors the relay's Map). */
  private final Map<String, Deque<Map<String, String>>> conversations = new ConcurrentHashMap<>();

  public VoiceService(DashScopeClient dash, BaiduTtsClient baidu,
                      MissionPromptContextAppender promptAppender,
                      TtsAudioService ttsAudio, VoiceProperties props) {
    this.dash = dash;
    this.baidu = baidu;
    this.promptAppender = promptAppender;
    this.ttsAudio = ttsAudio;
    this.props = props;
  }

  /**
   * 生成设备端播报用的音频：优先百度 TTS 并直接透传 MP3（设备 ESP8266Audio 原生可播，
   * 且已实测与本地“询问天气”播报路径一致、声音正常）；未配置百度时回退 DashScope 的 PCM16 WAV。
   */
  private Map<String, Object> deviceAudio(String text) throws Exception {
    if (baidu != null && baidu.isConfigured()) {
      return ttsAudioResultMp3(baidu.synthesizeMp3(text));
    }
    byte[] pcm = ttsAudio.download(String.valueOf(dash.synthesize(text).get("url")));
    return ttsAudioResult(pcm);
  }

  /** 把百度 MP3 字节存为 /tts-out/<uuid>.mp3 并返回其 URL 路径。 */
  private Map<String, Object> ttsAudioResultMp3(byte[] mp3) throws Exception {
    String path = ttsAudio.storeMp3(mp3);
    Map<String, Object> audio = new LinkedHashMap<>();
    audio.put("url", path);
    return audio;
  }

  /**
   * Stores the PCM16 WAV and returns the local /tts-out URL the helmet downloads
   * from. Used only for the DashScope fallback path.
   */
  private Map<String, Object> ttsAudioResult(byte[] pcm16Wav) throws Exception {
    String path = ttsAudio.storePcm(pcm16Wav);
    Map<String, Object> audio = new LinkedHashMap<>();
    audio.put("url", path);
    return audio;
  }

  private String systemPrompt(JsonNode helmet, JsonNode vest) {
    String base = """
        你是'炬航'智能救援协同装备的语音助手，服务于一线救援人员（消防员、搜救队员、救护员等）。
        用户是正在执行救援任务的救援人员，佩戴着这顶智能头盔。回答要站在救援人员的立场，帮他高效、安全地完成任务。
        中文，像对讲机一样简短自然，适合语音播报。回答控制在两句话以内：先给最关键的一句行动建议，再补一条关键细节；保持专业、果断的救援语气，不要客套，不要罗列。
        面对问题，给出一线救援能用上的专业建议：风险评估、搜索策略、现场处置、被困人员标记、协同指挥、自我保护等。
        先说最关键的一句行动建议，再补一两条细节，别罗列一长串。
        记住对话上下文，用户追问时接着深入。
        缺少数据时基于常见救援场景给稳妥建议，别机械说'数据不足'。
        涉及专业医疗处置、危险化学品、火场等必须专业判断时，提醒以专业救援指挥为准，但仍给一个能马上做的动作。
        头盔状态：%s
        救援衣状态：%s"""
        .formatted(jsonOrEmpty(helmet), jsonOrEmpty(vest));
    return promptAppender.appendTo(base);
  }

  private String jsonOrEmpty(JsonNode node) {
    return node == null || node.isMissingNode() || node.isNull() ? "{}" : node.toString();
  }

  public String textTurn(String question, JsonNode helmet, JsonNode vest) throws Exception {
    return dash.chat(systemPrompt(helmet, vest), List.of(), clip(question, props.maxQuestionLength()));
  }

  public Map<String, Object> tts(String text) throws Exception {
    // Helmet audio keeps the short prompt limit and the low-bandwidth µ-law path.
    String clipped = clip(text, props.maxTtsTextLength());
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("text", clipped);
    result.put("audio", deviceAudio(clipped));
    return result;
  }

  /** Browser TTS: keep the original PCM16 WAV instead of the helmet's 8 kHz mu-law conversion. */
  public Map<String, Object> webTts(String text) throws Exception {
    // Browser audio has its own longer limit and keeps the original PCM16 WAV.
    String clipped = clip(text, props.maxWebTtsTextLength());
    // Web assistant uses its own friendlier voice; helmet TTS remains Cherry.
    Map<String, Object> synthesized = dash.synthesize(clipped, props.webTtsVoice());
    byte[] pcmWav = ttsAudio.download(String.valueOf(synthesized.get("url")));
    Map<String, Object> audio = new LinkedHashMap<>();
    audio.put("url", ttsAudio.storePcm(pcmWav));
    audio.put("format", "audio/wav");
    audio.put("quality", "pcm16");
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("text", clipped);
    result.put("audio", audio);
    return result;
  }

  public Map<String, Object> textVoice(String question, JsonNode helmet, JsonNode vest) throws Exception {
    String reply = textTurn(question, helmet, vest);
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("question", clip(question, props.maxQuestionLength()));
    result.put("reply", reply);
    result.put("audio", deviceAudio(reply));
    return result;
  }

  public Map<String, Object> voiceTurn(String audioBase64, String mimeType, JsonNode helmet,
                                       JsonNode vest, String deviceKey) throws Exception {
    String normalized = ttsAudio.normalizeForAsr(audioBase64);
    String transcript = dash.transcribe(normalized, mimeType);
    Deque<Map<String, String>> history =
        conversations.computeIfAbsent(deviceKey, k -> new ArrayDeque<>());
    String reply = dash.chat(systemPrompt(helmet, vest), new ArrayList<>(history), transcript);
    Map<String, Object> audio = deviceAudio(reply);

    history.addLast(Map.of("role", "user", "content", transcript));
    history.addLast(Map.of("role", "assistant", "content", reply));
    while (history.size() > props.maxHistoryMessages()) {
      history.removeFirst();
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("transcript", transcript);
    result.put("reply", reply);
    result.put("audio", audio);
    return result;
  }

  private String clip(String value, int limit) {
    return value == null ? "" : (value.length() > limit ? value.substring(0, limit) : value);
  }
}
