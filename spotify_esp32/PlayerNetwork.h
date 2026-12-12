#pragma once

#include <Arduino.h>
#include <memory>
#include <vector>

struct TrackInfo {
  String id, title, artist, artistId, albumArtUrl;
  long progressMs = 0, durationMs = 1;
  bool isPlaying = false, shuffle = false, valid = false;
  String repeatState = "off";
  int volumePercent = 50;
  uint32_t sampledAt = 0;
};

inline String trackKey(const TrackInfo& track) {
  if (!track.valid) return "";
  if (track.id.length()) return track.id;
  return track.artistId + "|" + track.title + "|" + track.durationMs;
}

enum class PlayerAction { Play, Pause, Next, Previous, Shuffle, Repeat, Volume };
struct PlayerCommand { PlayerAction action; int value = 0; };
enum class CommandResult { None, Confirmed, Rejected, Unconfirmed, Offline };

struct LyricLine { long timeMs; String text; };
struct LyricsData { String key, plain; std::vector<LyricLine> lines; };
struct ArtistData { String key, genres, bio; };
struct AlbumData {
  String url;
  uint8_t* bytes = nullptr;
  size_t size = 0;
  ~AlbumData() { free(bytes); }
};

bool startPlayerNetwork(long utcOffset, int daylightOffset);
void requestArtistInfo(bool enabled);
uint32_t spotifyRetrySeconds();
bool queuePlayerCommand(PlayerCommand command);
CommandResult receiveCommandResult();
std::unique_ptr<TrackInfo> receiveTrackInfo();
std::unique_ptr<LyricsData> receiveLyrics();
std::unique_ptr<ArtistData> receiveArtistInfo();
std::unique_ptr<AlbumData> receiveAlbum();
