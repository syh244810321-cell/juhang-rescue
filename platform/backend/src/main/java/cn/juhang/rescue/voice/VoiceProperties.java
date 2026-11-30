package cn.juhang.rescue.voice;

import org.springframework.boot.context.properties.ConfigurationProperties;

/** Voice configuration, mirroring the legacy Node cloud-relay's .env. */
@ConfigurationProperties("rescue.voice")
public record VoiceProperties(
    String dashscopeApiKey,
    String dashscopeApiBaseUrl,
    String dashscopeTtsBaseUrl,
    String ttsModel,
    String ttsVoice,
    String webTtsVoice,
    String deviceToken,
    int maxHistoryMessages,
    int maxQuestionLength,
    int maxTtsTextLength,
    int maxWebTtsTextLength,
    String ttsCacheDirectory,
    // 百度语音合成（TTS）：用于设备端远程语音指导播报，替代 DashScope。
    String baiduAppId,
    String baiduApiKey,
    String baiduSecretKey,
    int baiduTtsPer,
    int baiduTtsSpd,
    int baiduTtsPit,
    int baiduTtsVol
) {}
