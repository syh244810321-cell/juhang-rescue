package cn.juhang.rescue.voice;

import java.io.IOException;
import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.util.Base64;
import java.util.UUID;
import org.springframework.stereotype.Service;

/**
 * Turns a DashScope TTS audio URL into a small mu-law WAV served from a local
 * path ({@code /tts-out/<uuid>.wav}), so the helmet downloads 16 KB/s-rate audio
 * instead of ~32 KB/s PCM16 and playback never outruns the 4G UART. Also undoes
 * the mu-law on the firmware's upload so the DashScope ASR (which rejects
 * mu-law) sees plain PCM16.
 */
@Service
public class TtsAudioService {

  private final VoiceProperties props;
  private final HttpClient http =
      HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(10)).build();

  public TtsAudioService(VoiceProperties props) {
    this.props = props;
  }

  /** Downloads the DashScope PCM16 WAV and returns it compressed to mu-law. */
  public byte[] fetchUlaw(byte[] pcm16Wav) {
    return UlawCodec.pcm16ToUlawWav(pcm16Wav);
  }

  /** Decodes the firmware's mu-law upload back to a PCM16 WAV for ASR. */
  public byte[] decodeUpload(byte[] ulawWav) {
    return UlawCodec.ulawWavToPcm16Wav(ulawWav);
  }

  /**
   * Prepares a firmware upload for the DashScope ASR endpoint: base64 -> WAV,
   * and if it is mu-law (compressed on the helmet) decode it back to PCM16 so
   * DashScope can read it. A plain PCM16 upload passes through untouched.
   */
  public String normalizeForAsr(String audioBase64) {
    byte[] raw;
    try {
      raw = Base64.getDecoder().decode(audioBase64);
    } catch (IllegalArgumentException e) {
      return audioBase64; // not valid base64; let DashScope fail with context
    }
    UlawCodec.Wav wav;
    try {
      wav = UlawCodec.parseWav(raw);
    } catch (IllegalArgumentException e) {
      return audioBase64; // not a WAV; pass through unchanged
    }
    if (!wav.isUlaw()) return audioBase64;
    byte[] pcm = UlawCodec.ulawWavToPcm16Wav(raw);
    return Base64.getEncoder().encodeToString(pcm);
  }

  /** Downloads a URL body (DashScope TTS audio). */
  public byte[] download(String url) throws Exception {
    HttpRequest request = HttpRequest.newBuilder(URI.create(url))
        .timeout(Duration.ofSeconds(30))
        .GET()
        .build();
    HttpResponse<byte[]> response =
        http.send(request, HttpResponse.BodyHandlers.ofByteArray());
    if (response.statusCode() >= 400) {
      throw new IllegalStateException("TTS audio download HTTP " + response.statusCode());
    }
    return response.body();
  }

  /** Stores a mu-law WAV as /tts-out/<uuid>.wav and returns its URL path. */
  public String storeUlaw(byte[] ulawWav) throws IOException {
    Files.createDirectories(cacheDir());
    cleanupOld();
    String name = UUID.randomUUID().toString().replace("-", "") + ".wav";
    Files.write(cacheDir().resolve(name), ulawWav);
    return "/tts-out/" + name;
  }

  /** Stores the original PCM16 WAV for browser playback at full quality. */
  public String storePcm(byte[] pcmWav) throws IOException {
    Files.createDirectories(cacheDir());
    cleanupOld();
    String name = "web-" + UUID.randomUUID().toString().replace("-", "") + ".wav";
    Files.write(cacheDir().resolve(name), pcmWav);
    return "/tts-out/" + name;
  }

  /** Stores a Baidu MP3 clip for the helmet to download and play (no decode needed). */
  public String storeMp3(byte[] mp3) throws IOException {
    Files.createDirectories(cacheDir());
    cleanupOld();
    String name = UUID.randomUUID().toString().replace("-", "") + ".mp3";
    Files.write(cacheDir().resolve(name), mp3);
    return "/tts-out/" + name;
  }

  /** Reads a previously stored mu-law WAV by its file name. */
  public byte[] readStored(String name) throws IOException {
    Path file = cacheDir().resolve(name).normalize();
    if (!file.startsWith(cacheDir().normalize()) || !Files.isRegularFile(file)) {
      throw new IllegalArgumentException("No such audio file.");
    }
    return Files.readAllBytes(file);
  }

  private Path cacheDir() {
    return Path.of(props.ttsCacheDirectory());
  }

  /** Removes files older than 10 minutes so the demo never leaks disk. */
  private void cleanupOld() throws IOException {
    long cutoff = System.currentTimeMillis() - Duration.ofMinutes(10).toMillis();
    try (var stream = Files.list(cacheDir())) {
      stream.filter(Files::isRegularFile)
          .filter(p -> {
            try {
              return Files.getLastModifiedTime(p).toMillis() < cutoff;
            } catch (IOException e) {
              return false;
            }
          })
          .forEach(p -> {
            try {
              Files.deleteIfExists(p);
            } catch (IOException ignored) {
              // best effort
            }
          });
    }
  }
}
