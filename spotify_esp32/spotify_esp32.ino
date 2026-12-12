/*
  ============================================================================
  SPOTIFY "NOW PLAYING" PARA ESP32-3248S035C -- v6
  ============================================================================
  Novedades sobre la v5:
    - Ahora son 3 pantallas separadas, en cadena, deslizando el dedo:
        1) REPRODUCIENDO AHORA (portada, controles, volumen, reloj, wifi)
           deslizar hacia ABAJO ->
        2) LETRA EN VIVO (karaoke a pantalla completa)
           deslizar hacia ABAJO ->
        3) INFO DEL ARTISTA (generos + biografia)
      Deslizar hacia ARRIBA retrocede una pantalla a la vez.
    - Arreglado: el reloj se cortaba en el borde derecho de la pantalla
      (aparecia "18:1" en vez de "18:12"). Ahora se alinea dinamicamente
      contra el margen derecho, sin importar el ancho del texto.
    - El reloj y el icono de wifi SOLO aparecen en la pantalla principal,
      como pediste -- no se repiten en las otras pantallas.

  Requiere las mismas librerias que las versiones anteriores: LovyanGFX y
  ArduinoJson.
  ============================================================================
*/

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "LGFX_ESP32_3248S035C.h"
#include <WiFi.h>
#include "PlayerNetwork.h"
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif
#include <time.h>
#include <vector>
#include <math.h>

// ============================================================================
// 1) CONFIGURACION
// ============================================================================

const long GMT_OFFSET_SEC = -5 * 3600;   // Bogota UTC-5
const int  DAYLIGHT_OFFSET_SEC = 0;

// ============================================================================
LGFX tft;

// The regular UI draws straight to the TFT. During a fade, compose short
// strips in RAM so text and controls are transferred with their new backdrop.
struct DisplayCanvas {
  lgfx::LGFXBase* surface = &tft;
  int top = 0;
  void setFont(const lgfx::IFont* font) { surface->setFont(font); }
  void setTextColor(uint16_t color) { surface->setTextColor(color); }
  int textWidth(const String& text) { return surface->textWidth(text); }
  void drawString(const String& text, int x, int y) { surface->drawString(text, x, y - top); }
  void fillScreen(uint16_t c) { surface->fillScreen(c); }
  void fillRect(int x, int y, int w, int h, uint16_t c) { surface->fillRect(x, y - top, w, h, c); }
  void fillCircle(int x, int y, int r, uint16_t c) { surface->fillCircle(x, y - top, r, c); }
  void drawFastHLine(int x, int y, int w, uint16_t c) { surface->drawFastHLine(x, y - top, w, c); }
  void drawFastVLine(int x, int y, int h, uint16_t c) { surface->drawFastVLine(x, y - top, h, c); }
  void drawLine(int x0, int y0, int x1, int y1, uint16_t c) {
    surface->drawLine(x0, y0 - top, x1, y1 - top, c);
  }
  void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
    surface->fillTriangle(x0, y0 - top, x1, y1 - top, x2, y2 - top, c);
  }
  void fillRoundRect(int x, int y, int w, int h, int r, uint16_t c) {
    surface->fillRoundRect(x, y - top, w, h, r, c);
  }
  void drawRoundRect(int x, int y, int w, int h, int r, uint16_t c) {
    surface->drawRoundRect(x, y - top, w, h, r, c);
  }
  void drawArc(int x, int y, int r0, int r1, int start, int end, uint16_t c) {
    surface->drawArc(x, y - top, r0, r1, start, end, c);
  }
};
DisplayCanvas canvas;

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
}
constexpr uint16_t DEFAULT_BG = rgb(14, 15, 19);
constexpr uint16_t DEFAULT_CARD = rgb(22, 24, 31);
constexpr uint16_t DEFAULT_LINE = rgb(43, 46, 56);
constexpr uint16_t DEFAULT_ACCENT = rgb(187, 191, 247);
constexpr uint16_t DEFAULT_WAVES[] = {rgb(18, 19, 25), rgb(21, 23, 30), rgb(25, 27, 35)};
uint16_t COL_BG = DEFAULT_BG, COL_CARD = DEFAULT_CARD, COL_LINE = DEFAULT_LINE;
uint16_t COL_ACCENT = DEFAULT_ACCENT;
uint16_t waveColors[] = {DEFAULT_WAVES[0], DEFAULT_WAVES[1], DEFAULT_WAVES[2]};
struct Palette {
  uint16_t background, panel, line, accent;
  uint16_t waves[3];
};
Palette fadeFrom{}, fadeTo{DEFAULT_BG, DEFAULT_CARD, DEFAULT_LINE, DEFAULT_ACCENT,
                           {DEFAULT_WAVES[0], DEFAULT_WAVES[1], DEFAULT_WAVES[2]}};
uint32_t fadeStarted = 0;
bool fadingPalette = false;
constexpr uint32_t FadeDurationMs = 1250;
constexpr uint16_t COL_WHITE = rgb(240, 241, 245);
constexpr uint16_t COL_GRAY = rgb(167, 174, 191);
constexpr uint16_t COL_DIMGRAY = rgb(126, 135, 154);
constexpr uint16_t COL_GREEN = rgb(137, 229, 187);

#define FONT_PAGE    (&fonts::FreeSansBold18pt7b)
#define FONT_HEADER  (&fonts::FreeSansBold9pt7b)
#define FONT_TITLE   (&fonts::FreeSansBold12pt7b)
#define FONT_SMALL   (&fonts::FreeSans9pt7b)

TrackInfo current;
std::unique_ptr<AlbumData> currentAlbum;
bool commandPending = false, networkStarted = false;
const char* commandNotice = nullptr;
uint32_t noticeUntil = 0;
unsigned long lastProgressRefreshMillis = 0;
unsigned long lastClockMillis = 0;
unsigned long lastLyricTickMillis = 0;

int lastProgressPixel = -1;
long lastProgressSecond = -1, lastDurationSecond = -1;
int lyricPage = 0, lyricPages = 1, bioPage = 0, bioPages = 1;

// pantallas en cadena: 0 = now playing, 1 = letra, 2 = info del artista
enum Screen { SCREEN_NOWPLAYING = 0, SCREEN_LYRICS = 1, SCREEN_INFO = 2 };
Screen currentScreen = SCREEN_NOWPLAYING;

String cachedGenres = "", cachedBio = "";

std::vector<LyricLine> lyricLines;
bool lyricsSynced = false;
bool lyricsLoaded = false;
String plainLyricsFallback = "";
int lastLyricIndexShown = -2;
int lastLyricPreviewIndexShown = -3;  // control para la mini-letra en pantalla principal

// ----------------------------------------------------------------------------
// LAYOUT pantalla principal -- 320 x 480
// ----------------------------------------------------------------------------
constexpr int SCREEN_W = 320;
constexpr int SCREEN_H = 480, THEME_STRIP_H = 32;
lgfx::LGFX_Sprite themeStrip;
bool themeStripReady = false;
constexpr int MARGIN_X = 22;
constexpr int CONTENT_W = SCREEN_W - 2 * MARGIN_X;
constexpr int TAB_TOP = 446;
constexpr int ALBUM_SIZE = 154, ALBUM_X = (SCREEN_W - ALBUM_SIZE) / 2, ALBUM_Y = 70;
constexpr int TITLE_TOP_Y = 241;
constexpr int LYRIC_PREVIEW_Y = 313, PROGRESS_Y = 344, TIME_TOP_Y = 353;
constexpr int CTRL_CENTER_Y = 394;
static_assert(ALBUM_Y + ALBUM_SIZE < TITLE_TOP_Y && CTRL_CENTER_Y + 25 < 420 && 444 < TAB_TOP);

struct Btn {
  int x, y, w, h;
  bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
Btn btnPrev, btnPlay, btnNext, btnShuffle, btnRepeat;
struct VolBar { int x, y, w, h; } volBar;

bool touchDown = false;
int32_t touchStartX = 0, touchStartY = 0, touchLastX = 0, touchLastY = 0;

// ---------------------------------------------------------------------------
void drawPlayerHeader() {
  if (musicWaveFramePending()) return;
  char spotifyWait[40];
  const uint32_t seconds = spotifyRetrySeconds();
  if (seconds >= 60) snprintf(spotifyWait, sizeof(spotifyWait), "Spotify en espera (%lu min)",
                              static_cast<unsigned long>((seconds + 59) / 60));
  else snprintf(spotifyWait, sizeof(spotifyWait), "Spotify en espera (%lu s)",
                static_cast<unsigned long>(seconds));
  const char* message = !networkStarted ? "Red no disponible" :
      WiFi.status() != WL_CONNECTED ? "Conectando a Wi-Fi..." :
      seconds ? spotifyWait : commandNotice ? commandNotice :
      current.valid && !current.isPlaying ? "En pausa" : "";
  if (!musicWaveBackdropActive()) canvas.fillRect(MARGIN_X, 48, CONTENT_W, 19, COL_BG);
  if (*message) label(message, MARGIN_X, 50, commandNotice ? COL_ACCENT : COL_GRAY, FONT_SMALL);
}

void clearAlbum() {
  canvas.fillRect(ALBUM_X, ALBUM_Y, ALBUM_SIZE, ALBUM_SIZE, COL_CARD);
  const int x = ALBUM_X + ALBUM_SIZE / 2, y = ALBUM_Y + ALBUM_SIZE / 2;
  canvas.fillCircle(x - 8, y + 10, 5, COL_DIMGRAY);
  canvas.fillCircle(x + 9, y + 5, 5, COL_DIMGRAY);
  canvas.drawFastVLine(x - 4, y - 12, 23, COL_DIMGRAY);
  canvas.drawFastVLine(x + 13, y - 15, 21, COL_DIMGRAY);
  canvas.drawLine(x - 4, y - 12, x + 13, y - 15, COL_DIMGRAY);
}

bool jpegSize(const AlbumData& art, int& w, int& h) {
  const uint8_t* data = art.bytes;
  if (art.size < 4 || data[0] != 0xff || data[1] != 0xd8) return false;
  size_t i = 2;
  while (i + 3 < art.size && data[i] == 0xff) {
    while (i < art.size && data[i] == 0xff) ++i;
    if (i + 2 >= art.size) break;
    const uint8_t marker = data[i++];
    if (marker == 0xda || marker == 0xd9) break;
    const size_t length = (data[i] << 8) | data[i + 1];
    if (length < 2 || length > art.size - i) break;
    if ((marker == 0xc0 || marker == 0xc1 || marker == 0xc2) && length >= 8) {
      h = (data[i + 3] << 8) | data[i + 4];
      w = (data[i + 5] << 8) | data[i + 6];
      return w > 0 && h > 0;
    }
    i += length;
  }
  return false;
}

void setPalette(uint16_t background, uint16_t panel, uint16_t line, uint16_t accent,
                const uint16_t* waves) {
  if (background == fadeTo.background && panel == fadeTo.panel && line == fadeTo.line &&
      accent == fadeTo.accent && waves[0] == fadeTo.waves[0] &&
      waves[1] == fadeTo.waves[1] && waves[2] == fadeTo.waves[2]) return;
  fadeFrom = {COL_BG, COL_CARD, COL_LINE, COL_ACCENT, {waveColors[0], waveColors[1], waveColors[2]}};
  fadeTo = {background, panel, line, accent, {waves[0], waves[1], waves[2]}};
  fadeStarted = millis();
  fadingPalette = true;
  Serial.printf("[diseno] fundido a fondo=%04X acento=%04X olas=%04X\n",
                static_cast<unsigned>(background), static_cast<unsigned>(accent),
                static_cast<unsigned>(waves[2]));
}

void setDefaultPalette() {
  return setPalette(DEFAULT_BG, DEFAULT_CARD, DEFAULT_LINE, DEFAULT_ACCENT, DEFAULT_WAVES);
}

void paletteFromCover(const AlbumData& art) {
  constexpr int side = 24, bins = 12;
  struct ColorBin { uint32_t weight, red, green, blue; };
  int w, h;
  if (!art.bytes || !jpegSize(art, w, h))
    return setDefaultPalette();

  // Only a 24 x 24 thumbnail is needed to sample the cover.
  lgfx::LGFX_Sprite sample;
  sample.setColorDepth(16);
  if (!sample.createSprite(side, side)) return setDefaultPalette();
  sample.fillScreen(0);
  const float scale = static_cast<float>(side) / max(w, h);
  const int x = (side - static_cast<int>(w * scale)) / 2;
  const int y = (side - static_cast<int>(h * scale)) / 2;
  if (!sample.drawJpg(art.bytes, art.size, x, y, side, side, 0, 0, scale, scale))
    return setDefaultPalette();

  ColorBin colors[bins]{};
  for (int row = 0; row < side; ++row) {
    for (int col = 0; col < side; ++col) {
      const uint16_t pixel = sample.readPixel(col, row);
      const int r = (pixel >> 11) * 255 / 31;
      const int g = ((pixel >> 5) & 63) * 255 / 63;
      const int b = (pixel & 31) * 255 / 31;
      const int high = max(r, max(g, b)), low = min(r, min(g, b));
      const int spread = high - low;
      if (high < 34 || low > 207 || spread < 24) continue;

      int hue = high == r ? 43 * (g - b) / spread :
                high == g ? 86 + 43 * (b - r) / spread : 171 + 43 * (r - g) / spread;
      if (hue < 0) hue += 256;
      if (hue >= 256) hue -= 256;
      ColorBin& bin = colors[static_cast<unsigned>(hue * bins / 256)];
      const uint32_t weight = min(spread, 112);
      bin.weight += weight;
      bin.red += weight * r;
      bin.green += weight * g;
      bin.blue += weight * b;
    }
  }

  ColorBin dominant{};
  for (int i = 0; i < bins; ++i) {
    const auto& left = colors[(i + bins - 1) % bins];
    const auto& mid = colors[i];
    const auto& right = colors[(i + 1) % bins];
    const uint32_t weight = left.weight + 2 * mid.weight + right.weight;
    if (weight <= dominant.weight) continue;
    dominant = {weight, left.red + 2 * mid.red + right.red,
        left.green + 2 * mid.green + right.green, left.blue + 2 * mid.blue + right.blue};
  }
  if (dominant.weight < 700) return setDefaultPalette();
  const int r = dominant.red / dominant.weight;
  const int g = dominant.green / dominant.weight;
  const int b = dominant.blue / dominant.weight;
  const int low = min(r, min(g, b));
  const int spread = max(r, max(g, b)) - low;
  if (spread < 16) return setDefaultPalette();

  // Bound the channel spread and brightness; preserve the bright foreground.
  const auto tint = [=](int base, int range) {
    return rgb(base + (r - low) * range / spread,
               base + (g - low) * range / spread,
               base + (b - low) * range / spread);
  };
  const uint16_t waves[] = {tint(19, 14), tint(23, 18), tint(27, 21)};
  return setPalette(tint(15, 12), tint(23, 14), tint(41, 17), tint(181, 54), waves);
}

uint16_t mixPaletteColor(uint16_t from, uint16_t to, unsigned opacity) {
  constexpr unsigned Scale = 256;
  const auto channel = [=](int shift, unsigned mask) {
    const unsigned start = (from >> shift) & mask;
    const unsigned end = (to >> shift) & mask;
    return (start * (Scale - opacity) + end * opacity + Scale / 2) / Scale << shift;
  };
  return channel(11, 31) | channel(5, 63) | channel(0, 31);
}

bool musicWaveBackdropActive() {
  return currentScreen == SCREEN_NOWPLAYING && canvas.surface == &themeStrip;
}

bool musicWaveFramePending() {
  return currentScreen == SCREEN_NOWPLAYING && themeStripReady && canvas.surface == &tft;
}

// The music view shares one wave field across the header, album sides and title.
void drawWaveRegion(int x, int y, int width, int height, float phase) {
  constexpr int Step = 2;
  constexpr int Fade = 16;
  const bool strip = canvas.surface != &tft;
  const int first = strip ? max(0, canvas.top - y) : 0;
  const int limit = strip ? min(height, canvas.top + THEME_STRIP_H - y) : height;
  if (first >= limit) return;
  const bool music = currentScreen == SCREEN_NOWPLAYING;
  const int fieldTop = music ? 0 : y;
  const int fieldHeight = music ? SCREEN_H : height;
  constexpr int MusicCrests[] = {7, 43, 79};
  const int samples = (width + Step - 1) / Step;
  int16_t edge[3][SCREEN_W / Step];
  uint16_t pixels[SCREEN_W];
  for (int i = 0; i < samples; ++i) {
    const float pos = x + i * Step;
    for (int band = 0; band < 3; ++band) {
      const float drift = (band == 1 ? -phase : phase) + band * 1.4f;
      const float profile = sinf(pos * (0.021f + band * 0.003f) + drift) +
                            0.28f * sinf(pos * 0.043f - drift);
      const int center = music ? MusicCrests[band] : (28 + 21 * band);
      edge[band][i] = fieldHeight * center / 100 + profile * fieldHeight * 0.08f;
    }
  }

  if (!strip) {
    tft.startWrite();
    tft.setAddrWindow(x, y, width, height);
  }
  for (int dy = first; dy < limit; ++dy) {
    const int row = y + dy - fieldTop;
    const int musicOpacity = 208 - constrain(row - 276, 0, 60);
    const unsigned opacity = music
        ? min(musicOpacity, min(row * 16, (fieldHeight - 1 - row) * 18))
        : min(Fade, min(row, fieldHeight - 1 - row)) * 16;
    const uint16_t shades[] = {
      COL_BG, mixPaletteColor(COL_BG, waveColors[0], opacity),
      mixPaletteColor(COL_BG, waveColors[1], opacity), mixPaletteColor(COL_BG, waveColors[2], opacity)
    };
    for (int i = 0; i < samples; ++i) {
      const int band = row >= edge[2][i] ? 3 : row >= edge[1][i] ? 2 : row >= edge[0][i] ? 1 : 0;
      pixels[i * Step] = shades[band];
      if (i * Step + 1 < width) pixels[i * Step + 1] = shades[band];
    }
    if (strip) themeStrip.pushImage(x, y + dy - canvas.top, width, 1, pixels);
    else tft.writePixels(pixels, width, true);
  }
  if (!strip) tft.endWrite();
}

void drawBackgroundWaves(uint32_t now) {
  const float phase = (now % 24000UL) * (6.2831853f / 24000.0f);
  if (currentScreen == SCREEN_NOWPLAYING) {
    if (musicWaveBackdropActive()) {
      drawWaveRegion(0, 0, SCREEN_W, SCREEN_H, phase);
    } else {
      drawWaveRegion(0, ALBUM_Y, ALBUM_X, ALBUM_SIZE, phase);
      drawWaveRegion(ALBUM_X + ALBUM_SIZE, ALBUM_Y, ALBUM_X, ALBUM_SIZE, phase);
    }
  } else if (currentScreen == SCREEN_LYRICS && lyricsSynced) {
    drawWaveRegion(0, 365, SCREEN_W, 76, phase);
  } else if (currentScreen == SCREEN_INFO && cachedBio.isEmpty()) {
    drawWaveRegion(0, 280, SCREEN_W, 161, phase);
  } else {
    constexpr int TextMargin = MARGIN_X - 6;
    drawWaveRegion(0, 155, TextMargin, 284, phase);
    drawWaveRegion(SCREEN_W - TextMargin, 155, TextMargin, 284, phase);
  }
}

void drawCachedAlbum() {
  if (!currentAlbum || currentAlbum->url != current.albumArtUrl || !currentAlbum->bytes) return;
  int w = ALBUM_SIZE, h = ALBUM_SIZE;
  if (!jpegSize(*currentAlbum, w, h)) w = h = ALBUM_SIZE;
  const float scale = static_cast<float>(ALBUM_SIZE) / max(w, h);
  const int x = ALBUM_X + (ALBUM_SIZE - static_cast<int>(w * scale)) / 2;
  const int y = ALBUM_Y + (ALBUM_SIZE - static_cast<int>(h * scale)) / 2;
  tft.fillRect(ALBUM_X, ALBUM_Y, ALBUM_SIZE, ALBUM_SIZE, COL_CARD);
  if (!tft.drawJpg(currentAlbum->bytes, currentAlbum->size, x, y, ALBUM_SIZE, ALBUM_SIZE, 0, 0, scale, scale))
    clearAlbum();
}

void drawCurrentPage() {
  if (currentScreen == SCREEN_NOWPLAYING) {
    drawNowPlayingFrame();
  } else if (currentScreen == SCREEN_LYRICS) {
    drawLyricsScreen();
    updateSyncedLyricDisplay();
  } else {
    drawArtistInfoScreen();
  }
}

void drawThemeStrips(int start, int end, uint32_t now) {
  canvas.surface = &themeStrip;
  for (int y = start; y < end; y += THEME_STRIP_H) {
    canvas.top = y;
    if (currentScreen == SCREEN_NOWPLAYING) {
      drawNowPlayingFrameAt(now);
    } else {
      drawCurrentPage();
    }
    if (currentScreen != SCREEN_NOWPLAYING) drawBackgroundWaves(now);
    tft.setClipRect(0, y, SCREEN_W, min(THEME_STRIP_H, end - y));
    themeStrip.pushSprite(&tft, 0, y);
  }
  tft.clearClipRect();
  canvas.surface = &tft;
  canvas.top = 0;
}

bool animatePalette(uint32_t now) {
  if (!fadingPalette) return false;
  static uint32_t lastThemeFrame = 0;
  if (now - lastThemeFrame < 90) return false;
  lastThemeFrame = now;
  const uint32_t elapsed = min(now - fadeStarted, FadeDurationMs);
  const unsigned progress = themeStripReady ? elapsed * 256 / FadeDurationMs : 256;
  const unsigned eased = progress * progress * (768 - 2 * progress) >> 16;
  fadingPalette = eased < 256;

  const uint16_t background = mixPaletteColor(fadeFrom.background, fadeTo.background, eased);
  const uint16_t panel = mixPaletteColor(fadeFrom.panel, fadeTo.panel, eased);
  const uint16_t line = mixPaletteColor(fadeFrom.line, fadeTo.line, eased);
  const uint16_t accent = mixPaletteColor(fadeFrom.accent, fadeTo.accent, eased);
  const uint16_t waves[] = {
    mixPaletteColor(fadeFrom.waves[0], fadeTo.waves[0], eased),
    mixPaletteColor(fadeFrom.waves[1], fadeTo.waves[1], eased),
    mixPaletteColor(fadeFrom.waves[2], fadeTo.waves[2], eased)
  };
  if (background == COL_BG && panel == COL_CARD && line == COL_LINE && accent == COL_ACCENT &&
      waves[0] == waveColors[0] && waves[1] == waveColors[1] && waves[2] == waveColors[2])
    return false;
  COL_BG = background;
  COL_CARD = panel;
  COL_LINE = line;
  COL_ACCENT = accent;
  for (int i = 0; i < 3; ++i) waveColors[i] = waves[i];

  if (!themeStripReady) {
    drawCurrentPage();
    if (currentScreen == SCREEN_NOWPLAYING) drawCachedAlbum();
    drawBackgroundWaves(now);
  } else if (currentScreen == SCREEN_NOWPLAYING) {
    // Keep the JPEG on the TFT. Its side margins are painted by the wave renderer.
    drawThemeStrips(0, ALBUM_Y, now);
    drawThemeStrips(ALBUM_Y + ALBUM_SIZE, SCREEN_H, now);
    if (!currentAlbum || !currentAlbum->bytes) clearAlbum();
    drawBackgroundWaves(now);
  } else {
    drawThemeStrips(0, SCREEN_H, now);
  }
  return true;
}

int findCurrentLyricIndex(long progressMs) {
  int idx = -1;
  for (size_t i = 0; i < lyricLines.size(); ++i) {
    if (lyricLines[i].timeMs > progressMs) break;
    idx = i;
  }
  return idx;
}

void applyNetworkUpdates() {
  auto track = receiveTrackInfo();
  if (track) {
    const bool changed = trackKey(*track) != trackKey(current);
    const bool albumChanged = track->albumArtUrl != current.albumArtUrl;
    const bool artistChanged = track->artistId != current.artistId;
    const bool playbackChanged = track->isPlaying != current.isPlaying || track->valid != current.valid;
    if (changed) {
      lyricLines.clear();
      plainLyricsFallback = "";
      lyricsSynced = false;
      lyricsLoaded = false;
      lyricPage = 0;
      lastLyricIndexShown = -2;
      lastLyricPreviewIndexShown = -3;
    }
    if (artistChanged) { cachedGenres = ""; cachedBio = ""; bioPage = 0; }
    if (albumChanged) currentAlbum.reset();
    current = std::move(*track);
    if (currentScreen == SCREEN_NOWPLAYING) {
      if (albumChanged) clearAlbum();
      if (!musicWaveFramePending()) {
        if (changed) drawTrackTexts(current);
        drawControlsState(current);
        drawVolumeBar(current.volumePercent);
      }
    } else if (currentScreen == SCREEN_LYRICS && changed) drawLyricsScreen();
    else if (currentScreen == SCREEN_INFO && (artistChanged || changed)) drawArtistInfoScreen();
    if (playbackChanged) drawPlayerHeader();
    if (albumChanged && current.albumArtUrl.isEmpty()) setDefaultPalette();
  }
  auto lyrics = receiveLyrics();
  if (lyrics && lyrics->key == trackKey(current)) {
    lyricLines = std::move(lyrics->lines);
    plainLyricsFallback = std::move(lyrics->plain);
    lyricsSynced = !lyricLines.empty();
    lyricsLoaded = true;
    lastLyricIndexShown = -2;
    lastLyricPreviewIndexShown = -3;
    if (currentScreen == SCREEN_LYRICS) { drawLyricsScreen(); updateSyncedLyricDisplay(); }
    if (currentScreen == SCREEN_NOWPLAYING && !musicWaveFramePending()) drawNowPlayingLyricPreview();
  }
  auto artist = receiveArtistInfo();
  if (artist && artist->key == current.artistId) {
    cachedGenres = std::move(artist->genres);
    cachedBio = std::move(artist->bio);
    if (currentScreen == SCREEN_INFO) drawArtistInfoScreen();
  }
  auto album = receiveAlbum();
  if (album && album->url == current.albumArtUrl) {
    currentAlbum = std::move(album);
    if (currentScreen == SCREEN_NOWPLAYING) drawCachedAlbum();
    paletteFromCover(*currentAlbum);
  }
  const auto result = receiveCommandResult();
  if (result != CommandResult::None) {
    commandPending = false;
    commandNotice = result == CommandResult::Confirmed ? "Confirmado" :
        result == CommandResult::Offline ? "Sin Wi-Fi" :
        result == CommandResult::Rejected ? "Orden rechazada" : "Sin confirmacion";
    noticeUntil = millis() + 2100;
    drawPlayerHeader();
  }
}

void setup() {
  Serial.begin(115200);
  tft.init();
  tft.setRotation(0);
  themeStrip.setColorDepth(16);
  themeStrip.setSwapBytes(true);
  themeStripReady = themeStrip.createSprite(SCREEN_W, THEME_STRIP_H) != nullptr;
  Serial.printf("[diseno] fundido por franjas: %s\n", themeStripReady ? "activo" : "sin memoria");
  networkStarted = startPlayerNetwork(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC);
  drawNowPlayingFrame();
}

void loop() {
  handleTouch();
  applyNetworkUpdates();
  const uint32_t now = millis();
  const long sampled = current.progressMs;
  if (current.valid && current.isPlaying)
    current.progressMs = min(current.durationMs, sampled + static_cast<long>(now - current.sampledAt));
  const bool themePainted = animatePalette(now);
  if (now - lastProgressRefreshMillis >= 70) {
    lastProgressRefreshMillis = now;
    if (currentScreen == SCREEN_NOWPLAYING && current.valid && !musicWaveFramePending()) {
      drawProgressBar(current);
      drawNowPlayingLyricPreview();
    }
    if (currentScreen == SCREEN_LYRICS && now - lastLyricTickMillis >= 200) {
      lastLyricTickMillis = now;
      updateSyncedLyricDisplay();
    }
  }
  if (commandNotice && !commandPending && static_cast<int32_t>(now - noticeUntil) >= 0) {
    commandNotice = nullptr;
    drawPlayerHeader();
  }
  static bool previousWiFi = false;
  const bool online = WiFi.status() == WL_CONNECTED;
  const bool wifiChanged = online != previousWiFi;
  previousWiFi = online;
  if (wifiChanged || now - lastClockMillis >= 15000) {
    lastClockMillis = now;
    if (!musicWaveFramePending()) drawClock();
    drawPlayerHeader();
  }
  static uint32_t lastWaveFrame = 0;
  if (themePainted) lastWaveFrame = now;
  else if (!touchDown && now - lastWaveFrame >= 150) {
    lastWaveFrame = now;
    if (currentScreen == SCREEN_NOWPLAYING && themeStripReady) {
      drawThemeStrips(0, ALBUM_Y, now);
      drawThemeStrips(ALBUM_Y + ALBUM_SIZE, SCREEN_H, now);
    }
    drawBackgroundWaves(now);
  }
  current.progressMs = sampled;
  delay(8);
}

// ============================================================================
// PRESENTACION: TRES VISTAS DE 320 x 480
// ============================================================================
size_t nextGlyph(const String& text, size_t index) {
  ++index;
  while (index < text.length() && (static_cast<uint8_t>(text[index]) & 0xc0) == 0x80) ++index;
  return index;
}

String drawableText(const String& text) {
  // The bundled FreeSans glyphs end at ASCII 126. Keep Latin titles readable.
  static const char upper[] = "AAAAAA?CEEEEIIIIDNOOOOO?OUUUUY??";
  static const char lower[] = "aaaaaa?ceeeeiiiidnooooo?ouuuuy?y";
  String out;
  out.reserve(text.length());
  for (size_t i = 0; i < text.length();) {
    const auto first = static_cast<uint8_t>(text[i]);
    const size_t end = nextGlyph(text, i);
    if (first < 127) out += static_cast<char>(first);
    else if (end == i + 2 && first == 0xc3) {
      const uint8_t second = static_cast<uint8_t>(text[i + 1]) & 0x3f;
      out += second < 32 ? upper[second] : lower[second - 32];
    } else if (end == i + 3 && first == 0xe2 && static_cast<uint8_t>(text[i + 1]) == 0x80) {
      const auto tail = static_cast<uint8_t>(text[i + 2]);
      if (tail == 0x93 || tail == 0x94) out += '-';
      else if (tail == 0x98 || tail == 0x99) out += '\'';
      else if (tail == 0x9c || tail == 0x9d) out += '"';
      else if (tail == 0xa6) out += "...";
      else out += '?';
    } else out += '?';
    i = end;
  }
  return out;
}

String truncateToWidth(const String& value, int width) {
  const String printable = drawableText(value);
  if (canvas.textWidth(printable) <= width) return printable;
  if (canvas.textWidth("...") > width) return "";
  String text;
  for (size_t i = 0; i < printable.length(); ++i) {
    const String candidate = text + printable[i];
    if (canvas.textWidth(candidate + "...") > width) break;
    text = candidate;
  }
  text.trim();
  return text + "...";
}

String takeLine(const String& text, size_t& offset, int width) {
  while (text[offset] == ' ' || text[offset] == '\r') ++offset;
  const size_t start = offset;
  size_t end = start, gap = start;
  while (end < text.length() && text[end] != '\n') {
    const size_t next = nextGlyph(text, end);
    if (canvas.textWidth(drawableText(text.substring(start, next))) > width) {
      if (gap > start) end = gap;
      else if (end == start) end = next;
      break;
    }
    if (text[end] == ' ') gap = end;
    end = next;
  }
  offset = end;
  if (text[offset] == '\n') ++offset;
  String line = text.substring(start, end);
  line.trim();
  return line;
}

void label(const String& value, int x, int y, uint16_t ink, const lgfx::IFont* font) {
  canvas.setFont(font);
  canvas.setTextColor(ink);
  canvas.drawString(drawableText(value), x, y);
}

void centerLabel(const String& value, int x, int y, uint16_t ink, const lgfx::IFont* font) {
  canvas.setFont(font);
  canvas.setTextColor(ink);
  const String printable = drawableText(value);
  canvas.drawString(printable, x - canvas.textWidth(printable) / 2, y);
}

void drawTabs() {
  static const char* names[]{"Musica", "Letra", "Artista"};
  canvas.drawFastHLine(MARGIN_X, TAB_TOP, CONTENT_W, COL_LINE);
  for (int i = 0; i < 3; ++i) {
    const int center = 62 + i * 98;
    const bool selected = static_cast<int>(currentScreen) == i;
    centerLabel(names[i], center, TAB_TOP + 10, selected ? COL_WHITE : COL_DIMGRAY, FONT_SMALL);
    if (selected) canvas.drawFastHLine(center - 12, TAB_TOP + 29, 24, COL_ACCENT);
  }
}

void drawWifiIcon(int x, int y) {
  const uint16_t ink = WiFi.status() == WL_CONNECTED ? COL_GREEN : COL_DIMGRAY;
  canvas.fillCircle(x + 8, y + 11, 1, ink);
  canvas.drawArc(x + 8, y + 11, 5, 4, 220, 320, ink);
  canvas.drawArc(x + 8, y + 11, 9, 8, 225, 315, ink);
}

void drawClock() {
  if (!musicWaveBackdropActive()) canvas.fillRect(217, 17, 86, 23, COL_BG);
  const time_t now = time(nullptr);
  struct tm local;
  char value[6] = "--:--";
  if (now >= 1700000000 && localtime_r(&now, &local)) strftime(value, sizeof(value), "%H:%M", &local);
  canvas.setFont(FONT_SMALL);
  label(value, 302 - canvas.textWidth(value), 21, COL_WHITE, FONT_SMALL);
  drawWifiIcon(221, 21);
}

void drawPageHeader(const char* title) {
  label(title, MARGIN_X, 16, COL_WHITE, FONT_TITLE);
  canvas.drawFastHLine(MARGIN_X, 44, CONTENT_W, COL_LINE);
  drawClock();
  drawPlayerHeader();
}

void drawPageShell(const char* title) {
  canvas.fillScreen(COL_BG);
  drawPageHeader(title);
  drawTabs();
}

void resetProgress() {
  lastProgressPixel = -1;
  lastProgressSecond = -1;
  lastDurationSecond = -1;
}

void drawNowPlayingFrame() {
  drawNowPlayingFrameAt(millis());
}

void drawNowPlayingFrameAt(uint32_t now) {
  if (!musicWaveBackdropActive()) {
    drawPageShell("Spotify");
    clearAlbum();
    drawTrackTexts(current);
    drawControls();
    drawVolumeBar(current.volumePercent);
    return;
  }
  canvas.fillScreen(COL_BG);
  drawBackgroundWaves(now);
  const auto includes = [](int first, int end) {
    return canvas.top < end && canvas.top + THEME_STRIP_H > first;
  };
  if (includes(0, ALBUM_Y)) drawPageHeader("Spotify");
  if (includes(TITLE_TOP_Y, LYRIC_PREVIEW_Y)) drawTrackHeading(current);
  if (includes(LYRIC_PREVIEW_Y, PROGRESS_Y)) {
    lastLyricPreviewIndexShown = -3;
    drawNowPlayingLyricPreview();
  }
  if (includes(PROGRESS_Y, CTRL_CENTER_Y - 22)) {
    resetProgress();
    drawProgressBar(current);
  }
  if (includes(CTRL_CENTER_Y - 22, 420)) drawControls();
  if (includes(420, TAB_TOP)) drawVolumeBar(current.volumePercent);
  if (includes(TAB_TOP, SCREEN_H)) drawTabs();
}

String trackHeading(const String& title) {
  String folded = title;
  folded.toLowerCase();
  int start = folded.indexOf(" (with ");
  if (start < 0) start = folded.indexOf(" (feat.");
  if (start < 0) start = folded.indexOf(" (ft.");
  if (start > 0 && title.endsWith(")")) return title.substring(0, start);
  return title;
}

void drawTrackHeading(TrackInfo& track) {
  const String title = track.title.length() ? trackHeading(track.title) : "Sin canci\xC3\xB3n";
  canvas.setFont(FONT_TITLE);
  size_t offset = 0;
  const String first = takeLine(title, offset, CONTENT_W);
  label(first, MARGIN_X, TITLE_TOP_Y, COL_WHITE, FONT_TITLE);
  const bool more = offset < title.length();
  if (more)
    label(truncateToWidth(title.substring(offset), CONTENT_W), MARGIN_X, TITLE_TOP_Y + 22, COL_WHITE, FONT_TITLE);
  canvas.setFont(FONT_SMALL);
  label(truncateToWidth(track.artist, CONTENT_W), MARGIN_X, TITLE_TOP_Y + (more ? 45 : 25), COL_GRAY, FONT_SMALL);
}

void drawTrackTexts(TrackInfo& track) {
  if (!musicWaveBackdropActive()) canvas.fillRect(MARGIN_X, TITLE_TOP_Y, CONTENT_W, LYRIC_PREVIEW_Y - TITLE_TOP_Y, COL_BG);
  drawTrackHeading(track);
  lastLyricPreviewIndexShown = -3;
  drawNowPlayingLyricPreview();
  resetProgress();
  drawProgressBar(track);
}

void drawNowPlayingLyricPreview() {
  const int idx = lyricsSynced ? findCurrentLyricIndex(current.progressMs) : -1;
  if (idx == lastLyricPreviewIndexShown) return;
  lastLyricPreviewIndexShown = idx;
  if (!musicWaveBackdropActive()) canvas.fillRect(MARGIN_X, LYRIC_PREVIEW_Y, CONTENT_W, 23, COL_BG);
  if (!current.valid) return;
  const String text = idx >= 0 ? lyricLines[idx].text :
      !lyricsLoaded ? "Cargando letra..." :
      lyricsSynced || plainLyricsFallback.length() ? "Ver letra" : "Letra no disponible";
  const int x = MARGIN_X, y = LYRIC_PREVIEW_Y + 4;
  canvas.fillCircle(x + 4, y + 9, 2, COL_ACCENT);
  canvas.drawFastVLine(x + 6, y + 2, 8, COL_ACCENT);
  canvas.drawLine(x + 6, y + 2, x + 10, y + 3, COL_ACCENT);
  canvas.setFont(FONT_SMALL);
  label(truncateToWidth(text, CONTENT_W - 38), MARGIN_X + 21, y - 1, COL_GRAY, FONT_SMALL);
  const int right = 320 - MARGIN_X - 4;
  canvas.drawLine(right - 3, y + 3, right + 1, y + 7, COL_DIMGRAY);
  canvas.drawLine(right + 1, y + 7, right - 3, y + 11, COL_DIMGRAY);
}

void drawProgressBar(TrackInfo& track) {
  const int pixel = track.valid ?
      constrain(static_cast<int>(track.progressMs * CONTENT_W / max(1L, track.durationMs)), 0, CONTENT_W) : 0;
  if (pixel != lastProgressPixel) {
    canvas.fillRoundRect(MARGIN_X, PROGRESS_Y, CONTENT_W, 5, 2, COL_LINE);
    if (pixel >= 3) canvas.fillRoundRect(MARGIN_X, PROGRESS_Y, pixel, 5, 2, COL_ACCENT);
    lastProgressPixel = pixel;
  }
  const long second = track.valid ? track.progressMs / 1000 : 0;
  const long total = track.valid ? track.durationMs / 1000 : 0;
  if (second != lastProgressSecond || total != lastDurationSecond) {
    if (!musicWaveBackdropActive()) canvas.fillRect(MARGIN_X, TIME_TOP_Y, CONTENT_W, 17, COL_BG);
    label(formatTime(second * 1000), MARGIN_X, TIME_TOP_Y, COL_GRAY, FONT_SMALL);
    canvas.setFont(FONT_SMALL);
    const String end = formatTime(total * 1000);
    label(end, 320 - MARGIN_X - canvas.textWidth(end), TIME_TOP_Y, COL_GRAY, FONT_SMALL);
    lastProgressSecond = second;
    lastDurationSecond = total;
  }
}

void drawPrevIcon() {
  const int y = CTRL_CENTER_Y;
  if (!musicWaveBackdropActive()) canvas.fillRect(80, y - 12, 28, 24, COL_BG);
  canvas.fillRect(86, y - 7, 2, 14, COL_ACCENT);
  canvas.fillTriangle(89, y, 101, y - 7, 101, y + 7, COL_ACCENT);
}

void drawNextIcon() {
  const int y = CTRL_CENTER_Y;
  if (!musicWaveBackdropActive()) canvas.fillRect(212, y - 12, 28, 24, COL_BG);
  canvas.fillRect(232, y - 7, 2, 14, COL_ACCENT);
  canvas.fillTriangle(231, y, 219, y - 7, 219, y + 7, COL_ACCENT);
}

void drawPlayPauseState(bool playing) {
  const int y = CTRL_CENTER_Y;
  canvas.fillCircle(160, y, 22, COL_ACCENT);
  if (playing) {
    canvas.fillRoundRect(153, y - 9, 5, 18, 1, COL_BG);
    canvas.fillRoundRect(162, y - 9, 5, 18, 1, COL_BG);
  } else {
    canvas.fillTriangle(155, y - 9, 155, y + 9, 169, y, COL_BG);
  }
}

void drawShuffleIcon(bool active) {
  const int y = CTRL_CENTER_Y, x = 35;
  const uint16_t ink = active ? COL_ACCENT : COL_GRAY;
  if (!musicWaveBackdropActive()) canvas.fillRect(x - 15, y - 13, 30, 32, COL_BG);
  if (active) canvas.fillCircle(x, y + 15, 2, COL_ACCENT);
  canvas.drawLine(x - 8, y - 5, x - 3, y - 5, ink);
  canvas.drawLine(x - 3, y - 5, x + 3, y + 5, ink);
  canvas.drawLine(x + 3, y + 5, x + 8, y + 5, ink);
  canvas.drawLine(x - 8, y + 5, x - 3, y + 5, ink);
  canvas.drawLine(x - 3, y + 5, x + 3, y - 5, ink);
  canvas.drawLine(x + 3, y - 5, x + 8, y - 5, ink);
  for (int d : {-5, 5}) canvas.fillTriangle(x + 6, y + d - 2, x + 6, y + d + 2, x + 10, y + d, ink);
}

void drawRepeatIcon(const String& mode) {
  const int y = CTRL_CENTER_Y, x = 285;
  const bool active = mode != "off";
  const uint16_t ink = active ? COL_ACCENT : COL_GRAY;
  if (!musicWaveBackdropActive()) canvas.fillRect(x - 15, y - 13, 30, 32, COL_BG);
  if (active) canvas.fillCircle(x, y + 15, 2, COL_ACCENT);
  canvas.drawRoundRect(x - 8, y - 5, 16, 11, 3, ink);
  canvas.fillTriangle(x + 4, y - 8, x + 4, y - 2, x + 9, y - 5, ink);
  canvas.fillTriangle(x - 4, y + 2, x - 4, y + 8, x - 9, y + 5, ink);
  if (mode == "track") canvas.drawFastVLine(x, y - 3, 6, ink);
}

void drawControlsState(TrackInfo& track) {
  drawPlayPauseState(track.isPlaying);
  drawShuffleIcon(track.shuffle);
  drawRepeatIcon(track.repeatState);
}

void drawControls() {
  btnShuffle = {13, CTRL_CENTER_Y - 21, 44, 42};
  btnPrev = {70, CTRL_CENTER_Y - 22, 48, 44};
  btnPlay = {133, CTRL_CENTER_Y - 25, 54, 50};
  btnNext = {202, CTRL_CENTER_Y - 22, 48, 44};
  btnRepeat = {263, CTRL_CENTER_Y - 21, 44, 42};
  drawPrevIcon();
  drawNextIcon();
  drawControlsState(current);
}

void drawVolumeBar(int percent) {
  volBar = {83, 429, 166, 4};
  if (!musicWaveBackdropActive()) canvas.fillRect(MARGIN_X, 420, CONTENT_W, 24, COL_BG);
  label("VOL", MARGIN_X + 5, 424, COL_DIMGRAY, FONT_SMALL);
  canvas.fillRoundRect(volBar.x, volBar.y, volBar.w, volBar.h, 2, COL_LINE);
  const int level = constrain(percent, 0, 100);
  const int fill = volBar.w * level / 100;
  if (fill >= 3) canvas.fillRoundRect(volBar.x, volBar.y, fill, volBar.h, 2, COL_ACCENT);
  canvas.fillCircle(volBar.x + fill, volBar.y + 2, 3, COL_WHITE);
  canvas.setFont(FONT_SMALL);
  const String amount = String(level) + "%";
  label(amount, 289 - canvas.textWidth(amount), 424, COL_WHITE, FONT_SMALL);
}

void drawTrackSummary() {
  canvas.setFont(FONT_TITLE);
  const String title = current.title.length() ? trackHeading(current.title) : "Sin canci\xC3\xB3n";
  label(truncateToWidth(title, CONTENT_W), MARGIN_X, 83, COL_WHITE, FONT_TITLE);
  canvas.setFont(FONT_SMALL);
  label(truncateToWidth(current.artist, CONTENT_W), MARGIN_X, 108, COL_GRAY, FONT_SMALL);
  canvas.drawFastHLine(MARGIN_X, 138, CONTENT_W, COL_LINE);
}

void drawReader(const String& text, int page, int top, int rows, int& pages) {
  canvas.setFont(FONT_SMALL);
  size_t cursor = 0;
  int row = 0;
  while (cursor < text.length()) {
    const String line = takeLine(text, cursor, CONTENT_W - 26);
    if (row / rows == page) label(line, MARGIN_X + 13, top + row % rows * 17, COL_WHITE, FONT_SMALL);
    ++row;
  }
  pages = max(1, (row + rows - 1) / rows);
  if (pages <= 1) return;
  const String counter = String(page + 1) + " / " + pages;
  centerLabel(counter, 160, 418, COL_GRAY, FONT_SMALL);
  if (page > 0) label("< Atr\xC3\xA1s", MARGIN_X + 12, 418, COL_ACCENT, FONT_HEADER);
  if (page + 1 < pages) label("M\xC3\xA1s >", 244, 418, COL_ACCENT, FONT_HEADER);
}

void drawLyricsScreen() {
  drawPageShell("Letra");
  drawTrackSummary();
  if (!lyricsSynced) {
    const String message = !current.valid ? "Sin reproducci\xC3\xB3n." :
        !lyricsLoaded ? "Cargando letra..." :
        plainLyricsFallback.length() ? plainLyricsFallback : "Letra no disponible para esta canci\xC3\xB3n.";
    drawReader(message, lyricPage, 161, 14, lyricPages);
  }
  lastLyricIndexShown = -2;
}

void updateSyncedLyricDisplay() {
  if (!lyricsSynced || lyricLines.empty()) return;
  const int idx = findCurrentLyricIndex(current.progressMs);
  if (idx == lastLyricIndexShown) return;
  lastLyricIndexShown = idx;
  canvas.fillRect(MARGIN_X, 155, CONTENT_W, 245, COL_BG);
  canvas.setFont(FONT_SMALL);
  if (idx > 0)
    label(truncateToWidth(lyricLines[idx - 1].text, CONTENT_W - 12), MARGIN_X + 10, 176, COL_DIMGRAY, FONT_SMALL);
  if (idx + 1 < static_cast<int>(lyricLines.size()))
    label(truncateToWidth(lyricLines[idx + 1].text, CONTENT_W - 12), MARGIN_X + 10, 334, COL_GRAY, FONT_SMALL);
  const String line = idx < 0 ? "..." : lyricLines[idx].text;
  if (!line.length()) return;
  constexpr int LyricInset = 13, Width = CONTENT_W - LyricInset;
  String rows[6];
  size_t used = 0;
  int count = 0;
  const lgfx::IFont* face = FONT_TITLE;
  canvas.setFont(face);
  while (used < line.length() && count < 3) rows[count++] = takeLine(line, used, Width);
  if (used < line.length()) {
    face = FONT_SMALL;
    canvas.setFont(face);
    used = 0;
    count = 0;
    while (used < line.length() && count < 6) rows[count++] = takeLine(line, used, Width);
    if (used < line.length()) rows[count - 1] = truncateToWidth(rows[count - 1] + " " + line.substring(used), Width);
  }
  const int step = face == FONT_TITLE ? 25 : 18;
  const int top = 263 - count * step / 2;
  canvas.fillRoundRect(MARGIN_X, top + 1, 3, count * step - 2, 1, COL_ACCENT);
  for (int i = 0; i < count; ++i) label(rows[i], MARGIN_X + LyricInset, top + i * step, COL_WHITE, face);
}

void drawArtistInfoScreen() {
  drawPageShell("Artista");
  const String name = current.artist.length() ? current.artist : "Sin artista";
  canvas.setFont(FONT_PAGE);
  const lgfx::IFont* nameFont = canvas.textWidth(drawableText(name)) > CONTENT_W ? FONT_TITLE : FONT_PAGE;
  canvas.setFont(nameFont);
  size_t offset = 0;
  label(takeLine(name, offset, CONTENT_W), MARGIN_X, 81, COL_WHITE, nameFont);
  if (offset < name.length()) {
    canvas.setFont(FONT_TITLE);
    label(truncateToWidth(name.substring(offset), CONTENT_W), MARGIN_X, 106, COL_WHITE, FONT_TITLE);
  }
  canvas.setFont(FONT_SMALL);
  offset = 0;
  label(takeLine(current.title, offset, CONTENT_W), MARGIN_X, 145, COL_GRAY, FONT_SMALL);
  if (offset < current.title.length())
    label(truncateToWidth(current.title.substring(offset), CONTENT_W), MARGIN_X, 163, COL_GRAY, FONT_SMALL);
  canvas.drawFastHLine(MARGIN_X, 190, CONTENT_W, COL_LINE);
  bioPages = 1;
  if (cachedGenres.isEmpty() && cachedBio.isEmpty()) {
    label("Sin datos adicionales del artista.", MARGIN_X, 211, COL_DIMGRAY, FONT_SMALL);
    return;
  }

  int y = 206;
  if (cachedGenres.length()) {
    label("Generos", MARGIN_X, y, COL_ACCENT, FONT_HEADER);
    canvas.setFont(FONT_SMALL);
    size_t start = 0;
    label(takeLine(cachedGenres, start, CONTENT_W), MARGIN_X, y + 22, COL_WHITE, FONT_SMALL);
    if (start < cachedGenres.length())
      label(truncateToWidth(cachedGenres.substring(start), CONTENT_W), MARGIN_X, y + 39, COL_GRAY, FONT_SMALL);
    y += 66;
  }
  if (cachedBio.length()) {
    label("Biografia", MARGIN_X, y, COL_ACCENT, FONT_HEADER);
    drawReader(cachedBio, bioPage, y + 23, (410 - y - 23) / 17, bioPages);
  }
}

void switchToNowPlaying() {
  currentScreen = SCREEN_NOWPLAYING;
  requestArtistInfo(false);
  drawNowPlayingFrame();
  drawCachedAlbum();
}

void switchToLyricsScreen() {
  currentScreen = SCREEN_LYRICS;
  requestArtistInfo(false);
  drawLyricsScreen();
  updateSyncedLyricDisplay();
}

void switchToArtistInfoScreen() {
  currentScreen = SCREEN_INFO;
  requestArtistInfo(true);
  drawArtistInfoScreen();
}

void tapScreen(int x, int y) {
  if (y >= TAB_TOP) {
    const int selected = x < 111 ? 0 : x < 209 ? 1 : 2;
    if (selected == static_cast<int>(currentScreen)) return;
    if (selected == SCREEN_NOWPLAYING) switchToNowPlaying();
    else if (selected == SCREEN_LYRICS) switchToLyricsScreen();
    else switchToArtistInfoScreen();
    return;
  }
  if (currentScreen == SCREEN_NOWPLAYING) {
    if (y >= LYRIC_PREVIEW_Y && y < LYRIC_PREVIEW_Y + 24) switchToLyricsScreen();
    else handleNowPlayingTap(x, y);
    return;
  }
  if (y < 407 || y > 442 || (x > 105 && x < 217)) return;
  const int step = x <= 105 ? -1 : 1;
  if (currentScreen == SCREEN_LYRICS && !lyricsSynced) {
    const int page = constrain(lyricPage + step, 0, lyricPages - 1);
    if (page != lyricPage) { lyricPage = page; drawLyricsScreen(); }
  } else if (currentScreen == SCREEN_INFO) {
    const int page = constrain(bioPage + step, 0, bioPages - 1);
    if (page != bioPage) { bioPage = page; drawArtistInfoScreen(); }
  }
}

// ============================================================================
// TACTIL (toques + gesto de deslizar)
// ============================================================================
void handleTouch() {
  int32_t x, y;
  bool touched = tft.getTouch(&x, &y);

  if (touched && !touchDown) { touchDown = true; touchStartX = x; touchStartY = y; }
  if (touched) { touchLastX = x; touchLastY = y; }

  if (!touched && touchDown) {
    touchDown = false;
    int dy = touchLastY - touchStartY;
    int dx = abs(touchLastX - touchStartX);

    if (dy > 50 && dx < 60) {          // deslizar hacia ABAJO -> avanza
      if (currentScreen == SCREEN_NOWPLAYING) { switchToLyricsScreen(); return; }
      if (currentScreen == SCREEN_LYRICS)     { switchToArtistInfoScreen(); return; }
      return;
    }
    if (dy < -50 && dx < 60) {         // deslizar hacia ARRIBA -> retrocede
      if (currentScreen == SCREEN_INFO)   { switchToLyricsScreen(); return; }
      if (currentScreen == SCREEN_LYRICS) { switchToNowPlaying(); return; }
      return;
    }
    if (abs(dy) < 15 && dx < 15) tapScreen(touchLastX, touchLastY);
  }
}

void handleNowPlayingTap(int x, int y) {
  static uint32_t lastTap = 0;
  if (commandPending || millis() - lastTap < 250) return;
  PlayerCommand command{};
  if (btnPlay.contains(x, y)) command.action = current.isPlaying ? PlayerAction::Pause : PlayerAction::Play;
  else if (btnNext.contains(x, y)) command.action = PlayerAction::Next;
  else if (btnPrev.contains(x, y)) command.action = PlayerAction::Previous;
  else if (btnShuffle.contains(x, y)) command = {PlayerAction::Shuffle, !current.shuffle};
  else if (btnRepeat.contains(x, y))
    command = {PlayerAction::Repeat, current.repeatState == "off" ? 1 : current.repeatState == "context" ? 2 : 0};
  else if (x >= volBar.x - 12 && x <= volBar.x + volBar.w + 12 &&
           y >= 420 && y < TAB_TOP)
    command = {PlayerAction::Volume, constrain((x - volBar.x) * 100 / volBar.w, 0, 100)};
  else return;

  lastTap = millis();
  commandPending = queuePlayerCommand(command);
  commandNotice = commandPending ? "Confirmando..." : "Control no disponible";
  noticeUntil = millis() + 2100;
  drawPlayerHeader();
}

// ============================================================================
// UTILIDADES
// ============================================================================
String formatTime(long ms) {
  long totalSec = ms / 1000;
  int m = totalSec / 60, s = totalSec % 60;
  char buf[8];
  snprintf(buf, sizeof(buf), "%d:%02d", m, s);
  return String(buf);
}
