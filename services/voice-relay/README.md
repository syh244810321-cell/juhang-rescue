# Rescue Helmet Cloud Relay

This local Node.js service keeps the DashScope key off the ESP32. It accepts
short questions or audio and invokes Qwen ASR, Qwen Flash, and Qwen TTS.

## Setup

1. Copy `.env.example` to `.env`.
2. Paste the API key into `DASHSCOPE_API_KEY` locally.
3. Keep `DASHSCOPE_API_BASE_URL` and `DASHSCOPE_TTS_BASE_URL` as the public
   DashScope endpoint. Replace `<workspace-id>` only in
   `DASHSCOPE_COMPATIBLE_BASE_URL` with the `ws-...` value shown on the API
   Key page; it is reserved for ASR.
4. Run `npm start`.

For a helmet on the same Wi-Fi network, set a long `RELAY_DEVICE_TOKEN` in
`.env`. Every POST request must include that exact value in the
`X-Device-Token` header.

## Test

Open `http://127.0.0.1:8787/health` in a browser. The first cloud test is:

```json
POST /api/text-turn
{
  "question": "当前有哪些风险？",
  "helmet": { "event": "smoke_gas_risk", "level": "high" },
  "vest": { "heart_rate": 96, "temperature_c": 32.1 }
}
```

The service intentionally does not write audio to disk. `text-voice` accepts a
short text question and returns a concise reply plus a temporary TTS audio URL.
`voice-turn` accepts short WAV/MP3 audio as Base64 and returns transcript,
concise reply, and a temporary TTS audio URL.

## Real-time questions without slowing ordinary dialogue

The relay keeps routine rescue Q&A on `DASHSCOPE_CHAT_MODEL` (default:
`qwen-flash`). It switches only weather, weather warnings, news, traffic and
other explicitly real-time questions to `DASHSCOPE_SEARCH_MODEL` (default:
`qwen-plus`) with DashScope `enable_search: true`.

The ASR and TTS stages each have an 8-second budget; ordinary Q&A has 6 seconds
and a search request 8 seconds. If a search fails or times out, the relay
returns a short truthful notice rather than adding a second model call. Search
is not used for device commands; those remain locally validated by the helmet
firmware. For weather, include a city until the GNSS location is connected to a
map/weather service.
