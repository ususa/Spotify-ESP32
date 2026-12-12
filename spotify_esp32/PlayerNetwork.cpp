#include "PlayerNetwork.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <algorithm>
#include <atomic>

extern const char* WIFI_SSID;
extern const char* WIFI_PASSWORD;
extern const char* SPOTIFY_CLIENT_ID;
extern const char* SPOTIFY_CLIENT_SECRET;
extern const char* SPOTIFY_REFRESH_TOKEN;
extern const char* LASTFM_API_KEY;

namespace {
constexpr uint32_t PlayingPollMs = 6000;
constexpr uint32_t IdlePollMs = 15000;
constexpr uint32_t PollGapMs = 125;
constexpr uint32_t ConfirmMs = 7500;
constexpr uint32_t ConfirmPollMs = 1500;
constexpr uint32_t ArtRetryMs = 2000;
constexpr int CoverDisplayPixels = 154;
QueueHandle_t commands = nullptr;
portMUX_TYPE exchangeLock = portMUX_INITIALIZER_UNLOCKED;
TrackInfo* trackInbox = nullptr;
LyricsData* lyricsInbox = nullptr;
ArtistData* artistInbox = nullptr;
AlbumData* albumInbox = nullptr;
std::atomic<CommandResult> commandResult{CommandResult::None};
std::atomic<bool> artistVisible{false};
long timezoneOffset;
int daylightOffset;

String token;
String refreshToken;
uint32_t tokenDeadline = 0;
std::atomic<uint32_t> spotifyBlockedUntil{0};
uint32_t fallbackWaitSeconds = 60;

template<typename T>
std::unique_ptr<T> exchange(T*& slot, T* replacement) {
  portENTER_CRITICAL(&exchangeLock);
  T* previous = slot;
  slot = replacement;
  portEXIT_CRITICAL(&exchangeLock);
  return std::unique_ptr<T>(previous);
}

bool due(uint32_t now, uint32_t deadline) {
  return static_cast<int32_t>(now - deadline) >= 0;
}

String urlEncode(const String& text) {
  const char* hex = "0123456789ABCDEF";
  String out;
  for (size_t i = 0; i < text.length(); ++i) {
    const unsigned char c = text[i];
    if (isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') out += char(c);
    else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

bool beginRequest(HTTPClient& http, WiFiClientSecure& client, const String& url) {
  // Preserve the sketch's existing TLS policy for this controls update.
  client.setInsecure();
  client.setHandshakeTimeout(3);
  http.setConnectTimeout(2000);
  http.setTimeout(1850);
  const char* fields[]{"Retry-After"};
  if (!http.begin(client, url)) return false;
  http.collectHeaders(fields, 1);
  return true;
}

bool spotifyAvailable() {
  const uint32_t deadline = spotifyBlockedUntil.load();
  if (!deadline) return true;
  if (!due(millis(), deadline)) return false;
  spotifyBlockedUntil.store(0);
  return true;
}

void acceptStatus(HTTPClient& http, int code) {
  if (code == 401) token = "";
  if (code >= 200 && code < 300) fallbackWaitSeconds = 60;
  if (code != 429) return;
  JsonDocument error;
  const bool quota = !deserializeJson(error, http.getString()) &&
      error["error"]["reason"] == "QUOTA_EXCEEDED";
  const long retryAfter = http.header("Retry-After").toInt();
  const uint32_t seconds = retryAfter > 0 ? min(retryAfter, 2147483L)
      : quota ? 3600 : fallbackWaitSeconds;
  fallbackWaitSeconds = min(fallbackWaitSeconds * 2, uint32_t{900});
  const uint32_t deadline = millis() + seconds * 1000;
  spotifyBlockedUntil.store(deadline ? deadline : 1);
  Serial.printf("[spotify] limite=%s espera_s=%lu\n", quota ? "cuota" : "frecuencia",
                static_cast<unsigned long>(seconds));
}

bool ensureToken() {
  if (!spotifyAvailable()) return false;
  if (token.length() && !due(millis(), tokenDeadline)) return true;
  WiFiClientSecure client;
  HTTPClient http;
  if (!beginRequest(http, client, "https://accounts.spotify.com/api/token")) return false;
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  const String body = "grant_type=refresh_token&refresh_token=" + urlEncode(refreshToken) +
      "&client_id=" + urlEncode(SPOTIFY_CLIENT_ID) + "&client_secret=" + urlEncode(SPOTIFY_CLIENT_SECRET);
  const int code = http.POST(body);
  acceptStatus(http, code);
  if (code != 200) { Serial.printf("[spotify] autorizacion HTTP=%d\n", code); return false; }
  JsonDocument json;
  if (deserializeJson(json, http.getString())) return false;
  token = json["access_token"] | "";
  const String renewed = json["refresh_token"] | "";
  if (renewed.length()) refreshToken = renewed;
  const long lifetime = json["expires_in"] | 3600L;
  tokenDeadline = millis() + constrain(lifetime - 45, 1L, 86400L) * 1000UL;
  return token.length() != 0;
}

bool fetchTrack(TrackInfo& track) {
  if (!ensureToken()) return false;
  WiFiClientSecure client;
  HTTPClient http;
  if (!beginRequest(http, client, "https://api.spotify.com/v1/me/player")) return false;
  http.addHeader("Authorization", "Bearer " + token);
  const int code = http.GET();
  acceptStatus(http, code);
  if (code == 204) return true;
  if (code != 200) { Serial.printf("[spotify] reproductor HTTP=%d\n", code); return false; }
  JsonDocument json;
  if (deserializeJson(json, http.getString())) return false;
  const JsonObjectConst item = json["item"];
  if (item.isNull()) return true;
  track.id = item["id"] | "";
  track.title = item["name"] | "";
  track.artist = item["artists"][0]["name"] | "";
  track.artistId = item["artists"][0]["id"] | "";
  track.progressMs = json["progress_ms"] | 0L;
  track.durationMs = max(1L, item["duration_ms"] | 1L);
  track.progressMs = constrain(track.progressMs, 0L, track.durationMs);
  track.isPlaying = json["is_playing"] | false;
  track.shuffle = json["shuffle_state"] | false;
  track.repeatState = json["repeat_state"] | "off";
  track.volumePercent = json["device"]["volume_percent"] | 50;
  const JsonArrayConst images = item["album"]["images"];
  if (images.size()) {
    track.albumArtUrl = images[images.size() > 1 ? 1 : 0]["url"] | "";
    int selectedSize = 0;
    for (JsonObjectConst image : images) {
      const char* url = image["url"] | "";
      if (!*url) continue;
      if (track.albumArtUrl.isEmpty()) track.albumArtUrl = url;
      const int size = min(image["width"] | 0, image["height"] | 0);
      const bool better = selectedSize < CoverDisplayPixels
          ? size > selectedSize
          : size >= CoverDisplayPixels && size < selectedSize;
      if (better) {
        selectedSize = size;
        track.albumArtUrl = url;
      }
    }
  }
  track.valid = true;
  track.sampledAt = millis();
  return true;
}

const char* repeatMode(int value) {
  return value == 1 ? "context" : value == 2 ? "track" : "off";
}

int sendCommand(PlayerCommand command) {
  String endpoint;
  bool post = false;
  switch (command.action) {
    case PlayerAction::Play: endpoint = "play"; break;
    case PlayerAction::Pause: endpoint = "pause"; break;
    case PlayerAction::Next: endpoint = "next"; post = true; break;
    case PlayerAction::Previous: endpoint = "previous"; post = true; break;
    case PlayerAction::Shuffle: endpoint = String("shuffle?state=") + (command.value ? "true" : "false"); break;
    case PlayerAction::Repeat: endpoint = String("repeat?state=") + repeatMode(command.value); break;
    case PlayerAction::Volume: endpoint = "volume?volume_percent=" + String(command.value); break;
  }
  for (unsigned attempt = 0; attempt < 2; ++attempt) {
    if (!ensureToken()) return 0;
    WiFiClientSecure client;
    HTTPClient http;
    if (!beginRequest(http, client, "https://api.spotify.com/v1/me/player/" + endpoint)) return 0;
    http.addHeader("Authorization", "Bearer " + token);
    http.addHeader("Content-Length", "0");
    const int code = post ? http.POST("") : http.PUT("");
    acceptStatus(http, code);
    Serial.printf("[control] accion=%u HTTP=%d\n", static_cast<unsigned>(command.action), code);
    if (code != 401 || attempt == 1) return code;
    // A 401 is a definitive rejection. Never replay an ambiguous skip.
  }
  return 0;
}

bool confirmed(PlayerCommand command, const TrackInfo& before, const TrackInfo& observed) {
  if (!observed.valid) return false;
  switch (command.action) {
    case PlayerAction::Play: return observed.isPlaying;
    case PlayerAction::Pause: return !observed.isPlaying;
    case PlayerAction::Shuffle: return observed.shuffle == (command.value != 0);
    case PlayerAction::Repeat: return observed.repeatState == repeatMode(command.value);
    case PlayerAction::Volume: return observed.volumePercent == command.value;
    case PlayerAction::Next:
    case PlayerAction::Previous:
      // Previous can restart the current song. A repeated track can do the
      // same on Next. Require a real backward jump before confirming it.
      return before.valid && (trackKey(before) != trackKey(observed) ||
          (observed.progressMs < 3500 && before.progressMs - observed.progressMs > 1800));
  }
  return false;
}

void parseLyrics(const String& lrc, LyricsData& data) {
  int start = 0;
  while (start < static_cast<int>(lrc.length())) {
    int end = lrc.indexOf('\n', start);
    if (end < 0) end = lrc.length();
    String line = lrc.substring(start, end);
    line.trim();
    const int close = line.indexOf(']');
    const int colon = line.indexOf(':');
    if (line.startsWith("[") && isDigit(line.charAt(1)) && colon > 1 && close > colon) {
      const long minutes = line.substring(1, colon).toInt();
      const float seconds = line.substring(colon + 1, close).toFloat();
      data.lines.push_back({minutes * 60000 + static_cast<long>(seconds * 1000), line.substring(close + 1)});
    }
    start = end + 1;
  }
  std::stable_sort(data.lines.begin(), data.lines.end(),
      [](const LyricLine& a, const LyricLine& b) { return a.timeMs < b.timeMs; });
}

bool fetchLyrics(const TrackInfo& track, LyricsData& data) {
  WiFiClientSecure client;
  HTTPClient http;
  const String url = "https://lrclib.net/api/get?artist_name=" + urlEncode(track.artist) +
      "&track_name=" + urlEncode(track.title) + "&duration=" + String(track.durationMs / 1000);
  if (!beginRequest(http, client, url)) return false;
  const int code = http.GET();
  if (code == 404) return true;
  if (code != 200) return false;
  JsonDocument json;
  if (deserializeJson(json, http.getString())) return false;
  parseLyrics(json["syncedLyrics"] | "", data);
  if (data.lines.empty()) data.plain = json["plainLyrics"] | "";
  return true;
}

void fetchGenres(const TrackInfo& track, ArtistData& data) {
  if (!track.artistId.length() || !ensureToken()) return;
  WiFiClientSecure client;
  HTTPClient http;
  if (!beginRequest(http, client, "https://api.spotify.com/v1/artists/" + track.artistId)) return;
  http.addHeader("Authorization", "Bearer " + token);
  const int code = http.GET();
  acceptStatus(http, code);
  if (code != 200) return;
  JsonDocument json;
  if (deserializeJson(json, http.getString())) return;
  for (JsonVariantConst genre : json["genres"].as<JsonArrayConst>()) {
    if (data.genres.length()) data.genres += "  ·  ";
    data.genres += genre | "";
    if (data.genres.length() >= 100) break;
  }
}

void fetchBio(const TrackInfo& track, ArtistData& data) {
  if (!LASTFM_API_KEY[0]) return;
  WiFiClientSecure client;
  HTTPClient http;
  const String url = "https://ws.audioscrobbler.com/2.0/?method=artist.getinfo&artist=" +
      urlEncode(track.artist) + "&api_key=" + LASTFM_API_KEY + "&format=json&autocorrect=1";
  if (!beginRequest(http, client, url) || http.GET() != 200) return;
  JsonDocument json;
  if (deserializeJson(json, http.getString())) return;
  data.bio = json["artist"]["bio"]["summary"] | "";
  const int link = data.bio.indexOf("<a href");
  if (link >= 0) data.bio.remove(link);
  data.bio.replace("\r", "");
  data.bio.replace("\n", " ");
  data.bio.trim();
}

enum class AlbumFetch { Ready, Failed, Interrupted };

AlbumFetch fetchAlbum(AlbumData& album) {
  WiFiClientSecure client;
  HTTPClient http;
  http.useHTTP10(true);
  if (!beginRequest(http, client, album.url) || http.GET() != 200) return AlbumFetch::Failed;
  const int length = http.getSize();
  if (length <= 0 || length >= 200000) return AlbumFetch::Failed;
  album.bytes = static_cast<uint8_t*>(malloc(length));
  if (!album.bytes) return AlbumFetch::Failed;
  auto* stream = http.getStreamPtr();
  if (!stream) return AlbumFetch::Failed;
  const uint32_t until = millis() + 3200;
  while (album.size < static_cast<size_t>(length) && !due(millis(), until)) {
    if (uxQueueMessagesWaiting(commands)) return AlbumFetch::Interrupted;
    const int count = min(stream->available(), length - static_cast<int>(album.size));
    if (count <= 0) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
    const int read = stream->read(album.bytes + album.size, count);
    if (read > 0) album.size += read;
  }
  return album.size == static_cast<size_t>(length) ? AlbumFetch::Ready : AlbumFetch::Failed;
}

void publishTrack(const TrackInfo& track) {
  exchange(trackInbox, new(std::nothrow) TrackInfo(track));
}

void setResult(CommandResult result) {
  commandResult.store(result);
  Serial.printf("[control] resultado=%s\n", result == CommandResult::Confirmed ? "confirmado" :
      result == CommandResult::Rejected ? "rechazado" :
      result == CommandResult::Offline ? "sin_red" : "sin_confirmacion");
}

void networkTask(void*) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  configTime(timezoneOffset, daylightOffset, "pool.ntp.org", "time.google.com");
  refreshToken = SPOTIFY_REFRESH_TOKEN;
  TrackInfo last, before;
  PlayerCommand pending{};
  bool waiting = false, online = false;
  uint32_t pollAt = 0, confirmUntil = 0, reconnectAt = millis() + 12000, lyricRetryAt = 0, artRetryAt = 0;
  uint32_t artObservedAt = 0;
  String lyricKey, artistKey, imageKey;
  for (;;) {
    const uint32_t now = millis();
    const bool connected = WiFi.status() == WL_CONNECTED;
    if (connected != online) {
      online = connected;
      Serial.println(online ? "WiFi conectado" : "WiFi desconectado");
      if (online) pollAt = now;
      if (!online && waiting) { setResult(CommandResult::Offline); waiting = false; }
    }
    PlayerCommand command{};
    if (xQueueReceive(commands, &command, 0) == pdTRUE) {
      if (!online) setResult(CommandResult::Offline);
      else {
        before = last;
        if (before.valid && before.isPlaying)
          before.progressMs = min(before.durationMs, before.progressMs + static_cast<long>(now - before.sampledAt));
        const int code = sendCommand(command);
        if (code >= 200 && code < 300) {
          pending = command;
          waiting = true;
          pollAt = millis() + 180;
          confirmUntil = millis() + ConfirmMs;
        } else {
          setResult(CommandResult::Rejected);
          pollAt = millis();
        }
      }
    }
    if (!online) {
      if (due(now, reconnectAt)) {
        WiFi.reconnect();
        reconnectAt = now + 12000;
      }
    } else if (waiting && due(now, confirmUntil)) {
      waiting = false;
      setResult(CommandResult::Unconfirmed);
    } else if (due(now, pollAt)) {
      const uint32_t started = millis();
      TrackInfo observed;
      if (fetchTrack(observed)) {
        const bool trackChanged = trackKey(observed) != trackKey(last);
        const bool hadTrack = last.valid;
        const uint32_t previousSample = last.sampledAt;
        if (trackChanged) { lyricKey = ""; lyricRetryAt = 0; }
        if (observed.albumArtUrl != last.albumArtUrl) {
          imageKey = "";
          artObservedAt = observed.sampledAt;
          artRetryAt = millis();
        }
        if (observed.artistId != last.artistId) artistKey = "";
        last = std::move(observed);
        publishTrack(last);
        if (trackChanged && last.valid) {
          Serial.printf("[spotify] pista actualizada consulta_ms=%lu intervalo_ms=%lu\n",
                        static_cast<unsigned long>(last.sampledAt - started),
                        static_cast<unsigned long>(hadTrack ? last.sampledAt - previousSample : 0));
        }
        if (waiting && confirmed(pending, before, last)) {
          waiting = false;
          setResult(CommandResult::Confirmed);
        }
      }
      const uint32_t finished = millis();
      const uint32_t interval = last.isPlaying ? PlayingPollMs : IdlePollMs;
      const uint32_t elapsed = finished - started;
      // Count request time in the playback cadence and leave room for metadata.
      const uint32_t blockedUntil = spotifyBlockedUntil.load();
      pollAt = blockedUntil ? blockedUntil :
          finished + (waiting ? ConfirmPollMs : interval - min(elapsed, interval - PollGapMs));
    } else if (!waiting && last.valid && !uxQueueMessagesWaiting(commands)) {
      const String key = trackKey(last);
      if (last.albumArtUrl.length() && last.albumArtUrl != imageKey && due(now, artRetryAt)) {
        std::unique_ptr<AlbumData> art(new(std::nothrow) AlbumData);
        auto result = AlbumFetch::Failed;
        if (art) {
          art->url = last.albumArtUrl;
          const uint32_t started = millis();
          result = fetchAlbum(*art);
          if (result == AlbumFetch::Ready) {
            imageKey = art->url;
            Serial.printf("[portada] descarga_ms=%lu desde_pista_ms=%lu bytes=%u\n",
                          static_cast<unsigned long>(millis() - started),
                          static_cast<unsigned long>(millis() - artObservedAt),
                          static_cast<unsigned>(art->size));
            exchange(albumInbox, art.release());
          }
        }
        artRetryAt = millis() + (result == AlbumFetch::Interrupted ? 0 : ArtRetryMs);
      } else if (key != lyricKey && due(now, lyricRetryAt)) {
        std::unique_ptr<LyricsData> data(new(std::nothrow) LyricsData);
        if (data) {
          data->key = key;
          if (fetchLyrics(last, *data)) {
            lyricKey = key;
            exchange(lyricsInbox, data.release());
          }
        }
        lyricRetryAt = millis() + 5000;
      } else if (artistVisible.load() && last.artistId.length() && last.artistId != artistKey) {
        std::unique_ptr<ArtistData> data(new(std::nothrow) ArtistData);
        if (data) {
          data->key = last.artistId;
          fetchGenres(last, *data);
          if (!uxQueueMessagesWaiting(commands)) {
            fetchBio(last, *data);
            artistKey = data->key;
            exchange(artistInbox, data.release());
          }
        }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(25));
  }
}
}

bool startPlayerNetwork(long offset, int daylight) {
  timezoneOffset = offset;
  daylightOffset = daylight;
  commands = xQueueCreate(1, sizeof(PlayerCommand));
  if (!commands) return false;
  if (xTaskCreatePinnedToCore(networkTask, "SpotifyPlayer", 11000, nullptr, 1, nullptr, 0) == pdPASS) return true;
  vQueueDelete(commands);
  commands = nullptr;
  return false;
}

void requestArtistInfo(bool enabled) { artistVisible.store(enabled); }
uint32_t spotifyRetrySeconds() {
  const uint32_t deadline = spotifyBlockedUntil.load();
  const uint32_t now = millis();
  return deadline && !due(now, deadline) ? (deadline - now + 999) / 1000 : 0;
}
bool queuePlayerCommand(PlayerCommand command) { return commands && xQueueSend(commands, &command, 0) == pdTRUE; }
CommandResult receiveCommandResult() { return commandResult.exchange(CommandResult::None); }
std::unique_ptr<TrackInfo> receiveTrackInfo() { return exchange<TrackInfo>(trackInbox, nullptr); }
std::unique_ptr<LyricsData> receiveLyrics() { return exchange<LyricsData>(lyricsInbox, nullptr); }
std::unique_ptr<ArtistData> receiveArtistInfo() { return exchange<ArtistData>(artistInbox, nullptr); }
std::unique_ptr<AlbumData> receiveAlbum() { return exchange<AlbumData>(albumInbox, nullptr); }
