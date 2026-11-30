package cn.juhang.rescue.voice;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * G.711 mu-law codec plus the small WAV helpers needed to shrink audio that
 * travels over the helmet's slow 4G UART (115200/230400 bps):
 *
 * <ul>
 *   <li><b>TTS download:</b> DashScope returns a PCM16 WAV URL. We resample it
 *       to 16 kHz and encode to 8-bit mu-law, halving the download while keeping
 *       the firmware's existing {@code kUlawTable} decoder playable. 16 kHz is
 *       the ceiling: mu-law playback drains 1 byte/sample = 16 KB/s at 16 kHz,
 *       which must stay under the ~23 KB/s 4G link rate or playback stutters.</li>
 *   <li><b>ASR upload:</b> the firmware uploads a 16 kHz mu-law WAV. DashScope
 *       ASR does not accept mu-law, so it is decoded back to PCM16 here.</li>
 * </ul>
 */
final class UlawCodec {

  /** Target sample rate for all audio that crosses the 4G link. */
  static final int TARGET_RATE = 16000;

  private UlawCodec() {}

  /**
   * Segment boundaries for G.711 mu-law encoding. Verified against the
   * firmware's {@code kUlawTable} (voice_clips.cpp) — decoding with
   * {@link #decodeSample} reproduces that table exactly, so the two ends are
   * guaranteed to be interoperable.
   */
  private static final int[] SEG_END = {0xFF, 0x1FF, 0x3FF, 0x7FF,
      0xFFF, 0x1FFF, 0x3FFF, 0x7FFF};

  /** Encode one signed 16-bit PCM sample to a mu-law byte (standard G.711). */
  static int encodeSample(int pcm) {
    int sign = pcm < 0 ? 0x80 : 0;
    int sample = pcm < 0 ? -pcm : pcm;
    if (sample > 32635) sample = 32635;
    sample += 0x84; // BIAS = 132
    int seg = 0;
    while (sample > SEG_END[seg]) ++seg;
    int mantissa = (sample >> (seg + 3)) & 0x0F;
    return (~(sign | (seg << 4) | mantissa)) & 0xFF;
  }

  /** Decode one mu-law byte back to a signed 16-bit PCM sample. */
  static int decodeSample(int code) {
    int sign = (code & 0x80) != 0 ? 1 : -1;
    int c2 = (~code) & 0xFF;
    int exponent = (c2 >> 4) & 0x07;
    int mantissa = c2 & 0x0F;
    int s = ((mantissa << 3) + 0x84) << exponent;
    return sign * (s - 0x84);
  }

  /** Parsed view of a minimal WAV file (little-endian). */
  static final class Wav {
    int audioFormat; // 1 = PCM, 0x7F = G.711 mu-law
    int channels;
    int sampleRate;
    int bitsPerSample;
    int dataOffset;
    int dataSize;
    byte[] data; // direct slice of the source array

    boolean isPcm16() {
      return audioFormat == 1 && bitsPerSample == 16 && channels >= 1;
    }

    boolean isUlaw() {
      return audioFormat == 0x7F && bitsPerSample == 8 && channels >= 1;
    }
  }

  /**
   * Parses a WAV byte array. DashScope writes a streaming placeholder
   * (0x7fffff..) into the RIFF/data sizes, so the data size is recomputed from
   * the actual remaining bytes instead of trusting the header.
   */
  static Wav parseWav(byte[] bytes) throws IllegalArgumentException {
    if (bytes == null || bytes.length < 44) {
      throw new IllegalArgumentException("Audio too small to be a WAV file.");
    }
    ByteBuffer b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
    int riff = b.getInt(0);
    int wave = b.getInt(8);
    if (riff != 0x46464952 || wave != 0x45564157) { // "RIFF" / "WAVE"
      throw new IllegalArgumentException("Not a RIFF/WAVE file.");
    }
    Wav wav = new Wav();
    int offset = 12;
    while (offset + 8 <= bytes.length) {
      int id = b.getInt(offset);
      int size = b.getInt(offset + 4);
      int bodyStart = offset + 8;
      if (id == 0x20746d66) { // "fmt "
        wav.audioFormat = b.getShort(bodyStart) & 0xFFFF;
        wav.channels = b.getShort(bodyStart + 2) & 0xFFFF;
        wav.sampleRate = b.getInt(bodyStart + 4);
        wav.bitsPerSample = b.getShort(bodyStart + 14) & 0xFFFF;
      } else if (id == 0x61746164) { // "data"
        wav.dataOffset = bodyStart;
        int declared = size & 0x7fffffff;
        wav.dataSize = Math.min(declared, bytes.length - bodyStart);
        wav.data = bytes;
        return wav;
      }
      // Skip this chunk (2-byte pad for odd sizes, as per RIFF).
      offset = bodyStart + size + (size & 1);
    }
    throw new IllegalArgumentException("WAV has no data chunk.");
  }

  /** Converts a PCM16 WAV to a 16 kHz mu-law WAV byte array. */
  static byte[] pcm16ToUlawWav(byte[] pcmWav) throws IllegalArgumentException {
    Wav wav = parseWav(pcmWav);
    if (!wav.isPcm16()) {
      throw new IllegalArgumentException(
          "TTS returned unsupported format: format=" + wav.audioFormat
              + " bits=" + wav.bitsPerSample + " ch=" + wav.channels);
    }
    short[] mono = toMono16(wav);
    short[] resampled =
        wav.sampleRate == TARGET_RATE ? mono : resample(mono, wav.sampleRate, TARGET_RATE);
    byte[] ulaw = new byte[resampled.length];
    for (int i = 0; i < resampled.length; ++i) {
      ulaw[i] = (byte) encodeSample(resampled[i]);
    }
    return buildUlawWav(ulaw, TARGET_RATE, wav.channels);
  }

  /** Converts a mu-law WAV (uploaded by the firmware) back to a PCM16 WAV. */
  static byte[] ulawWavToPcm16Wav(byte[] ulawWav) throws IllegalArgumentException {
    Wav wav = parseWav(ulawWav);
    if (!wav.isUlaw()) {
      throw new IllegalArgumentException(
          "Uploaded audio is not mu-law: format=" + wav.audioFormat
              + " bits=" + wav.bitsPerSample);
    }
    short[] decoded = new short[wav.dataSize];
    for (int i = 0; i < wav.dataSize; ++i) {
      decoded[i] = (short) decodeSample(wav.data[wav.dataOffset + i] & 0xFF);
    }
    short[] ready = wav.sampleRate == TARGET_RATE
        ? decoded : resample(decoded, wav.sampleRate, TARGET_RATE);
    return buildPcm16Wav(ready, TARGET_RATE, wav.channels);
  }

  /** Down-mixes the first channel of a PCM16 WAV into a short array. */
  private static short[] toMono16(Wav wav) {
    int count = wav.dataSize / 2; // 16-bit samples
    short[] out = new short[count / wav.channels];
    ByteBuffer b = ByteBuffer.wrap(wav.data, wav.dataOffset, wav.dataSize)
        .order(ByteOrder.LITTLE_ENDIAN);
    for (int i = 0; i < out.length; ++i) {
      // getShort(index) is relative to the ARRAY start, not the wrap offset,
      // so index the absolute position into the source array.
      out[i] = b.getShort(wav.dataOffset + i * wav.channels * 2);
    }
    return out;
  }

  /** Nearest-neighbour linear interpolation between two sample rates. */
  private static short[] resample(short[] in, int inRate, int outRate) {
    if (inRate == outRate || in.length == 0) return in;
    int outLen = (int) ((long) in.length * outRate / inRate);
    if (outLen == 0) return in;
    short[] out = new short[outLen];
    double ratio = (double) inRate / outRate;
    for (int i = 0; i < outLen; ++i) {
      double pos = i * ratio;
      int i0 = (int) pos;
      int i1 = Math.min(i0 + 1, in.length - 1);
      double frac = pos - i0;
      out[i] = (short) (in[i0] * (1.0 - frac) + in[i1] * frac);
    }
    return out;
  }

  /** Builds a PCM16 little-endian WAV (format 1). */
  static byte[] buildPcm16Wav(short[] samples, int rate, int channels) {
    int dataSize = samples.length * 2;
    ByteBuffer b = ByteBuffer.allocate(44 + dataSize).order(ByteOrder.LITTLE_ENDIAN);
    b.putInt(0x46464952);                 // "RIFF"
    b.putInt(36 + dataSize);              // chunk size
    b.putInt(0x45564157);                 // "WAVE"
    b.putInt(0x20746d66);                 // "fmt "
    b.putInt(16);                         // fmt size
    b.putShort((short) 1);                // PCM
    b.putShort((short) channels);
    b.putInt(rate);
    b.putInt(rate * channels * 2);        // byte rate
    b.putShort((short) (channels * 2));   // block align
    b.putShort((short) 16);               // bits per sample
    b.putInt(0x61746164);                 // "data"
    b.putInt(dataSize);
    for (short s : samples) b.putShort(s);
    return b.array();
  }

  /** Builds an 8-bit mu-law WAV (format 0x7F). */
  static byte[] buildUlawWav(byte[] ulaw, int rate, int channels) {
    ByteBuffer b = ByteBuffer.allocate(44 + ulaw.length).order(ByteOrder.LITTLE_ENDIAN);
    b.putInt(0x46464952);                 // "RIFF"
    b.putInt(36 + ulaw.length);
    b.putInt(0x45564157);                 // "WAVE"
    b.putInt(0x20746d66);                 // "fmt "
    b.putInt(16);
    b.putShort((short) 0x7F);             // G.711 mu-law
    b.putShort((short) channels);
    b.putInt(rate);
    b.putInt(rate * channels);            // byte rate
    b.putShort((short) channels);         // block align (1 byte/sample)
    b.putShort((short) 8);                // bits per sample
    b.putInt(0x61746164);                 // "data"
    b.putInt(ulaw.length);
    b.put(ulaw);
    return b.array();
  }
}
