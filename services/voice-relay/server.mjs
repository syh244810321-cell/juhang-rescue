import { createServer } from "node:http";
import { readFileSync, existsSync } from "node:fs";
import { resolve } from "node:path";

loadDotEnv();

const port = Number(process.env.PORT || 8787);
const apiKey = process.env.DASHSCOPE_API_KEY;
const apiBase = withoutTrailingSlash(process.env.DASHSCOPE_API_BASE_URL || "");
const compatibleBase = withoutTrailingSlash(
  process.env.DASHSCOPE_COMPATIBLE_BASE_URL || "",
);
const deviceToken = process.env.RELAY_DEVICE_TOKEN || "";
const amapWebServiceKey = process.env.AMAP_WEB_SERVICE_KEY || "";
const ttsBase = withoutTrailingSlash(
  process.env.DASHSCOPE_TTS_BASE_URL || "https://dashscope.aliyuncs.com/api/v1",
);
// TTS model and voice, overridable in .env. Defaults match the original
// qwen3-tts-flash / Cherry; the project now fixes cosyvoice-v2 (fresh quota,
// 2 yuan/10k chars) for a reliable demo. See README.
const ttsModel = process.env.DASHSCOPE_TTS_MODEL || "qwen3-tts-flash";
const ttsVoice = process.env.DASHSCOPE_TTS_VOICE || "Cherry";
// Keep ordinary rescue Q&A on the fast model. Only clearly time-sensitive
// questions use the search-capable model, so a normal spoken turn does not
// pay the extra network-search latency.
const chatModel = process.env.DASHSCOPE_CHAT_MODEL || "qwen-flash";
const searchModel = process.env.DASHSCOPE_SEARCH_MODEL || "qwen-plus";

const MAX_BODY_BYTES = 2 * 1024 * 1024;
const MAX_QUESTION_LENGTH = 280;
const MAX_TTS_TEXT_LENGTH = 66;
const ASR_TIMEOUT_MS = 8_000;
const CHAT_TIMEOUT_MS = 6_000;
const SEARCH_TIMEOUT_MS = 8_000;
const TTS_TIMEOUT_MS = 8_000;
const WEATHER_TIMEOUT_MS = 3_500;
const WEATHER_CACHE_TTL_MS = 5 * 60 * 1_000;
const SEARCH_UNAVAILABLE_REPLY = "联网查询暂时不可用，请稍后再试。";
const mapCache = new Map();
const MAX_MAP_CACHE_ENTRIES = 4;

const amapWeatherUrl = "https://restapi.amap.com/v3/weather/weatherInfo";
const amapGeocodeUrl = "https://restapi.amap.com/v3/geocode/geo";
const hourlyWeatherUrl = "https://api.open-meteo.com/v1/forecast";
const weatherCache = new Map();

// Common locations are resolved locally so the usual questions do not need
// an extra geocoding request. Unknown places fall back to AMap geocoding.
const weatherCityAliases = [
  ["慈溪", { name: "慈溪", adcode: "330282", longitude: 121.24, latitude: 30.18 }],
  ["宁波", { name: "宁波", adcode: "330200", longitude: 121.55, latitude: 29.87 }],
  ["杭州", { name: "杭州", adcode: "330100", longitude: 120.16, latitude: 30.25 }],
  ["温州", { name: "温州", adcode: "330300", longitude: 120.67, latitude: 28.00 }],
  ["绍兴", { name: "绍兴", adcode: "330600", longitude: 120.58, latitude: 30.01 }],
  ["嘉兴", { name: "嘉兴", adcode: "330400", longitude: 120.76, latitude: 30.75 }],
  ["湖州", { name: "湖州", adcode: "330500", longitude: 120.09, latitude: 30.89 }],
  ["金华", { name: "金华", adcode: "330700", longitude: 119.65, latitude: 29.08 }],
  ["台州", { name: "台州", adcode: "331000", longitude: 121.42, latitude: 28.66 }],
  ["舟山", { name: "舟山", adcode: "330900", longitude: 122.21, latitude: 29.99 }],
  ["上海", { name: "上海", adcode: "310000", longitude: 121.47, latitude: 31.23 }],
  ["北京", { name: "北京", adcode: "110000", longitude: 116.40, latitude: 39.90 }],
  ["广州", { name: "广州", adcode: "440100", longitude: 113.26, latitude: 23.13 }],
  ["深圳", { name: "深圳", adcode: "440300", longitude: 114.06, latitude: 22.54 }],
  ["南京", { name: "南京", adcode: "320100", longitude: 118.80, latitude: 32.06 }],
  ["苏州", { name: "苏州", adcode: "320500", longitude: 120.59, latitude: 31.30 }],
  ["合肥", { name: "合肥", adcode: "340100", longitude: 117.23, latitude: 31.82 }],
  ["福州", { name: "福州", adcode: "350100", longitude: 119.30, latitude: 26.08 }],
  ["厦门", { name: "厦门", adcode: "350200", longitude: 118.09, latitude: 24.48 }],
  ["武汉", { name: "武汉", adcode: "420100", longitude: 114.31, latitude: 30.52 }],
  ["成都", { name: "成都", adcode: "510100", longitude: 104.07, latitude: 30.67 }],
  ["重庆", { name: "重庆", adcode: "500000", longitude: 106.55, latitude: 29.56 }],
  ["西安", { name: "西安", adcode: "610100", longitude: 108.94, latitude: 34.34 }],
  ["长沙", { name: "长沙", adcode: "430100", longitude: 112.94, latitude: 28.23 }],
  ["南昌", { name: "南昌", adcode: "360100", longitude: 115.86, latitude: 28.68 }],
];

// In-memory rescue event log shared with the command center front-end.
const rescueEvents = [];

function loadDotEnv() {
  const envPath = resolve(process.cwd(), ".env");
  if (!existsSync(envPath)) return;

  for (const line of readFileSync(envPath, "utf8").split(/\r?\n/)) {
    const trimmed = line.trim();
    if (!trimmed || trimmed.startsWith("#")) continue;
    const separator = trimmed.indexOf("=");
    if (separator < 1) continue;
    const key = trimmed.slice(0, separator).trim();
    const value = trimmed.slice(separator + 1).trim();
    if (!process.env[key]) process.env[key] = value;
  }
}

function withoutTrailingSlash(value) {
  return value.replace(/\/+$/, "");
}

function replyJson(response, status, payload) {
  response.writeHead(status, {
    "Content-Type": "application/json; charset=utf-8",
    "Access-Control-Allow-Origin": "*",
    "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
    "Access-Control-Allow-Headers": "Content-Type",
  });
  response.end(JSON.stringify(payload));
}

function replyBinary(response, status, contentType, bytes) {
  response.writeHead(status, {
    "Content-Type": contentType,
    "Content-Length": bytes.length,
    "Cache-Control": "no-store",
  });
  response.end(bytes);
}

async function readJsonBody(request) {
  let totalBytes = 0;
  const chunks = [];
  for await (const chunk of request) {
    totalBytes += chunk.length;
    if (totalBytes > MAX_BODY_BYTES) {
      throw new Error("Request body is too large.");
    }
    chunks.push(chunk);
  }

  try {
    return JSON.parse(Buffer.concat(chunks).toString("utf8"));
  } catch {
    throw new Error("Request body must be valid JSON.");
  }
}

function requireCloudConfig() {
  if (!apiKey || apiKey.includes("paste-your-key")) {
    throw new Error("DASHSCOPE_API_KEY is missing. Add it to the local .env file.");
  }
  if (!apiBase || apiBase.includes("<workspace-id>")) {
    throw new Error("DASHSCOPE_API_BASE_URL is missing or invalid.");
  }
  if (!compatibleBase || compatibleBase.includes("<workspace-id>")) {
    throw new Error("DASHSCOPE_COMPATIBLE_BASE_URL is missing or invalid.");
  }
}

async function callJson(url, body, timeoutMs = 30_000) {
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(url, {
      method: "POST",
      headers: {
        Authorization: `Bearer ${apiKey}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify(body),
      signal: controller.signal,
    });
    const payload = await response.json();
    if (!response.ok) {
      throw new Error(payload.message || payload.code || `Cloud request failed (${response.status}).`);
    }
    return payload;
  } finally {
    clearTimeout(timeout);
  }
}

async function fetchJson(url, timeoutMs = 30_000) {
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(url, { signal: controller.signal });
    const raw = await response.text();
    let payload;
    try {
      payload = JSON.parse(raw);
    } catch {
      throw new Error(`Weather service returned invalid JSON (${response.status}).`);
    }
    if (!response.ok) {
      throw new Error(payload.info || payload.message || `Weather request failed (${response.status}).`);
    }
    return payload;
  } finally {
    clearTimeout(timeout);
  }
}

function asShortText(value, limit) {
  if (typeof value !== "string") return "";
  return value.trim().slice(0, limit);
}

// Search is intentionally opt-in. The query goes through one extra cloud
// service, so searching every rescue question would make the helmet feel slow
// without improving answers that depend on stable knowledge.
function needsWebSearch(question) {
  return /天气|气温|降雨|下雨|雨雪|台风|预警|新闻|资讯|热点|路况|交通状况|航班|股价|汇率|油价|最新消息|实时/.test(question);
}

function isWeatherQuestion(question) {
  return /天气|气温|温度|降雨|下雨|雨雪|台风|预警/.test(question);
}

function asksHourlyRain(question) {
  return /(接下来|未来|随后|之后).{0,8}(小时|下雨|降雨)|三小时|3小时|几小时.{0,6}(下雨|降雨)|小时.{0,6}(下雨|降雨)/.test(question);
}

function weatherCacheGet(key) {
  const cached = weatherCache.get(key);
  if (!cached || Date.now() - cached.savedAt > WEATHER_CACHE_TTL_MS) {
    weatherCache.delete(key);
    return null;
  }
  return cached.value;
}

function weatherCacheSet(key, value) {
  weatherCache.set(key, { savedAt: Date.now(), value });
  while (weatherCache.size > 16) weatherCache.delete(weatherCache.keys().next().value);
}

function coordinateFromContext(value) {
  if (typeof value !== "string") return null;
  const match = value.match(/(-?\d+(?:\.\d+)?)\s*[,， ]\s*(-?\d+(?:\.\d+)?)/);
  if (!match) return null;
  const first = Number(match[1]);
  const second = Number(match[2]);
  if (!Number.isFinite(first) || !Number.isFinite(second)) return null;
  // Accept either longitude,latitude or latitude,longitude.
  const longitude = Math.abs(first) > 90 ? first : second;
  const latitude = Math.abs(first) > 90 ? second : first;
  if (longitude < 73 || longitude > 136 || latitude < 18 || latitude > 54) return null;
  return { name: "当前位置", longitude, latitude };
}

function openMeteoWeatherText(code) {
  const labels = {
    0: "晴",
    1: "大部晴朗",
    2: "局部多云",
    3: "阴",
    45: "雾",
    48: "雾凇",
    51: "小毛毛雨",
    53: "毛毛雨",
    55: "大毛毛雨",
    61: "小雨",
    63: "中雨",
    65: "大雨",
    80: "阵雨",
    81: "中阵雨",
    82: "强阵雨",
    95: "雷雨",
    96: "雷雨伴冰雹",
    99: "强雷雨伴冰雹",
  };
  return labels[code] || null;
}

function extractWeatherPlace(question) {
  const normalized = String(question || "");
  for (const [alias, location] of weatherCityAliases) {
    if (normalized.includes(alias)) return { ...location };
  }
  if (/这里|我这|当前位置|当地/.test(normalized)) return null;
  // Remove time/weather wording before attempting a free-form geocode.
  const candidate = normalized
    .replace(/帮我|请问|请|查询|查一下|查查|查|看看|看下|告诉我|天气|气温|温度|预报|下雨|降雨|雨雪|雨|吗|呢|如何|怎么样|现在|当前|今天|明天|后天|今晚|晚上|早上|上午|下午|接下来|未来|随后|之后|\d+\s*小时/g, " ")
    .replace(/[^\u4e00-\u9fa5]/g, " ")
    .trim()
    .split(/\s+/)[0];
  return candidate && candidate.length >= 2 ? { name: candidate } : null;
}

async function resolveWeatherLocation(question, helmet = {}) {
  const direct = extractWeatherPlace(question);
  if (direct?.adcode) return direct;

  if (!direct && /这里|我这|当前位置|当地/.test(question)) {
    const fromContext = coordinateFromContext(helmet.location);
    if (fromContext) return fromContext;
  }

  if (!direct) {
    return { name: "慈溪", adcode: "330282", longitude: 121.24, latitude: 30.18 };
  }
  if (!amapWebServiceKey || amapWebServiceKey.includes("paste-your")) {
    throw new Error("AMAP_WEB_SERVICE_KEY is missing.");
  }

  const params = new URLSearchParams({ key: amapWebServiceKey, address: direct.name, output: "JSON" });
  const payload = await fetchJson(`${amapGeocodeUrl}?${params}`, WEATHER_TIMEOUT_MS);
  const geocode = payload?.status === "1" ? payload?.geocodes?.[0] : null;
  const location = typeof geocode?.location === "string" ? geocode.location.split(",").map(Number) : [];
  if (!geocode?.adcode || location.length !== 2 || !location.every(Number.isFinite)) {
    throw new Error(payload?.info || `Unable to locate ${direct.name}.`);
  }
  return {
    name: geocode.district || geocode.city || geocode.province || direct.name,
    adcode: geocode.adcode,
    longitude: location[0],
    latitude: location[1],
  };
}

async function fetchAmapWeather(location, forecast) {
  if (!location.adcode) return { lives: null, forecast: null };
  if (!amapWebServiceKey || amapWebServiceKey.includes("paste-your")) {
    throw new Error("AMAP_WEB_SERVICE_KEY is missing.");
  }
  const cacheKey = `amap:${location.adcode}:${forecast ? "all" : "base"}`;
  const cached = weatherCacheGet(cacheKey);
  if (cached) return cached;
  const params = new URLSearchParams({
    key: amapWebServiceKey,
    city: location.adcode,
    extensions: forecast ? "all" : "base",
    output: "JSON",
  });
  const payload = await fetchJson(`${amapWeatherUrl}?${params}`, WEATHER_TIMEOUT_MS);
  if (payload?.status !== "1") throw new Error(payload?.info || "AMap weather request failed.");
  const value = { lives: payload.lives?.[0] || null, forecast: payload.forecasts?.[0] || null };
  weatherCacheSet(cacheKey, value);
  return value;
}

async function fetchHourlyRain(location) {
  if (!Number.isFinite(location.latitude) || !Number.isFinite(location.longitude)) return null;
  // Round GPS coordinates before sending them to the hourly weather service;
  // city-level weather does not need meter-level precision.
  const latitude = Number(location.latitude.toFixed(2));
  const longitude = Number(location.longitude.toFixed(2));
  const cacheKey = `hourly:${latitude},${longitude}`;
  const cached = weatherCacheGet(cacheKey);
  if (cached) return cached;
  const params = new URLSearchParams({
    latitude: String(latitude),
    longitude: String(longitude),
    current: "temperature_2m,relative_humidity_2m,weather_code,rain",
    hourly: "precipitation,precipitation_probability,rain,weather_code",
    forecast_hours: "4",
    timezone: "Asia/Shanghai",
  });
  const payload = await fetchJson(`${hourlyWeatherUrl}?${params}`, WEATHER_TIMEOUT_MS);
  if (!Array.isArray(payload?.hourly?.time)) throw new Error("Hourly weather data is unavailable.");
  const hourly = payload.hourly;
  const points = hourly.time.slice(0, 4).map((time, index) => ({
    time,
    precipitation: Number(hourly.precipitation?.[index] || 0),
    probability: Number(hourly.precipitation_probability?.[index] || 0),
    rain: Number(hourly.rain?.[index] || 0),
    weatherCode: Number(hourly.weather_code?.[index] || 0),
  }));
  const value = {
    source: "Open-Meteo",
    current: payload.current ? {
      temperature: payload.current.temperature_2m,
      humidity: payload.current.relative_humidity_2m,
      rain: payload.current.rain,
      weatherCode: payload.current.weather_code,
      weather: openMeteoWeatherText(payload.current.weather_code),
    } : null,
    points,
  };
  weatherCacheSet(cacheKey, value);
  return value;
}

function buildWeatherContext(location, amap, hourly) {
  const current = amap?.lives || hourly?.current;
  const forecast = amap?.forecast;
  const context = {
    location: location.name,
    source: amap?.lives ? "高德天气" : (hourly?.source || "高德天气"),
    reporttime: current?.reporttime || null,
    current: current ? {
      weather: current.weather || null,
      temperature_c: current.temperature ?? null,
      humidity_percent: current.humidity ?? null,
      wind_direction: current.winddirection || null,
      wind_power: current.windpower || null,
      weather_code: current.weatherCode ?? null,
      rain_mm: current.rain ?? null,
    } : null,
    today: forecast?.casts?.[0] || null,
    tomorrow: forecast?.casts?.[1] || null,
  };
  if (hourly) context.hourly_rain = hourly;
  return [
    "【实时天气接口数据】",
    "以下数据刚从天气接口取得，只能依据这些数据回答，不要编造数值或来源。",
    JSON.stringify(context),
    "回答要简短；如果用户问未来几小时降雨，优先使用 hourly_rain；如果没有 hourly_rain，就明确说明没有逐小时数据。",
  ].join("\n");
}

async function getWeatherContext(question, helmet) {
  const location = await resolveWeatherLocation(question, helmet);
  const forecast = /明天|后天|今晚|晚上|预报|未来|接下来|随后|之后/.test(question);
  const amap = await fetchAmapWeather(location, forecast);
  let hourly = null;
  if (asksHourlyRain(question) || !location.adcode) {
    try {
      hourly = await fetchHourlyRain(location);
    } catch (error) {
      console.warn(`Hourly weather unavailable: ${error.message}`);
    }
  }
  return buildWeatherContext(location, amap, hourly);
}

function safeContext(value) {
  if (!value || typeof value !== "object" || Array.isArray(value)) return {};
  const allowed = [
    "event",
    "level",
    "headlamp",
    "light_state",
    "smoke_gas_risk",
    "heart_rate",
    "spo2",
    "temperature_c",
    "humidity_percent",
    "location",
    "heading",
  ];
  return Object.fromEntries(
    allowed
      .filter((key) => typeof value[key] === "string" || typeof value[key] === "number" || typeof value[key] === "boolean")
      .map((key) => [key, value[key]]),
  );
}

function buildSystemPrompt(helmet, vest) {
  return [
    "你是‘炬航’智能救援协同装备的语音助手，服务于一线救援人员（消防员、搜救队员、救护员等）。",
    "用户是正在执行救援任务的救援人员，佩戴着这顶智能头盔。回答要站在救援人员的立场，帮他高效、安全地完成任务。",
    "中文，像对讲机一样简短自然，适合语音播报。回答控制在两句话以内：先给最关键的一句行动建议，再补一条关键细节；保持专业、果断的救援语气，不要客套，不要罗列。",
    "面对问题，给出一线救援能用上的专业建议：风险评估、搜索策略、现场处置、被困人员标记、协同指挥、自我保护等。",
    "先说最关键的一句行动建议，再补一两条细节，别罗列一长串。",
    "记住对话上下文，用户追问时接着深入。",
    "缺少数据时基于常见救援场景给稳妥建议，别机械说‘数据不足’。",
    "涉及专业医疗处置、危险化学品、火场等必须专业判断时，提醒以专业救援指挥为准，但仍给一个能马上做的动作。",
    `头盔状态：${JSON.stringify(helmet)}`,
    `救援衣状态：${JSON.stringify(vest)}`,
  ].join("\n");
}

// Multi-turn conversation memory, keyed by the device token. Keeps the last
// few turns so follow-up questions ("那广播呢？", "继续") have context.
const conversations = new Map();
const MAX_HISTORY_MESSAGES = 6;  // 3 user/assistant turns

// Latest status reported by the vest (vitals + 4G location) via /api/vest-status.
// Merged into any voice session whose own vest context is empty, so the helmet
// assistant knows the teammate's state too.
let latestVestStatus = {};

function getConversation(key) {
  return conversations.get(key) || [];
}

function appendTurn(key, userText, assistantText) {
  let history = getConversation(key);
  history.push({ role: "user", content: userText });
  history.push({ role: "assistant", content: assistantText });
  if (history.length > MAX_HISTORY_MESSAGES) {
    history = history.slice(-MAX_HISTORY_MESSAGES);
  }
  conversations.set(key, history);
}

async function runChat(question, helmet = {}, vest = {}, history = []) {
  requireCloudConfig();
  let weatherContext = "";
  if (isWeatherQuestion(question)) {
    try {
      weatherContext = await getWeatherContext(question, helmet);
      console.log(`WEATHER: ${extractWeatherPlace(question)?.name || "慈溪"} data ready`);
    } catch (error) {
      console.warn(`Weather API failed: ${error.message}`);
    }
  }
  const modelQuestion = weatherContext
    ? `${question}\n\n${weatherContext}`
    : question;
  const systemPrompt = weatherContext
    ? "你是天气播报助手。只根据用户消息中【实时天气接口数据】回答天气问题，控制在两句话以内，直接回答地点、天气和用户所问时间范围。严禁编造数值、来源、更新时间或任何头盔/救援设备动作；不要给救援建议，不要说设备已自动执行任何操作。"
    : buildSystemPrompt(helmet, vest);
  const messages = [
    { role: "system", content: systemPrompt },
    ...history,
    { role: "user", content: modelQuestion },
  ];
  // A successful dedicated weather lookup is more reliable and faster than a
  // general web search. Other time-sensitive questions keep the existing
  // model-controlled web-search path.
  const useSearch = !weatherContext && needsWebSearch(question);
  const endpoint = `${apiBase}/services/aigc/text-generation/generation`;
  const makeRequest = (model, enableSearch, requestMessages = messages) => ({
    model,
    input: { messages: requestMessages },
    parameters: {
      result_format: "message",
      temperature: 0.3,
      max_tokens: 100,
      ...(enableSearch ? { enable_search: true } : {}),
    },
  });

  let payload;
  try {
    payload = await callJson(
      endpoint,
      makeRequest(useSearch ? searchModel : chatModel, useSearch),
      useSearch ? SEARCH_TIMEOUT_MS : CHAT_TIMEOUT_MS,
    );
  } catch (error) {
    if (!useSearch) throw error;
    // For a voice interface, a second model call after an 8 s search timeout
    // makes the wearer wait too long. Give a truthful, short answer instead.
    console.warn(`Web search failed: ${error.message}`);
    return SEARCH_UNAVAILABLE_REPLY;
  }

  const reply = asShortText(payload?.output?.choices?.[0]?.message?.content, MAX_TTS_TEXT_LENGTH);
  if (!reply) throw new Error("The language model returned no usable reply.");
  return reply;
}

async function runAsr(audioBase64, mimeType) {
  requireCloudConfig();
  const supportedMimeType = mimeType === "audio/wav" ? "audio/wav" : "audio/mpeg";
  // DashScope mode accepts Base64 data URLs. The short recording stays inside
  // the private laptop relay and does not need a public URL.
  const payload = await callJson(
    `${apiBase}/services/aigc/multimodal-generation/generation`,
    {
      model: "qwen3-asr-flash",
      input: {
        messages: [
          {
            role: "user",
            content: [{ audio: `data:${supportedMimeType};base64,${audioBase64}` }],
          },
        ],
      },
      parameters: {
        result_format: "message",
        asr_options: { language: "zh", enable_itn: true },
      },
    },
    ASR_TIMEOUT_MS,
  );

  const content = payload?.output?.choices?.[0]?.message?.content;
  const rawTranscript = typeof content === "string"
    ? content
    : Array.isArray(content)
      ? content.map((item) => typeof item?.text === "string" ? item.text : "").join("")
      : "";
  const transcript = asShortText(rawTranscript, MAX_QUESTION_LENGTH);
  if (!transcript) throw new Error("The speech recognition service returned no usable transcript.");
  return transcript;
}

async function runTts(text) {
  requireCloudConfig();
  const payload = await callJson(
    `${ttsBase}/services/aigc/multimodal-generation/generation`,
    {
      model: ttsModel,
      input: {
        text,
        voice: ttsVoice,
        language_type: "Chinese",
      },
    },
    TTS_TIMEOUT_MS,
  );

  const audioUrl = payload?.output?.audio?.url;
  if (!audioUrl) throw new Error("The TTS service returned no audio URL.");
  return {
    url: audioUrl,
    expiresAt: payload?.output?.audio?.expires_at ?? null,
  };
}

const server = createServer(async (request, response) => {
  if (request.method === "OPTIONS") {
    return replyJson(response, 204, {});
  }

  if (request.method === "GET" && request.url === "/health") {
    return replyJson(response, 200, {
      ok: true,
      service: "rescue-helmet-cloud-relay",
      configured: Boolean(apiKey && apiBase && compatibleBase),
    });
  }

  const requestUrl = new URL(request.url, "http://relay.local");
  if (request.method === "GET" && requestUrl.pathname === "/api/map") {
    console.log(`[map] request from ${request.socket.remoteAddress || "unknown"}`);
    if (!deviceToken || request.headers["x-device-token"] !== deviceToken) {
      return replyJson(response, 401, { error: "Unauthorized device." });
    }
    if (!amapWebServiceKey || amapWebServiceKey.includes("paste-your")) {
      return replyJson(response, 503, { error: "AMAP_WEB_SERVICE_KEY is missing." });
    }
    // Start in the project's default area, but accept only tightly bounded
    // pan/zoom values from the local helmet UI.  This does not consume GPS or
    // upload a device position.
    const defaultLongitude = 121.296731;
    const defaultLatitude = 30.185925;
    const parsedLongitude = Number(requestUrl.searchParams.get("lon"));
    const parsedLatitude = Number(requestUrl.searchParams.get("lat"));
    const parsedZoom = Number.parseInt(requestUrl.searchParams.get("zoom"), 10);
    const longitude = Number.isFinite(parsedLongitude) && parsedLongitude >= 73 && parsedLongitude <= 136
      ? parsedLongitude : defaultLongitude;
    const latitude = Number.isFinite(parsedLatitude) && parsedLatitude >= 18 && parsedLatitude <= 54
      ? parsedLatitude : defaultLatitude;
    const zoom = Number.isInteger(parsedZoom) && parsedZoom >= 13 && parsedZoom <= 18
      ? parsedZoom : 16;
    const cacheKey = `${longitude.toFixed(6)},${latitude.toFixed(6)},${zoom}`;
    const cached = mapCache.get(cacheKey);
    if (cached) {
      mapCache.delete(cacheKey);
      mapCache.set(cacheKey, cached);
      return replyBinary(response, 200, cached.contentType, cached.bytes);
    }
    const params = new URLSearchParams({
      location: `${longitude},${latitude}`,
      zoom: String(zoom),
      size: "312*178",
      scale: "1",
      key: amapWebServiceKey,
    });
    try {
      const upstream = await fetch(`https://restapi.amap.com/v3/staticmap?${params}`);
      const bytes = Buffer.from(await upstream.arrayBuffer());
      const contentType = upstream.headers.get("content-type") || "image/png";
      if (!upstream.ok || !contentType.startsWith("image/") || !bytes.length) {
        return replyJson(response, 502, { error: `Amap map request failed (${upstream.status}).` });
      }
      mapCache.set(cacheKey, { contentType, bytes });
      while (mapCache.size > MAX_MAP_CACHE_ENTRIES) mapCache.delete(mapCache.keys().next().value);
      return replyBinary(response, 200, contentType, bytes);
    } catch (error) {
      return replyJson(response, 502, { error: `Amap map request failed: ${error.message}` });
    }
  }

  if (request.method !== "POST") {
    return replyJson(response, 404, { error: "Route not found." });
  }

  if (!deviceToken || request.headers["x-device-token"] !== deviceToken) {
    return replyJson(response, 401, { error: "Unauthorized device." });
  }

  try {
    const body = await readJsonBody(request);
    const helmet = safeContext(body.helmet);
    let vest = safeContext(body.vest);
    if (!Object.keys(vest).length) {
      // The caller (e.g. the helmet) did not supply vest context — fill in the
      // teammate's latest reported vest state + location.
      vest = latestVestStatus;
    }

    if (request.url === "/api/text-turn") {
      const question = asShortText(body.question, MAX_QUESTION_LENGTH);
      if (!question) return replyJson(response, 400, { error: "question is required." });

      const reply = await runChat(question, helmet, vest);
      return replyJson(response, 200, { question, reply });
    }

    if (request.url === "/api/tts") {
      const text = asShortText(body.text, MAX_TTS_TEXT_LENGTH);
      if (!text) return replyJson(response, 400, { error: "text is required." });

      return replyJson(response, 200, { text, audio: await runTts(text) });
    }

    if (request.url === "/api/text-voice") {
      const question = asShortText(body.question, MAX_QUESTION_LENGTH);
      if (!question) return replyJson(response, 400, { error: "question is required." });

      const reply = await runChat(question, helmet, vest);
      const audio = await runTts(reply);
      return replyJson(response, 200, { question, reply, audio });
    }

    if (request.url === "/api/voice-turn") {
      const audioBase64 = asShortText(body.audioBase64, MAX_BODY_BYTES);
      if (!audioBase64) return replyJson(response, 400, { error: "audioBase64 is required." });

      const deviceKey = request.headers["x-device-token"] || "default";
      const history = getConversation(deviceKey);
      const t0 = Date.now();
      const transcript = await runAsr(audioBase64, body.mimeType);
      const t1 = Date.now();
      const reply = await runChat(transcript, helmet, vest, history);
      const t2 = Date.now();
      const audio = await runTts(reply);
      const t3 = Date.now();
      console.log(
        `VOICE-TURN timing: asr=${t1 - t0}ms chat=${t2 - t1}ms tts=${t3 - t2}ms ` +
        `relayTotal=${t3 - t0}ms replyLen=${reply.length}`,
      );
      appendTurn(deviceKey, transcript, reply);
      return replyJson(response, 200, { transcript, reply, audio });
    }

    if (request.url === "/api/vest-status") {
      // The vest reports its vitals + 4G location; the relay stores them and
      // merges them into any voice session that has no vest context.
      const status = safeContext({
        event: body.event,
        heart_rate: body.heart_rate,
        spo2: body.spo2,
        temperature_c: body.temperature_c,
        location: body.location,
      });
      latestVestStatus = status;
      console.log(`VEST STATUS: ${JSON.stringify(status)}`);
      return replyJson(response, 200, { ok: true });
    }

    if (request.url === "/api/events") {
      const type = typeof body.type === "string" ? body.type : "";
      const device = typeof body.device === "string" ? body.device : "unknown";
      if (!type) return replyJson(response, 400, { error: "type is required." });

      const event = {
        type,
        device,
        headlamp: Boolean(body.headlamp),
        at: new Date().toISOString(),
      };
      rescueEvents.push(event);
      if (rescueEvents.length > 200) rescueEvents.shift();
      console.log(`RESCUE EVENT: ${device} ${type}`);
      return replyJson(response, 200, { ok: true });
    }

    return replyJson(response, 404, { error: "Route not found." });
  } catch (error) {
    console.error("Relay error:", error.message);
    return replyJson(response, 500, { error: error.message });
  }
});

server.listen(port, "0.0.0.0", () => {
  console.log(`Rescue helmet cloud relay: http://127.0.0.1:${port}`);
  console.log("Routes: GET /health, POST /api/text-turn, POST /api/tts, POST /api/text-voice, POST /api/voice-turn, POST /api/events");
});
