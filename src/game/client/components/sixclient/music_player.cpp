#include "music_player.h"
#include "foreground_guard.h"
#include "music_player_lyrics.h"
#include <game/client/components/sixclient/spotify_connect.h>

#include "visualizer/analyzer.h"
#include "visualizer/service.h"
#include "visualizer/source_priority.h"

#include <base/color.h>
#include <base/math.h>
#include <base/dbg.h>
#include <base/fs.h>
#include <base/log.h>
#include <base/os.h>
#include <base/str.h>
#include <base/time.h>

#include <engine/engine.h>
#include <engine/font_icons.h>
#include <engine/graphics.h>
#include <engine/external/json-parser/json.h>
#include <engine/shared/beta_probe.h>
#include <engine/shared/config.h>
#include <engine/http.h>
#include <engine/shared/json.h>
#include <engine/shared/jobs.h>
#include <engine/storage.h>
#include <engine/textrender.h>

#include <generated/client_data.h>

#include <game/client/components/sixclient/media_decoder.h>
#include <game/client/components/hud_layout.h>
#include <game/client/sc_ui_animations.h>
#include <game/client/gameclient.h>
#include <game/client/ui.h>
#include <game/localization.h>
#include <game/version.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

#if !defined(SC_MUSICPLAYER_HAS_DBUS)
#define SC_MUSICPLAYER_HAS_DBUS 0
#endif

#if defined(CONF_PLATFORM_LINUX) && SC_MUSICPLAYER_HAS_DBUS
#include <dbus/dbus.h>
#endif

#if defined(CONF_PLATFORM_MACOS)
#include <fcntl.h>
#include <libproc.h>
#include <mach-o/dyld.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <climits>

extern char **environ;
#endif

#if defined(CONF_FAMILY_WINDOWS) && __has_include(<winrt/Windows.Media.Control.h>)
#define SC_MUSICPLAYER_HAS_WINRT 1
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>
#else
#define SC_MUSICPLAYER_HAS_WINRT 0
#endif

namespace
{
	static constexpr int MUSIC_ART_MAX_DIMENSION = 512;
	static constexpr int MUSIC_ART_MAX_FRAMES = 60;
	static constexpr int64_t MUSIC_ART_TEXTURE_UPLOAD_BUDGET_US = 1500;
	static constexpr int MUSIC_ART_MAX_TEXTURE_UPLOADS_PER_FRAME = 1;
	static constexpr int MUSIC_PLAYER_MAX_VISUALIZER_BARS = 12;
	static constexpr int COVER_BAR_SEGMENTS = 10;
	static constexpr size_t COVER_TINT_TARGET_SAMPLES = 4096u;
	static constexpr int COVER_BAR_TINT_X_SAMPLES = 18;
	static constexpr int COVER_BAR_TINT_Y_SAMPLES = 28;
	static constexpr int COVER_BAR_TINT_CELLS = MUSIC_PLAYER_MAX_VISUALIZER_BARS * COVER_BAR_SEGMENTS;

	static CUIRect HudToUiRect(const CUIRect &HudRect, const CUIRect &UiScreen, float HudWidth, float HudHeight)
	{
		CUIRect UiRect;
		UiRect.x = UiScreen.x + HudRect.x * UiScreen.w / HudWidth;
		UiRect.y = UiScreen.y + HudRect.y * UiScreen.h / HudHeight;
		UiRect.w = HudRect.w * UiScreen.w / HudWidth;
		UiRect.h = HudRect.h * UiScreen.h / HudHeight;
		return UiRect;
	}

	static bool MusicPlayerDebugEnabled(int Level)
	{
		(void)Level;
		return false;
	}

	static void MusicPlayerDebugLog(int Level, const char *pSubsystem, const char *pFmt, ...)
	{
		(void)Level;
		(void)pSubsystem;
		(void)pFmt;
	}

	enum class EMusicPlaybackState
	{
		STOPPED,
		PAUSED,
		PLAYING,
	};

	static const char *MusicPlaybackStateName(EMusicPlaybackState State)
	{
		switch(State)
		{
		case EMusicPlaybackState::STOPPED: return "stopped";
		case EMusicPlaybackState::PAUSED: return "paused";
		case EMusicPlaybackState::PLAYING: return "playing";
		}
		return "unknown";
	}

	struct SMusicArt
	{
		enum class EType
		{
			NONE,
			URL,
			BYTES,
		};

		EType m_Type = EType::NONE;
		std::string m_Key;
		std::string m_Url;
		std::vector<unsigned char> m_vBytes;
	};

	static std::string MusicVisualizerBinsSummary(const SixClientVisualizer::SVisualizerFrame &Visualizer)
	{
		char aBuf[128];
		str_format(aBuf, sizeof(aBuf), "%.2f,%.2f,%.2f,%.2f",
			Visualizer.m_aBands[0],
			Visualizer.m_aBands[1],
			Visualizer.m_aBands[2],
			Visualizer.m_aBands[3]);
		return aBuf;
	}

	struct SNowPlayingSnapshot
	{
		bool m_Valid = false;
		std::string m_ServiceId;
		std::string m_Title;
		std::string m_Artist;
		std::string m_Album;
		int64_t m_DurationMs = 0;
		int64_t m_PositionMs = 0;
		EMusicPlaybackState m_PlaybackState = EMusicPlaybackState::STOPPED;
		bool m_CanPrev = false;
		bool m_CanPlayPause = false;
		bool m_CanNext = false;
		bool m_HasVisualizer = false;
		SMusicArt m_Art;
		std::string m_TrackUri;
		SixClientVisualizer::SVisualizerFrame m_Visualizer;
	};

	static bool IsSpotifyTrackUri(const char *pUri)
	{
		static const char *s_pPrefix = "spotify:track:";
		if(!pUri || !str_startswith(pUri, s_pPrefix))
			return false;
		const char *pId = pUri + str_length(s_pPrefix);
		int Length = 0;
		for(; pId[Length] != '\0'; Length++)
		{
			const char c = pId[Length];
			if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
				return false;
		}
		return Length == 22;
	}

#if defined(CONF_PLATFORM_LINUX) && SC_MUSICPLAYER_HAS_DBUS
	static std::string SpotifyUriFromUrl(const std::string &Url)
	{
		static const char *s_pPrefix = "https://open.spotify.com/track/";
		if(!str_startswith(Url.c_str(), s_pPrefix))
			return {};
		std::string Id = Url.substr(str_length(s_pPrefix));
		Id = Id.substr(0, Id.find_first_of("?/#"));
		return Id.size() == 22 ? "spotify:track:" + Id : std::string();
	}
#endif

#if (defined(CONF_PLATFORM_LINUX) && SC_MUSICPLAYER_HAS_DBUS) || SC_MUSICPLAYER_HAS_WINRT
	static bool ShouldForceOrderedNavigation(const SNowPlayingSnapshot &Snapshot)
	{
		if(!Snapshot.m_Valid)
			return false;
		const bool HasAlbumContext = !Snapshot.m_Album.empty();
		const bool HasQueueContext = Snapshot.m_CanPrev && Snapshot.m_CanNext && Snapshot.m_DurationMs > 0;
		return HasAlbumContext || HasQueueContext;
	}
#endif

	static uint32_t HashBytes(std::string_view Value)
	{
		uint32_t Hash = 2166136261u;
		for(const unsigned char Byte : Value)
		{
			Hash ^= Byte;
			Hash *= 16777619u;
		}
		return Hash;
	}

	static uint32_t TrackAnimationSeed(const SNowPlayingSnapshot &Snapshot)
	{
		uint32_t Hash = HashBytes(Snapshot.m_ServiceId);
		Hash ^= HashBytes(Snapshot.m_Title) + 0x9e3779b9u + (Hash << 6) + (Hash >> 2);
		Hash ^= HashBytes(Snapshot.m_Artist) + 0x9e3779b9u + (Hash << 6) + (Hash >> 2);
		return Hash;
	}

	static float VisualizerValueNoise(uint32_t Seed, float T)
	{
		auto Hash = [Seed](int i) {
			uint32_t h = Seed ^ ((uint32_t)i * 0x27d4eb2du);
			h ^= h >> 15;
			h *= 0x2c1b3c6du;
			h ^= h >> 12;
			h *= 0x297a2d39u;
			h ^= h >> 15;
			return (h & 0xffffu) / 65535.0f;
		};
		const float Base = std::floor(T);
		const float Frac = T - Base;
		const float Smooth = Frac * Frac * (3.0f - 2.0f * Frac);
		const float A = Hash((int)Base);
		return A + (Hash((int)Base + 1) - A) * Smooth;
	}

	static float VisualizerBarTargetLevel(const SNowPlayingSnapshot &Snapshot, float TimeSeconds, float PositionSeconds, int BarIndex, int NumBars)
	{
		const uint32_t Seed = TrackAnimationSeed(Snapshot);
		const float BarT = BarIndex / std::max(1.0f, (float)(NumBars - 1));
		const float Bpm = 92.0f + (float)(Seed % 37u);
		const float Beat = PositionSeconds * Bpm / 60.0f;
		auto Fract = [](float Value) { return Value - std::floor(Value); };

		const float Kick = std::exp(-Fract(Beat) * 3.2f);
		const float Snare = std::exp(-Fract((Beat - 1.0f) * 0.5f) * 2.0f * 3.0f);
		const float Hat = std::exp(-Fract(Beat * 2.0f) * 4.5f);
		const float Melody = VisualizerValueNoise(Seed + (uint32_t)BarIndex * 977u, TimeSeconds * 1.4f + BarIndex * 0.37f);
		const float Section = 0.74f + 0.26f * VisualizerValueNoise(Seed ^ 0xa5a5u, Beat / 16.0f);

		const float KickWeight = std::pow(1.0f - BarT, 1.6f);
		const float SnareCenter = (BarT - 0.5f) / 0.28f;
		const float SnareWeight = std::exp(-SnareCenter * SnareCenter);
		const float HatWeight = std::pow(BarT, 1.5f);
		const float Tilt = 0.10f + 0.16f * (1.0f - BarT);
		const float Level = Section * (Tilt + 0.58f * Kick * KickWeight + 0.40f * Snare * SnareWeight + 0.30f * Hat * HatWeight + 0.30f * Melody);
		return std::clamp(Level, 0.05f, 1.0f);
	}

	class IMusicPlaybackProvider
	{
	public:
		virtual ~IMusicPlaybackProvider() = default;

		virtual bool Poll(SNowPlayingSnapshot &Out) = 0;
		virtual void Previous() = 0;
		virtual void PlayPause() = 0;
		virtual void Next() = 0;
		virtual void PlayUri(const std::string &Uri, int64_t PositionMs)
		{
			(void)Uri;
			(void)PositionMs;
		}
		virtual void SeekTo(int64_t PositionMs, int64_t CurrentPositionMs)
		{
			(void)PositionMs;
			(void)CurrentPositionMs;
		}
	};

	static bool IsUrlScheme(const std::string &Url, const char *pScheme)
	{
		const int SchemeLength = str_length(pScheme);
		return Url.size() >= static_cast<size_t>(SchemeLength) && str_comp_num(Url.c_str(), pScheme, SchemeLength) == 0;
	}

	static std::string UrlDecode(std::string_view Encoded)
	{
		std::string Decoded;
		Decoded.reserve(Encoded.size());
		for(size_t i = 0; i < Encoded.size(); ++i)
		{
			const char c = Encoded[i];
			if(c == '%' && i + 2 < Encoded.size())
			{
				auto HexToInt = [](char Hex) -> int {
					if(Hex >= '0' && Hex <= '9')
						return Hex - '0';
					if(Hex >= 'a' && Hex <= 'f')
						return 10 + (Hex - 'a');
					if(Hex >= 'A' && Hex <= 'F')
						return 10 + (Hex - 'A');
					return -1;
				};
				const int High = HexToInt(Encoded[i + 1]);
				const int Low = HexToInt(Encoded[i + 2]);
				if(High >= 0 && Low >= 0)
				{
					Decoded.push_back((char)((High << 4) | Low));
					i += 2;
					continue;
				}
			}
			else if(c == '+')
			{
				Decoded.push_back(' ');
				continue;
			}
			Decoded.push_back(c);
		}
		return Decoded;
	}

	static std::string FileUrlToPath(const std::string &Url)
	{
		if(!IsUrlScheme(Url, "file://"))
			return Url;

		size_t PathOffset = 7;
		if(Url.compare(PathOffset, 9, "localhost") == 0)
			PathOffset += 9;
		std::string Path = Url.substr(PathOffset);
		if(!Path.empty() && Path[0] != '/')
			Path.insert(Path.begin(), '/');
		return UrlDecode(Path);
	}

	static std::string BuildSnapshotTrackKey(const SNowPlayingSnapshot &Snapshot)
	{
		return Snapshot.m_ServiceId + "|" + Snapshot.m_Title + "|" + Snapshot.m_Artist + "|" + std::to_string(Snapshot.m_DurationMs);
	}

#if SC_MUSICPLAYER_HAS_WINRT
	static std::string TrimCopy(std::string Value)
	{
		auto IsSpace = [](unsigned char c) {
			return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
		};

		while(!Value.empty() && IsSpace((unsigned char)Value.front()))
			Value.erase(Value.begin());
		while(!Value.empty() && IsSpace((unsigned char)Value.back()))
			Value.pop_back();
		return Value;
	}

	static std::string FirstNonEmpty(std::string_view Primary, std::string_view Secondary)
	{
		if(!Primary.empty())
			return std::string(Primary);
		if(!Secondary.empty())
			return std::string(Secondary);
		return {};
	}

	static void ApplyBrowserMediaFallbacks(std::string &Title, std::string &Artist, const std::string &Subtitle, const std::string &AlbumArtist)
	{
		Title = TrimCopy(Title);
		Artist = TrimCopy(Artist);
		const std::string TrimmedSubtitle = TrimCopy(Subtitle);
		const std::string TrimmedAlbumArtist = TrimCopy(AlbumArtist);

		if(Title.empty())
			Title = FirstNonEmpty(TrimmedSubtitle, TrimmedAlbumArtist);
		if(Artist.empty())
			Artist = FirstNonEmpty(TrimmedAlbumArtist, TrimmedSubtitle);

		if(Title == Artist)
			Artist.clear();
	}
#endif

#if defined(CONF_PLATFORM_LINUX) && SC_MUSICPLAYER_HAS_DBUS
	static int MusicServicePriorityScore(std::string_view ServiceId, bool IsCurrentService)
	{
		const int Priority = SixClientVisualizer::PlayerSourcePriority(ServiceId);
		if(Priority <= (int)SixClientVisualizer::EMediaSourcePriority::DISCORD)
			return -100000;

		int Score = Priority;
		if(IsCurrentService)
			Score += 1000;
		return Score;
	}
#endif

	struct SGameTimerDisplay
	{
		bool m_Valid = false;
		bool m_Warning = false;
		bool m_Blink = false;
		std::string m_Text;
	};

	static SGameTimerDisplay BuildGameTimerDisplay(const CNetObj_GameInfo *pGameInfo, int GameTick, int GameTickSpeed, bool ForcePreview)
	{
		SGameTimerDisplay Result;
		const bool HasGameInfo = pGameInfo != nullptr;
		if(!HasGameInfo && !ForcePreview)
			return Result;

		if(!ForcePreview && (pGameInfo->m_GameStateFlags & GAMESTATEFLAG_SUDDENDEATH))
		{
			Result.m_Valid = true;
			Result.m_Text = Localize("Sudden Death");
			return Result;
		}

		int Time = 0;
		if(HasGameInfo && pGameInfo->m_TimeLimit && pGameInfo->m_WarmupTimer <= 0)
		{
			Time = pGameInfo->m_TimeLimit * 60 - ((GameTick - pGameInfo->m_RoundStartTick) / GameTickSpeed);
			if(pGameInfo->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER)
				Time = 0;
			Result.m_Warning = Time <= 60;
		}
		else if(HasGameInfo && (pGameInfo->m_GameStateFlags & GAMESTATEFLAG_RACETIME))
		{
			Time = (GameTick + pGameInfo->m_WarmupTimer) / GameTickSpeed;
		}
		else if(HasGameInfo)
		{
			Time = (GameTick - pGameInfo->m_RoundStartTick) / GameTickSpeed;
		}
		else
		{
			Time = 12 * 60 + 34;
		}

		char aBuf[32];
		str_time((int64_t)Time * 100, ETimeFormat::DAYS, aBuf, sizeof(aBuf));
		Result.m_Valid = true;
		Result.m_Text = aBuf;
		Result.m_Blink = Result.m_Warning && Time <= 10 && (2 * time_get() / time_freq()) % 2;
		return Result;
	}

#if defined(CONF_PLATFORM_LINUX) && SC_MUSICPLAYER_HAS_DBUS
	class CLinuxNowPlayingProvider final : public IMusicPlaybackProvider
	{
		DBusConnection *m_pConnection = nullptr;
		std::string m_CurrentService;
		SNowPlayingSnapshot m_LastSnapshot;
		bool m_ShuffleForcedForCurrentService = false;

		bool EnsureConnection()
		{
			if(m_pConnection != nullptr)
				return true;

			DBusError Error;
			dbus_error_init(&Error);
			m_pConnection = dbus_bus_get(DBUS_BUS_SESSION, &Error);
			if(dbus_error_is_set(&Error))
			{
				dbus_error_free(&Error);
				m_pConnection = nullptr;
			}
			if(m_pConnection != nullptr)
				dbus_connection_set_exit_on_disconnect(m_pConnection, false);
			return m_pConnection != nullptr;
		}

		static bool NextDictEntry(DBusMessageIter &ArrayIter, DBusMessageIter &EntryIter, const char *&pKey, DBusMessageIter &VariantIter)
		{
			if(dbus_message_iter_get_arg_type(&ArrayIter) != DBUS_TYPE_DICT_ENTRY)
				return false;
			dbus_message_iter_recurse(&ArrayIter, &EntryIter);
			if(dbus_message_iter_get_arg_type(&EntryIter) != DBUS_TYPE_STRING)
				return false;
			dbus_message_iter_get_basic(&EntryIter, &pKey);
			if(!dbus_message_iter_next(&EntryIter) || dbus_message_iter_get_arg_type(&EntryIter) != DBUS_TYPE_VARIANT)
				return false;
			VariantIter = EntryIter;
			return true;
		}

		static bool VariantToString(DBusMessageIter VariantIter, std::string &Out)
		{
			DBusMessageIter ValueIter;
			dbus_message_iter_recurse(&VariantIter, &ValueIter);
			const int Type = dbus_message_iter_get_arg_type(&ValueIter);
			if(Type != DBUS_TYPE_STRING && Type != DBUS_TYPE_OBJECT_PATH)
				return false;
			const char *pValue = nullptr;
			dbus_message_iter_get_basic(&ValueIter, &pValue);
			Out = pValue != nullptr ? pValue : "";
			return true;
		}

		static bool VariantToBool(DBusMessageIter VariantIter, bool &Out)
		{
			DBusMessageIter ValueIter;
			dbus_message_iter_recurse(&VariantIter, &ValueIter);
			if(dbus_message_iter_get_arg_type(&ValueIter) != DBUS_TYPE_BOOLEAN)
				return false;
			dbus_bool_t Value = false;
			dbus_message_iter_get_basic(&ValueIter, &Value);
			Out = Value != 0;
			return true;
		}

		static bool VariantToInt64(DBusMessageIter VariantIter, int64_t &Out)
		{
			DBusMessageIter ValueIter;
			dbus_message_iter_recurse(&VariantIter, &ValueIter);
			const int Type = dbus_message_iter_get_arg_type(&ValueIter);
			if(Type == DBUS_TYPE_INT64)
			{
				dbus_int64_t Value = 0;
				dbus_message_iter_get_basic(&ValueIter, &Value);
				Out = Value;
				return true;
			}
			if(Type == DBUS_TYPE_UINT64)
			{
				dbus_uint64_t Value = 0;
				dbus_message_iter_get_basic(&ValueIter, &Value);
				Out = (int64_t)Value;
				return true;
			}
			if(Type == DBUS_TYPE_INT32)
			{
				dbus_int32_t Value = 0;
				dbus_message_iter_get_basic(&ValueIter, &Value);
				Out = Value;
				return true;
			}
			if(Type == DBUS_TYPE_UINT32)
			{
				dbus_uint32_t Value = 0;
				dbus_message_iter_get_basic(&ValueIter, &Value);
				Out = Value;
				return true;
			}
			return false;
		}

		static bool VariantToJoinedStringArray(DBusMessageIter VariantIter, std::string &Out)
		{
			DBusMessageIter ValueIter;
			dbus_message_iter_recurse(&VariantIter, &ValueIter);
			if(dbus_message_iter_get_arg_type(&ValueIter) != DBUS_TYPE_ARRAY)
				return false;

			DBusMessageIter ArrayIter;
			dbus_message_iter_recurse(&ValueIter, &ArrayIter);
			Out.clear();
			while(dbus_message_iter_get_arg_type(&ArrayIter) == DBUS_TYPE_STRING)
			{
				const char *pValue = nullptr;
				dbus_message_iter_get_basic(&ArrayIter, &pValue);
				if(pValue != nullptr && pValue[0] != '\0')
				{
					if(!Out.empty())
						Out += ", ";
					Out += pValue;
				}
				if(!dbus_message_iter_next(&ArrayIter))
					break;
			}
			return true;
		}

		bool ParseMetadata(DBusMessageIter VariantIter, SNowPlayingSnapshot &Out) const
		{
			std::string AlbumArtist;
			DBusMessageIter MetadataVariant;
			dbus_message_iter_recurse(&VariantIter, &MetadataVariant);
			if(dbus_message_iter_get_arg_type(&MetadataVariant) != DBUS_TYPE_ARRAY)
				return false;

			DBusMessageIter MetadataArray;
			dbus_message_iter_recurse(&MetadataVariant, &MetadataArray);
			while(dbus_message_iter_get_arg_type(&MetadataArray) == DBUS_TYPE_DICT_ENTRY)
			{
				DBusMessageIter EntryIter;
				DBusMessageIter ValueVariantIter;
				const char *pKey = nullptr;
				if(NextDictEntry(MetadataArray, EntryIter, pKey, ValueVariantIter))
				{
					if(str_comp(pKey, "xesam:title") == 0)
					{
						VariantToString(ValueVariantIter, Out.m_Title);
					}
					else if(str_comp(pKey, "xesam:artist") == 0)
					{
						VariantToJoinedStringArray(ValueVariantIter, Out.m_Artist);
					}
					else if(str_comp(pKey, "xesam:albumArtist") == 0)
					{
						VariantToJoinedStringArray(ValueVariantIter, AlbumArtist);
					}
					else if(str_comp(pKey, "xesam:album") == 0)
					{
						VariantToString(ValueVariantIter, Out.m_Album);
					}
					else if(str_comp(pKey, "mpris:length") == 0)
					{
						int64_t DurationUs = 0;
						if(VariantToInt64(ValueVariantIter, DurationUs))
							Out.m_DurationMs = std::max<int64_t>(0, DurationUs / 1000);
					}
					else if(str_comp(pKey, "xesam:url") == 0)
					{
						std::string Url;
						if(VariantToString(ValueVariantIter, Url))
							Out.m_TrackUri = SpotifyUriFromUrl(Url);
					}
					else if(str_comp(pKey, "mpris:artUrl") == 0)
					{
						std::string ArtUrl;
						if(VariantToString(ValueVariantIter, ArtUrl) && !ArtUrl.empty())
						{
							Out.m_Art.m_Type = SMusicArt::EType::URL;
							Out.m_Art.m_Url = ArtUrl;
							Out.m_Art.m_Key = ArtUrl;
						}
					}
				}

				if(!dbus_message_iter_next(&MetadataArray))
					break;
			}
			if(Out.m_Artist.empty())
				Out.m_Artist = std::move(AlbumArtist);
			return true;
		}

		DBusMessage *CallMethod(const char *pService, const char *pPath, const char *pInterface, const char *pMethod, const char *pSingleStringArg = nullptr) const
		{
			if(m_pConnection == nullptr)
				return nullptr;

			DBusMessage *pMsg = dbus_message_new_method_call(pService, pPath, pInterface, pMethod);
			if(pMsg == nullptr)
				return nullptr;

			if(pSingleStringArg != nullptr)
			{
				const char *pArg = pSingleStringArg;
				if(!dbus_message_append_args(pMsg, DBUS_TYPE_STRING, &pArg, DBUS_TYPE_INVALID))
				{
					dbus_message_unref(pMsg);
					return nullptr;
				}
			}

			DBusError Error;
			dbus_error_init(&Error);
			DBusMessage *pReply = dbus_connection_send_with_reply_and_block(m_pConnection, pMsg, 1000, &Error);
			dbus_message_unref(pMsg);
			if(dbus_error_is_set(&Error))
			{
				dbus_error_free(&Error);
				if(pReply != nullptr)
					dbus_message_unref(pReply);
				return nullptr;
			}
			return pReply;
		}

		std::vector<std::string> ListServices()
		{
			std::vector<std::string> vServices;
			DBusMessage *pReply = CallMethod("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames");
			if(pReply == nullptr)
				return vServices;

			DBusMessageIter RootIter;
			if(dbus_message_iter_init(pReply, &RootIter) && dbus_message_iter_get_arg_type(&RootIter) == DBUS_TYPE_ARRAY)
			{
				DBusMessageIter ArrayIter;
				dbus_message_iter_recurse(&RootIter, &ArrayIter);
				while(dbus_message_iter_get_arg_type(&ArrayIter) == DBUS_TYPE_STRING)
				{
					const char *pName = nullptr;
					dbus_message_iter_get_basic(&ArrayIter, &pName);
					if(pName != nullptr && str_startswith(pName, "org.mpris.MediaPlayer2.") &&
						!SixClientVisualizer::LooksLikeDiscordPlayer(pName))
						vServices.emplace_back(pName);
					if(!dbus_message_iter_next(&ArrayIter))
						break;
				}
			}
			dbus_message_unref(pReply);

			std::sort(vServices.begin(), vServices.end(), [&](const std::string &Left, const std::string &Right) {
				const int LeftScore = MusicServicePriorityScore(Left, Left == m_CurrentService);
				const int RightScore = MusicServicePriorityScore(Right, Right == m_CurrentService);
				if(LeftScore != RightScore)
					return LeftScore > RightScore;
				return Left < Right;
			});
			return vServices;
		}

		bool ReadServiceSnapshot(const std::string &Service, SNowPlayingSnapshot &Out)
		{
			DBusMessage *pReply = CallMethod(Service.c_str(), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "GetAll", "org.mpris.MediaPlayer2.Player");
			if(pReply == nullptr)
				return false;

			Out = SNowPlayingSnapshot();
			Out.m_ServiceId = Service;

			DBusMessageIter RootIter;
			if(!dbus_message_iter_init(pReply, &RootIter) || dbus_message_iter_get_arg_type(&RootIter) != DBUS_TYPE_ARRAY)
			{
				dbus_message_unref(pReply);
				return false;
			}

			DBusMessageIter ArrayIter;
			dbus_message_iter_recurse(&RootIter, &ArrayIter);
			while(dbus_message_iter_get_arg_type(&ArrayIter) == DBUS_TYPE_DICT_ENTRY)
			{
				DBusMessageIter EntryIter;
				DBusMessageIter ValueVariantIter;
				const char *pKey = nullptr;
				if(NextDictEntry(ArrayIter, EntryIter, pKey, ValueVariantIter))
				{
					if(str_comp(pKey, "PlaybackStatus") == 0)
					{
						std::string Status;
						if(VariantToString(ValueVariantIter, Status))
						{
							if(Status == "Playing")
								Out.m_PlaybackState = EMusicPlaybackState::PLAYING;
							else if(Status == "Paused")
								Out.m_PlaybackState = EMusicPlaybackState::PAUSED;
							else
								Out.m_PlaybackState = EMusicPlaybackState::STOPPED;
						}
					}
					else if(str_comp(pKey, "Position") == 0)
					{
						int64_t PositionUs = 0;
						if(VariantToInt64(ValueVariantIter, PositionUs))
							Out.m_PositionMs = std::max<int64_t>(0, PositionUs / 1000);
					}
					else if(str_comp(pKey, "CanGoPrevious") == 0)
						VariantToBool(ValueVariantIter, Out.m_CanPrev);
					else if(str_comp(pKey, "CanGoNext") == 0)
						VariantToBool(ValueVariantIter, Out.m_CanNext);
					else if(str_comp(pKey, "CanPlay") == 0)
					{
						bool CanPlay = false;
						if(VariantToBool(ValueVariantIter, CanPlay))
							Out.m_CanPlayPause = Out.m_CanPlayPause || CanPlay;
					}
					else if(str_comp(pKey, "CanPause") == 0)
					{
						bool CanPause = false;
						if(VariantToBool(ValueVariantIter, CanPause))
							Out.m_CanPlayPause = Out.m_CanPlayPause || CanPause;
					}
					else if(str_comp(pKey, "Metadata") == 0)
						ParseMetadata(ValueVariantIter, Out);
				}

				if(!dbus_message_iter_next(&ArrayIter))
					break;
			}

			dbus_message_unref(pReply);
			Out.m_Valid = Out.m_PlaybackState != EMusicPlaybackState::STOPPED && (!Out.m_Title.empty() || !Out.m_Artist.empty() || !Out.m_Album.empty());
			if(Out.m_Art.m_Key.empty() && Out.m_Art.m_Type == SMusicArt::EType::NONE)
				Out.m_Art.m_Key = Out.m_ServiceId + "|" + Out.m_Title + "|" + Out.m_Artist;
			return Out.m_Valid;
		}

		void SendPlayerMethod(const char *pMethod)
		{
			if(m_CurrentService.empty() || !EnsureConnection())
				return;
			if(DBusMessage *pReply = CallMethod(m_CurrentService.c_str(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", pMethod))
				dbus_message_unref(pReply);
		}

		bool SetShuffle(bool Enabled)
		{
			if(m_CurrentService.empty() || !EnsureConnection())
				return false;

			DBusMessage *pMsg = dbus_message_new_method_call(
				m_CurrentService.c_str(),
				"/org/mpris/MediaPlayer2",
				"org.freedesktop.DBus.Properties",
				"Set");
			if(pMsg == nullptr)
				return false;

			const char *pInterface = "org.mpris.MediaPlayer2.Player";
			const char *pProperty = "Shuffle";
			dbus_bool_t ShuffleValue = Enabled ? true : false;

			DBusMessageIter ArgsIter;
			DBusMessageIter VariantIter;
			dbus_message_iter_init_append(pMsg, &ArgsIter);
			if(!dbus_message_iter_append_basic(&ArgsIter, DBUS_TYPE_STRING, &pInterface) ||
				!dbus_message_iter_append_basic(&ArgsIter, DBUS_TYPE_STRING, &pProperty) ||
				!dbus_message_iter_open_container(&ArgsIter, DBUS_TYPE_VARIANT, DBUS_TYPE_BOOLEAN_AS_STRING, &VariantIter) ||
				!dbus_message_iter_append_basic(&VariantIter, DBUS_TYPE_BOOLEAN, &ShuffleValue) ||
				!dbus_message_iter_close_container(&ArgsIter, &VariantIter))
			{
				dbus_message_unref(pMsg);
				return false;
			}

			DBusError Error;
			dbus_error_init(&Error);
			DBusMessage *pReply = dbus_connection_send_with_reply_and_block(m_pConnection, pMsg, 1000, &Error);
			dbus_message_unref(pMsg);
			if(dbus_error_is_set(&Error))
			{
				dbus_error_free(&Error);
				if(pReply != nullptr)
					dbus_message_unref(pReply);
				return false;
			}

			if(pReply != nullptr)
				dbus_message_unref(pReply);
			return true;
		}

		void DisableShuffleForOrderedNavigation()
		{
			if(!ShouldForceOrderedNavigation(m_LastSnapshot))
			{
				m_ShuffleForcedForCurrentService = false;
				return;
			}
			if(m_ShuffleForcedForCurrentService)
				return;

			if(SetShuffle(false))
				m_ShuffleForcedForCurrentService = true;
		}

	public:
		~CLinuxNowPlayingProvider() override
		{
			if(m_pConnection != nullptr)
				dbus_connection_unref(m_pConnection);
		}

		bool Poll(SNowPlayingSnapshot &Out) override
		{
			Out = SNowPlayingSnapshot();
			if(!EnsureConnection())
				return false;

			int BestScore = -1;
			for(const std::string &Service : ListServices())
			{
				SNowPlayingSnapshot Candidate;
				if(!ReadServiceSnapshot(Service, Candidate))
					continue;

				// a playing service always beats a paused one, even the current service (+1000): a paused
				// video in the browser must not keep the HUD once music starts elsewhere
				int Score = Candidate.m_PlaybackState == EMusicPlaybackState::PLAYING ? 10000 : 10;
				Score += MusicServicePriorityScore(Service, Service == m_CurrentService);
				if(!Candidate.m_Title.empty())
					Score += 2;
				if(!Candidate.m_Artist.empty())
					Score += 1;

				if(Score > BestScore)
				{
					BestScore = Score;
					Out = std::move(Candidate);
				}
			}

			if(BestScore < 0)
			{
				m_CurrentService.clear();
				m_LastSnapshot = SNowPlayingSnapshot();
				m_ShuffleForcedForCurrentService = false;
				return false;
			}

			if(m_CurrentService != Out.m_ServiceId)
				m_ShuffleForcedForCurrentService = false;
			m_CurrentService = Out.m_ServiceId;
			m_LastSnapshot = Out;
			return true;
		}

		void Previous() override
		{
			DisableShuffleForOrderedNavigation();
			SendPlayerMethod("Previous");
		}
		void PlayPause() override { SendPlayerMethod("PlayPause"); }
		void PlayUri(const std::string &Uri, int64_t PositionMs) override
		{
			if(!IsSpotifyTrackUri(Uri.c_str()))
				return;
			if(!EnsureConnection())
				return;

			std::string Service = m_CurrentService;
			if(Service.empty() || Service.find("spotify") == std::string::npos)
			{
				for(const std::string &Candidate : ListServices())
				{
					std::string Lower = Candidate;
					for(char &Ch : Lower)
						Ch = (char)std::tolower((unsigned char)Ch);
					if(Lower.find("spotify") != std::string::npos)
					{
						Service = Candidate;
						break;
					}
				}
			}
			if(Service.empty())
				return;

			if(DBusMessage *pPause = CallMethod(Service.c_str(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "Pause"))
				dbus_message_unref(pPause);
			std::this_thread::sleep_for(std::chrono::milliseconds(200));
			if(DBusMessage *pOpen = CallMethod(Service.c_str(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "OpenUri", Uri.c_str()))
				dbus_message_unref(pOpen);
			std::this_thread::sleep_for(std::chrono::milliseconds(150));
			if(DBusMessage *pPlay = CallMethod(Service.c_str(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "Play"))
				dbus_message_unref(pPlay);
			if(PositionMs > 0)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(200));
				SeekTo(PositionMs, 0);
			}
			m_CurrentService = Service;
		}
		void SeekTo(int64_t PositionMs, int64_t CurrentPositionMs) override
		{
			if(m_CurrentService.empty() || !EnsureConnection() || m_pConnection == nullptr)
				return;
			DBusMessage *pMsg = dbus_message_new_method_call(m_CurrentService.c_str(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", "Seek");
			if(pMsg == nullptr)
				return;
			dbus_int64_t OffsetUs = (dbus_int64_t)(PositionMs - CurrentPositionMs) * 1000;
			if(dbus_message_append_args(pMsg, DBUS_TYPE_INT64, &OffsetUs, DBUS_TYPE_INVALID) && dbus_connection_send(m_pConnection, pMsg, nullptr))
				dbus_connection_flush(m_pConnection);
			dbus_message_unref(pMsg);
		}
		void Next() override
		{
			DisableShuffleForOrderedNavigation();
			SendPlayerMethod("Next");
		}
	};
#endif

#if defined(CONF_FAMILY_WINDOWS) && SC_MUSICPLAYER_HAS_WINRT
	namespace WmControl = winrt::Windows::Media::Control;
	namespace WStreams = winrt::Windows::Storage::Streams;

	class CWindowsNowPlayingProvider final : public IMusicPlaybackProvider
	{
		std::thread m_WorkerThread;
		std::mutex m_Mutex;
		std::condition_variable m_Cv;
		bool m_Shutdown = false;
		// 667client
		std::atomic<bool> m_ShutdownFlag{false};
		// 667client
		std::map<std::string, std::vector<unsigned char>> m_ThumbnailCache;
		bool m_PollRequested = true;
		bool m_RequestPrev = false;
		bool m_RequestPlayPause = false;
		bool m_RequestNext = false;
		int64_t m_SeekTargetMs = -1;
		std::string m_PlayUriRequest;
		int64_t m_PlayUriPositionMs = 0;
		bool m_HasSnapshot = false;
		SNowPlayingSnapshot m_LatestSnapshot;

		static int64_t ToMilliseconds(winrt::Windows::Foundation::TimeSpan TimeSpan)
		{
			return std::max<int64_t>(0, TimeSpan.count() / 10000);
		}

		static EMusicPlaybackState TranslatePlaybackState(WmControl::GlobalSystemMediaTransportControlsSessionPlaybackStatus Status)
		{
			if(Status == WmControl::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing)
				return EMusicPlaybackState::PLAYING;
			if(Status == WmControl::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused ||
				Status == WmControl::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Opened ||
				Status == WmControl::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Changing)
				return EMusicPlaybackState::PAUSED;
			return EMusicPlaybackState::STOPPED;
		}

		static std::vector<unsigned char> ReadThumbnailBytes(const WStreams::IRandomAccessStreamReference &Thumbnail)
		{
			std::vector<unsigned char> vBytes;
			if(!Thumbnail)
				return vBytes;
			try
			{
				auto Stream = Thumbnail.OpenReadAsync().get();
				const uint64_t Size = Stream.Size();
				if(Size == 0 || Size > 8ull * 1024ull * 1024ull)
					return vBytes;

				WStreams::DataReader Reader(Stream);
				Reader.LoadAsync((uint32_t)Size).get();
				vBytes.resize((size_t)Size);
				Reader.ReadBytes(winrt::array_view<uint8_t>(vBytes));
			}
			catch(...)
			{
				vBytes.clear();
			}
			return vBytes;
		}

		static std::string SessionId(const WmControl::GlobalSystemMediaTransportControlsSession &Session)
		{
			return Session ? winrt::to_string(Session.SourceAppUserModelId()) : std::string();
		}

		static WmControl::GlobalSystemMediaTransportControlsSessionManager RequestManager()
		{
			try
			{
				return WmControl::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
			}
			catch(...)
			{
				return nullptr;
			}
		}

		template<typename TSession>
		static void DisableShuffleForOrderedNavigation(TSession &&Session, const SNowPlayingSnapshot &Snapshot)
		{
			if(!ShouldForceOrderedNavigation(Snapshot))
				return;
			if constexpr(requires { Session.TryChangeShuffleActiveAsync(false); })
			{
				try
				{
					Session.TryChangeShuffleActiveAsync(false).get();
				}
				catch(...)
				{
				}
			}
		}

		bool QuerySession(const WmControl::GlobalSystemMediaTransportControlsSession &Session, SNowPlayingSnapshot &Out)
		{
			Out = SNowPlayingSnapshot();
			if(!Session)
				return false;

			try
			{
				Out.m_ServiceId = SessionId(Session);

				auto PlaybackInfo = Session.GetPlaybackInfo();
				if(!PlaybackInfo)
					return false;
				Out.m_PlaybackState = TranslatePlaybackState(PlaybackInfo.PlaybackStatus());

				if(auto Timeline = Session.GetTimelineProperties())
				{
					Out.m_PositionMs = ToMilliseconds(Timeline.Position());
					Out.m_DurationMs = std::max<int64_t>(0, ToMilliseconds(Timeline.EndTime()) - ToMilliseconds(Timeline.StartTime()));
				}

				if(auto Controls = PlaybackInfo.Controls())
				{
					Out.m_CanPrev = Controls.IsPreviousEnabled();
					Out.m_CanNext = Controls.IsNextEnabled();
					Out.m_CanPlayPause = Controls.IsPauseEnabled() || Controls.IsPlayEnabled() || Controls.IsPlayPauseToggleEnabled();
				}
			}
			catch(...)
			{
				return false;
			}

			try
			{
				auto MediaProps = Session.TryGetMediaPropertiesAsync().get();
				if(MediaProps)
				{
					Out.m_Title = winrt::to_string(MediaProps.Title());
					Out.m_Artist = winrt::to_string(MediaProps.Artist());
					Out.m_Album = winrt::to_string(MediaProps.AlbumTitle());
					ApplyBrowserMediaFallbacks(Out.m_Title, Out.m_Artist,
						winrt::to_string(MediaProps.Subtitle()),
						winrt::to_string(MediaProps.AlbumArtist()));

					// 667client
					const std::string TrackKey = Out.m_ServiceId + "|" + Out.m_Title + "|" + Out.m_Artist;
					std::vector<unsigned char> vArtBytes;
					if(const auto It = m_ThumbnailCache.find(TrackKey); It != m_ThumbnailCache.end())
						vArtBytes = It->second;
					else
					{
						vArtBytes = ReadThumbnailBytes(MediaProps.Thumbnail());
						if(!vArtBytes.empty())
						{
							if(m_ThumbnailCache.size() >= 8)
								m_ThumbnailCache.clear();
							m_ThumbnailCache.emplace(TrackKey, vArtBytes);
						}
					}
					// 667client
					if(!vArtBytes.empty())
					{
						Out.m_Art.m_Type = SMusicArt::EType::BYTES;
						Out.m_Art.m_Key = Out.m_ServiceId + "|" + Out.m_Title + "|" + Out.m_Artist + "|" + std::to_string(vArtBytes.size());
						Out.m_Art.m_vBytes = std::move(vArtBytes);
					}
					else
					{
						Out.m_Art.m_Key = Out.m_ServiceId + "|" + Out.m_Title + "|" + Out.m_Artist;
					}
				}
			}
			catch(...)
			{
			}

			if(Out.m_Art.m_Key.empty())
				Out.m_Art.m_Key = Out.m_ServiceId + "|" + Out.m_Title + "|" + Out.m_Artist;

			Out.m_Valid =
				Out.m_PlaybackState != EMusicPlaybackState::STOPPED &&
				(!Out.m_Title.empty() || !Out.m_Artist.empty() || !Out.m_Album.empty() || Out.m_CanPlayPause || Out.m_CanPrev || Out.m_CanNext);
			return Out.m_Valid;
		}

		static std::optional<WmControl::GlobalSystemMediaTransportControlsSession> FindTrackedSession(WmControl::GlobalSystemMediaTransportControlsSessionManager &Manager, const std::string &CurrentSessionId)
		{
			if(!Manager || CurrentSessionId.empty())
				return std::nullopt;

			try
			{
				auto Sessions = Manager.GetSessions();
				const uint32_t Count = Sessions.Size();
				for(uint32_t i = 0; i < Count; ++i)
				{
					auto Session = Sessions.GetAt(i);
					if(SessionId(Session) == CurrentSessionId)
						return Session;
				}
			}
			catch(...)
			{
			}
			return std::nullopt;
		}

		static int SessionScore(const SNowPlayingSnapshot &Snapshot, const std::string &CurrentSessionId, const std::string &SystemCurrentSessionId)
		{
			// playing outweighs every bonus below together, so a paused session (a series paused in the
			// browser) never keeps the HUD over music that is playing
			int Score = 0;
			if(Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING)
				Score += 100;
			else if(Snapshot.m_PlaybackState == EMusicPlaybackState::PAUSED)
				Score += 10;

			if(Snapshot.m_ServiceId == CurrentSessionId)
				Score += 5;
			if(Snapshot.m_ServiceId == SystemCurrentSessionId)
				Score += 3;
			if(!Snapshot.m_Title.empty())
				Score += 3;
			if(!Snapshot.m_Artist.empty())
				Score += 2;
			if(!Snapshot.m_Album.empty())
				Score += 1;
			if(Snapshot.m_CanPlayPause)
				Score += 1;
			return Score;
		}

		static std::optional<WmControl::GlobalSystemMediaTransportControlsSession> FindSpotifySession(WmControl::GlobalSystemMediaTransportControlsSessionManager &Manager)
		{
			if(!Manager)
				return std::nullopt;
			try
			{
				auto Sessions = Manager.GetSessions();
				const uint32_t Count = Sessions.Size();
				for(uint32_t i = 0; i < Count; ++i)
				{
					auto Session = Sessions.GetAt(i);
					std::string Id = SessionId(Session);
					for(char &Ch : Id)
						Ch = (char)std::tolower((unsigned char)Ch);
					if(Id.find("spotify") != std::string::npos)
						return Session;
				}
			}
			catch(...)
			{
			}
			return std::nullopt;
		}

		template<typename TAction>
		static void WithSession(WmControl::GlobalSystemMediaTransportControlsSessionManager &Manager, const std::string &CurrentSessionId, TAction &&Action)
		{
			if(!Manager)
				return;
			try
			{
				auto Session = FindTrackedSession(Manager, CurrentSessionId).value_or(Manager.GetCurrentSession());
				if(Session)
					Action(Session);
			}
			catch(...)
			{
			}
		}

		template<typename TAction>
		static void WithSpotifySession(WmControl::GlobalSystemMediaTransportControlsSessionManager &Manager, const std::string &CurrentSessionId, TAction &&Action)
		{
			if(!Manager)
				return;
			try
			{
				auto Spotify = FindSpotifySession(Manager);
				auto Session = Spotify.has_value() ? Spotify.value() : FindTrackedSession(Manager, CurrentSessionId).value_or(Manager.GetCurrentSession());
				if(Session)
					Action(Session);
			}
			catch(...)
			{
			}
		}

		bool PollSessions(WmControl::GlobalSystemMediaTransportControlsSessionManager &Manager, std::string &CurrentSessionId, SNowPlayingSnapshot &Out)
		{
			Out = SNowPlayingSnapshot();
			if(!Manager)
				return false;

			std::string SystemCurrentSessionId;
			try
			{
				SystemCurrentSessionId = SessionId(Manager.GetCurrentSession());
			}
			catch(...)
			{
			}

			int BestScore = -1;
			try
			{
				auto Sessions = Manager.GetSessions();
				const uint32_t Count = Sessions.Size();
				for(uint32_t i = 0; i < Count; ++i)
				{
					auto Session = Sessions.GetAt(i);
					SNowPlayingSnapshot Candidate;
					if(!QuerySession(Session, Candidate))
						continue;

					const int Score = SessionScore(Candidate, CurrentSessionId, SystemCurrentSessionId);
					if(Score > BestScore)
					{
						BestScore = Score;
						Out = std::move(Candidate);
					}
				}
			}
			catch(...)
			{
				return false;
			}

			if(BestScore < 0)
			{
				CurrentSessionId.clear();
				return false;
			}

			CurrentSessionId = Out.m_ServiceId;
			return true;
		}

		void StoreSnapshot(const SNowPlayingSnapshot &Snapshot, bool HasSnapshot)
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			m_HasSnapshot = HasSnapshot;
			m_LatestSnapshot = HasSnapshot ? Snapshot : SNowPlayingSnapshot();
		}

		void WorkerMain()
		{
			try
			{
				winrt::init_apartment(winrt::apartment_type::multi_threaded);
			}
			catch(...)
			{
				StoreSnapshot(SNowPlayingSnapshot(), false);
				return;
			}

			WmControl::GlobalSystemMediaTransportControlsSessionManager Manager = RequestManager();
			std::string CurrentSessionId;
			SNowPlayingSnapshot LastSnapshot;
			std::string OrderedShuffleSessionId;

			while(true)
			{
				bool PollRequested = false;
				bool RequestPrev = false;
				bool RequestPlayPause = false;
				bool RequestNext = false;
				int64_t SeekTargetMs = -1;
				std::string PlayUriRequest;
				int64_t PlayUriPositionMs = 0;
				{
					std::unique_lock<std::mutex> Lock(m_Mutex);
					m_Cv.wait_for(Lock, std::chrono::milliseconds(100), [this]() {
						return m_Shutdown || m_PollRequested || m_RequestPrev || m_RequestPlayPause || m_RequestNext || m_SeekTargetMs >= 0 || !m_PlayUriRequest.empty();
					});
					if(m_Shutdown)
						break;

					PollRequested = m_PollRequested;
					RequestPrev = m_RequestPrev;
					RequestPlayPause = m_RequestPlayPause;
					RequestNext = m_RequestNext;
					m_PollRequested = false;
					m_RequestPrev = false;
					m_RequestPlayPause = false;
					m_RequestNext = false;
					SeekTargetMs = m_SeekTargetMs;
					m_SeekTargetMs = -1;
					PlayUriRequest.swap(m_PlayUriRequest);
					PlayUriPositionMs = m_PlayUriPositionMs;
					m_PlayUriPositionMs = 0;
				}

				if(!Manager)
					Manager = RequestManager();

				if(!PlayUriRequest.empty())
				{
					CForegroundGuard Guard;
					Guard.SetAbortFlag(&m_ShutdownFlag); // 667client
					Manager = RequestManager();
					bool Paused = false;
					for(int Attempt = 0; Attempt < 3 && !Paused; ++Attempt)
					{
						WithSpotifySession(Manager, CurrentSessionId, [&](auto &&Session) {
							try
							{
								Session.TryPauseAsync().get();
								Paused = true;
							}
							catch(...)
							{
							}
						});
						if(!Paused)
							Manager = RequestManager();
						Guard.Hold(200);
					}
					Guard.Hold(350);
					if(!CForegroundGuard::OpenLinkInBackground(PlayUriRequest.c_str()))
						Guard.HoldUntilSpotifyWindow(15000);
					Guard.Hold(700);
					Manager = RequestManager();
					WithSpotifySession(Manager, CurrentSessionId, [](auto &&Session) {
						try
						{
							Session.TryPlayAsync().get();
						}
						catch(...)
						{
						}
					});
					Guard.Hold(500);
					if(PlayUriPositionMs > 0)
					{
						WithSpotifySession(Manager, CurrentSessionId, [&](auto &&Session) {
							try
							{
								Session.TryChangePlaybackPositionAsync(PlayUriPositionMs * 10000).get();
							}
							catch(...)
							{
							}
						});
					}
					Guard.Hold(800);
					PollRequested = true;
				}

				if(Manager && SeekTargetMs >= 0)
					WithSession(Manager, CurrentSessionId, [&](auto &&Session) {
						Session.TryChangePlaybackPositionAsync(SeekTargetMs * 10000).get();
					});

				if(Manager && RequestPrev)
					WithSession(Manager, CurrentSessionId, [&](auto &&Session) {
						const std::string SessionIdValue = SessionId(Session);
						if(ShouldForceOrderedNavigation(LastSnapshot) && OrderedShuffleSessionId != SessionIdValue)
						{
							DisableShuffleForOrderedNavigation(Session, LastSnapshot);
							OrderedShuffleSessionId = SessionIdValue;
						}
						Session.TrySkipPreviousAsync().get();
					});
				if(Manager && RequestPlayPause)
					WithSession(Manager, CurrentSessionId, [](auto &&Session) { Session.TryTogglePlayPauseAsync().get(); });
				if(Manager && RequestNext)
					WithSession(Manager, CurrentSessionId, [&](auto &&Session) {
						const std::string SessionIdValue = SessionId(Session);
						if(ShouldForceOrderedNavigation(LastSnapshot) && OrderedShuffleSessionId != SessionIdValue)
						{
							DisableShuffleForOrderedNavigation(Session, LastSnapshot);
							OrderedShuffleSessionId = SessionIdValue;
						}
						Session.TrySkipNextAsync().get();
					});

				if(PollRequested || RequestPrev || RequestPlayPause || RequestNext)
				{
					SNowPlayingSnapshot Snapshot;
					const bool HasSnapshot = PollSessions(Manager, CurrentSessionId, Snapshot);
					LastSnapshot = HasSnapshot ? Snapshot : SNowPlayingSnapshot();
					if(!HasSnapshot || !ShouldForceOrderedNavigation(LastSnapshot))
						OrderedShuffleSessionId.clear();
					StoreSnapshot(Snapshot, HasSnapshot);
				}
			}

			winrt::uninit_apartment();
		}

		void QueueAction(bool &Flag)
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				Flag = true;
				m_PollRequested = true;
			}
			m_Cv.notify_one();
		}

	public:
		CWindowsNowPlayingProvider()
		{
			m_WorkerThread = std::thread([this]() { WorkerMain(); });
		}

		~CWindowsNowPlayingProvider() override
		{
			m_ShutdownFlag = true; // 667client
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_Shutdown = true;
			}
			m_Cv.notify_one();
			if(m_WorkerThread.joinable())
				m_WorkerThread.join();
		}

		bool Poll(SNowPlayingSnapshot &Out) override
		{
			try
			{
				{
					std::lock_guard<std::mutex> Lock(m_Mutex);
					Out = m_HasSnapshot ? m_LatestSnapshot : SNowPlayingSnapshot();
					m_PollRequested = true;
				}
				m_Cv.notify_one();
				return Out.m_Valid;
			}
			catch(...)
			{
				Out = SNowPlayingSnapshot();
				return false;
			}
		}

		void Previous() override
		{
			QueueAction(m_RequestPrev);
		}

		void PlayPause() override
		{
			QueueAction(m_RequestPlayPause);
		}

		void Next() override
		{
			QueueAction(m_RequestNext);
		}

		void PlayUri(const std::string &Uri, int64_t PositionMs) override
		{
			if(!IsSpotifyTrackUri(Uri.c_str()))
				return;
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_PlayUriRequest = Uri;
				m_PlayUriPositionMs = std::max<int64_t>(0, PositionMs);
				m_PollRequested = true;
			}
			m_Cv.notify_one();
		}

		void SeekTo(int64_t PositionMs, int64_t CurrentPositionMs) override
		{
			(void)CurrentPositionMs;
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_SeekTargetMs = std::max<int64_t>(0, PositionMs);
				m_PollRequested = true;
			}
			m_Cv.notify_one();
		}
	};
#endif

#if defined(CONF_PLATFORM_MACOS)
	static std::string MacExecutableDir()
	{
		char aPath[4096];
		uint32_t Size = sizeof(aPath);
		if(_NSGetExecutablePath(aPath, &Size) != 0)
			return {};
		char aResolved[PATH_MAX];
		if(!realpath(aPath, aResolved))
			return {};
		const std::string Path = aResolved;
		const size_t Slash = Path.rfind('/');
		return Slash == std::string::npos ? std::string() : Path.substr(0, Slash);
	}

	static bool MacPathExists(const std::string &Path)
	{
		struct stat Stat;
		return !Path.empty() && stat(Path.c_str(), &Stat) == 0;
	}

	static pid_t MacSpawn(const std::vector<std::string> &vArgs, int *pStdoutFd)
	{
		int aPipe[2] = {-1, -1};
		if(pStdoutFd && pipe(aPipe) != 0)
			return -1;

		posix_spawnattr_t Attr;
		posix_spawnattr_init(&Attr);
		posix_spawnattr_setflags(&Attr, POSIX_SPAWN_CLOEXEC_DEFAULT);

		posix_spawn_file_actions_t Actions;
		posix_spawn_file_actions_init(&Actions);
		posix_spawn_file_actions_addopen(&Actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
		posix_spawn_file_actions_addopen(&Actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
		if(pStdoutFd)
			posix_spawn_file_actions_adddup2(&Actions, aPipe[1], STDOUT_FILENO);
		else
			posix_spawn_file_actions_addopen(&Actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);

		std::vector<char *> vpArgv;
		for(const std::string &Arg : vArgs)
			vpArgv.push_back(const_cast<char *>(Arg.c_str()));
		vpArgv.push_back(nullptr);

		pid_t Pid = -1;
		const int Result = posix_spawn(&Pid, vpArgv[0], &Actions, &Attr, vpArgv.data(), environ);
		posix_spawn_file_actions_destroy(&Actions);
		posix_spawnattr_destroy(&Attr);

		if(pStdoutFd)
		{
			close(aPipe[1]);
			if(Result != 0)
			{
				close(aPipe[0]);
				return -1;
			}
			*pStdoutFd = aPipe[0];
		}
		return Result == 0 ? Pid : -1;
	}

	static int64_t MacEpochMicros()
	{
		return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	}

	static std::string MacRunAppleScript(const char *pScript)
	{
		int Fd = -1;
		const pid_t Pid = MacSpawn({"/usr/bin/osascript", "-e", pScript}, &Fd);
		if(Pid <= 0)
			return {};
		std::string Output;
		char aChunk[4096];
		ssize_t Read;
		while((Read = read(Fd, aChunk, sizeof(aChunk))) > 0)
			Output.append(aChunk, (size_t)Read);
		close(Fd);
		waitpid(Pid, nullptr, 0);
		while(!Output.empty() && (Output.back() == '\n' || Output.back() == '\r'))
			Output.pop_back();
		return Output;
	}

	static bool MacLooksLikeSpotifyService(const std::string &ServiceId)
	{
		return ServiceId.find("spotify") != std::string::npos;
	}

	static bool MacIsMusicAppService(const std::string &ServiceId)
	{
		return MacLooksLikeSpotifyService(ServiceId) || ServiceId == "com.apple.Music";
	}

	// whether Spotify or Music runs, read from the process list so osascript only starts when one does
	static bool MacMusicAppRunning()
	{
		std::vector<pid_t> vPids(4096);
		const int Bytes = proc_listallpids(vPids.data(), (int)(vPids.size() * sizeof(pid_t)));
		if(Bytes <= 0)
			return false;
		const int Count = std::min<int>((int)vPids.size(), Bytes / (int)sizeof(pid_t));
		char aName[2 * MAXCOMLEN + 1];
		for(int i = 0; i < Count; i++)
		{
			if(vPids[i] <= 0 || proc_name(vPids[i], aName, sizeof(aName)) <= 0)
				continue;
			if(str_comp(aName, "Spotify") == 0 || str_comp(aName, "Music") == 0)
				return true;
		}
		return false;
	}

	static std::string MacFetchSpotifyTrackInfo()
	{
		static const char *s_pScript =
			"if application \"Spotify\" is not running then return \"\"\n"
			"tell application \"Spotify\"\n"
			"if (player state as string) is \"stopped\" then return \"\"\n"
			"try\n"
			"return (name of current track) & tab & (artwork url of current track as text) & tab & (id of current track as text)\n"
			"on error\n"
			"return \"\"\n"
			"end try\n"
			"end tell";
		return MacRunAppleScript(s_pScript);
	}

	static double JsonNumber(const json_value *pValue)
	{
		if(pValue->type == json_integer)
			return (double)pValue->u.integer;
		if(pValue->type == json_double)
			return pValue->u.dbl;
		return 0.0;
	}

	class CMacNowPlayingProvider final : public IMusicPlaybackProvider
	{
		enum
		{
			COMMAND_PREVIOUS = 5,
			COMMAND_PLAY_PAUSE = 2,
			COMMAND_NEXT = 4,
		};

		struct SState
		{
			std::string m_Bundle;
			std::string m_Title;
			std::string m_Artist;
			std::string m_Album;
			std::string m_ArtBase64;
			double m_DurationUs = 0.0;
			double m_ElapsedUs = 0.0;
			double m_TimestampUs = 0.0;
			double m_Rate = 1.0;
			bool m_Playing = false;
		};

		std::thread m_Thread;
		std::mutex m_Mutex;
		bool m_Shutdown = false;
		std::vector<int> m_vPendingCommands;
		std::vector<pid_t> m_vCommandPids;
		pid_t m_StreamPid = -1;

		std::string m_Framework;
		std::string m_Script;

		SNowPlayingSnapshot m_Latest;
		bool m_HasLatest = false;
		double m_ElapsedUs = 0.0;
		double m_TimestampUs = 0.0;
		double m_Rate = 1.0;
		uint32_t m_ArtHash = 0;
		std::vector<unsigned char> m_vArtBytes;
		std::string m_AppleScriptService;
		// the system now playing app is paused (a series in the browser) while Spotify or Music plays:
		// show that app instead and send the buttons to it
		bool m_MusicAppOverride = false;
		int64_t m_NextMusicAppCheck = 0;
		bool m_LastPublishedPlaying = false;
		double m_LastPublishedTimestampUs = 0.0;
		double m_ResumeTimestampUs = 0.0;

		std::string m_SpotifyArtTrack;
		std::string m_SpotifyArtUrl;
		std::string m_SpotifyTrackUri;
		int m_SpotifyArtAttempts = 0;
		int64_t m_NextSpotifyArtAttempt = 0;
		std::vector<std::string> m_vPendingScripts;

		bool ShutdownRequested()
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			return m_Shutdown;
		}

		void ReapCommands()
		{
			for(auto It = m_vCommandPids.begin(); It != m_vCommandPids.end();)
			{
				int Status = 0;
				if(waitpid(*It, &Status, WNOHANG) != 0)
					It = m_vCommandPids.erase(It);
				else
					++It;
			}
		}

		std::vector<int> TakeCommands()
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			std::vector<int> vCommands;
			vCommands.swap(m_vPendingCommands);
			return vCommands;
		}

		bool ResolveSpotifyTrackInfo(const SState &State)
		{
			if(State.m_Title.empty() || !MacLooksLikeSpotifyService(State.m_Bundle))
				return false;

			const std::string Track = State.m_Title + "|" + State.m_Artist;
			if(Track != m_SpotifyArtTrack)
			{
				m_SpotifyArtTrack = Track;
				m_SpotifyArtUrl.clear();
				m_SpotifyTrackUri.clear();
				m_SpotifyArtAttempts = 0;
				m_NextSpotifyArtAttempt = 0;
			}
			const int64_t Now = time_get();
			const bool NeedArt = m_vArtBytes.empty() && m_SpotifyArtUrl.empty();
			if((!NeedArt && !m_SpotifyTrackUri.empty()) || m_SpotifyArtAttempts >= 5 || Now < m_NextSpotifyArtAttempt)
				return false;
			++m_SpotifyArtAttempts;
			m_NextSpotifyArtAttempt = Now + time_freq() * 2;

			const std::string Output = MacFetchSpotifyTrackInfo();
			const size_t Tab = Output.find('\t');
			if(Tab == std::string::npos)
				return false;
			if(Output.compare(0, Tab, State.m_Title) != 0)
				return false;
			const size_t IdTab = Output.find('\t', Tab + 1);
			std::string Url = Output.substr(Tab + 1, IdTab == std::string::npos ? std::string::npos : IdTab - Tab - 1);
			const std::string Uri = IdTab == std::string::npos ? std::string() : Output.substr(IdTab + 1);
			bool Resolved = false;
			if(IsSpotifyTrackUri(Uri.c_str()) && Uri != m_SpotifyTrackUri)
			{
				m_SpotifyTrackUri = Uri;
				Resolved = true;
			}
			if(m_SpotifyArtUrl.empty() && (IsUrlScheme(Url, "https://") || IsUrlScheme(Url, "http://")))
			{
				m_SpotifyArtUrl = std::move(Url);
				Resolved = true;
			}
			return Resolved;
		}

		std::vector<std::string> TakeScripts()
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			std::vector<std::string> vScripts;
			vScripts.swap(m_vPendingScripts);
			return vScripts;
		}

		void QueueScript(std::string Script)
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			m_vPendingScripts.push_back(std::move(Script));
		}

		void PublishAdapterState(const SState &State)
		{
			if(State.m_Playing || MacIsMusicAppService(State.m_Bundle))
				m_MusicAppOverride = false;
			else if(m_MusicAppOverride)
				return;
			SNowPlayingSnapshot Snapshot;
			Snapshot.m_Valid = !State.m_Title.empty();
			Snapshot.m_ServiceId = State.m_Bundle;
			Snapshot.m_Title = State.m_Title;
			Snapshot.m_Artist = State.m_Artist;
			Snapshot.m_Album = State.m_Album;
			Snapshot.m_DurationMs = (int64_t)(State.m_DurationUs / 1000.0);
			Snapshot.m_PlaybackState = State.m_Playing ? EMusicPlaybackState::PLAYING : (Snapshot.m_Valid ? EMusicPlaybackState::PAUSED : EMusicPlaybackState::STOPPED);
			Snapshot.m_CanPrev = Snapshot.m_Valid;
			Snapshot.m_CanPlayPause = Snapshot.m_Valid;
			Snapshot.m_CanNext = Snapshot.m_Valid;

			const uint32_t ArtHash = HashBytes(State.m_ArtBase64);
			if(ArtHash != m_ArtHash)
			{
				m_ArtHash = ArtHash;
				m_vArtBytes.clear();
				if(!State.m_ArtBase64.empty())
				{
					m_vArtBytes.resize(State.m_ArtBase64.size() * 3 / 4 + 4);
					const int Length = str_base64_decode(m_vArtBytes.data(), (int)m_vArtBytes.size(), State.m_ArtBase64.c_str());
					if(Length > 0)
						m_vArtBytes.resize(Length);
					else
						m_vArtBytes.clear();
				}
			}
			if(!m_vArtBytes.empty())
			{
				Snapshot.m_Art.m_Type = SMusicArt::EType::BYTES;
				Snapshot.m_Art.m_vBytes = m_vArtBytes;
				Snapshot.m_Art.m_Key = Snapshot.m_ServiceId + "|" + Snapshot.m_Title + "|" + Snapshot.m_Artist + "|" + std::to_string(m_vArtBytes.size());
			}
			ResolveSpotifyTrackInfo(State);
			if(!m_SpotifyTrackUri.empty() && m_SpotifyArtTrack == State.m_Title + "|" + State.m_Artist)
				Snapshot.m_TrackUri = m_SpotifyTrackUri;
			if(m_vArtBytes.empty())
			{
				if(!m_SpotifyArtUrl.empty() && m_SpotifyArtTrack == State.m_Title + "|" + State.m_Artist)
				{
					Snapshot.m_Art.m_Type = SMusicArt::EType::URL;
					Snapshot.m_Art.m_Url = m_SpotifyArtUrl;
					Snapshot.m_Art.m_Key = m_SpotifyArtUrl;
				}
				else
				{
					Snapshot.m_Art.m_Key = Snapshot.m_ServiceId + "|" + Snapshot.m_Title + "|" + Snapshot.m_Artist;
				}
			}

			if(!State.m_Playing || State.m_TimestampUs != m_LastPublishedTimestampUs)
				m_ResumeTimestampUs = 0.0;
			if(State.m_Playing && !m_LastPublishedPlaying && State.m_TimestampUs == m_LastPublishedTimestampUs)
				m_ResumeTimestampUs = (double)MacEpochMicros();
			m_LastPublishedPlaying = State.m_Playing;
			m_LastPublishedTimestampUs = State.m_TimestampUs;
			double TimestampUs = State.m_TimestampUs > 0.0 ? State.m_TimestampUs : (double)MacEpochMicros();
			if(m_ResumeTimestampUs > 0.0)
				TimestampUs = m_ResumeTimestampUs;

			std::lock_guard<std::mutex> Lock(m_Mutex);
			m_Latest = std::move(Snapshot);
			m_HasLatest = true;
			m_ElapsedUs = State.m_ElapsedUs;
			m_TimestampUs = TimestampUs;
			m_Rate = State.m_Rate;
		}

		static void ApplyPayload(SState &State, const json_value *pPayload, bool Diff)
		{
			if(!Diff)
				State = SState();
			if(pPayload->type != json_object)
				return;

			for(unsigned i = 0; i < pPayload->u.object.length; i++)
			{
				const char *pName = pPayload->u.object.values[i].name;
				const json_value *pValue = pPayload->u.object.values[i].value;
				const bool IsNull = pValue->type == json_null;
				const char *pString = pValue->type == json_string ? pValue->u.string.ptr : "";

				if(str_comp(pName, "bundleIdentifier") == 0)
					State.m_Bundle = IsNull ? "" : pString;
				else if(str_comp(pName, "title") == 0)
					State.m_Title = IsNull ? "" : pString;
				else if(str_comp(pName, "artist") == 0)
					State.m_Artist = IsNull ? "" : pString;
				else if(str_comp(pName, "album") == 0)
					State.m_Album = IsNull ? "" : pString;
				else if(str_comp(pName, "artworkData") == 0)
					State.m_ArtBase64 = IsNull ? "" : pString;
				else if(str_comp(pName, "durationMicros") == 0)
					State.m_DurationUs = JsonNumber(pValue);
				else if(str_comp(pName, "elapsedTimeMicros") == 0)
					State.m_ElapsedUs = JsonNumber(pValue);
				else if(str_comp(pName, "timestampEpochMicros") == 0)
					State.m_TimestampUs = JsonNumber(pValue);
				else if(str_comp(pName, "playbackRate") == 0)
					State.m_Rate = IsNull ? 1.0 : JsonNumber(pValue);
				else if(str_comp(pName, "playing") == 0)
					State.m_Playing = pValue->type == json_boolean && pValue->u.boolean;
			}
		}

		void SendAdapterCommand(int Command)
		{
			const pid_t Pid = MacSpawn({"/usr/bin/perl", m_Script, m_Framework, "send", std::to_string(Command)}, nullptr);
			if(Pid > 0)
				m_vCommandPids.push_back(Pid);
		}

		bool RunAdapter()
		{
			int Failures = 0;
			while(!ShutdownRequested() && Failures < 3)
			{
				int Fd = -1;
				const pid_t Pid = MacSpawn({"/usr/bin/perl", m_Script, m_Framework, "stream", "--micros", "--debounce=100"}, &Fd);
				if(Pid <= 0)
					return false;
				{
					std::lock_guard<std::mutex> Lock(m_Mutex);
					m_StreamPid = Pid;
				}

				SState State;
				bool GotData = false;
				std::string Buffer;
				char aChunk[65536];
				while(!ShutdownRequested())
				{
					for(int Command : TakeCommands())
					{
						if(m_MusicAppOverride)
						{
							SendAppleScriptCommand(Command);
							m_NextMusicAppCheck = 0;
						}
						else
							SendAdapterCommand(Command);
					}
					for(const std::string &Script : TakeScripts())
						MacRunAppleScript(Script.c_str());
					ReapCommands();
					UpdateMusicAppOverride(State);

					struct pollfd PollFd = {Fd, POLLIN, 0};
					const int Ready = poll(&PollFd, 1, 200);
					if(Ready < 0 && errno != EINTR)
						break;
					if(Ready <= 0)
					{
						if(GotData && !m_MusicAppOverride && ResolveSpotifyTrackInfo(State))
							PublishAdapterState(State);
						continue;
					}

					const ssize_t Read = read(Fd, aChunk, sizeof(aChunk));
					if(Read <= 0)
						break;
					Buffer.append(aChunk, (size_t)Read);

					size_t LineEnd;
					while((LineEnd = Buffer.find('\n')) != std::string::npos)
					{
						json_value *pRoot = JsonParse(Buffer.data(), LineEnd);
						Buffer.erase(0, LineEnd + 1);
						if(!pRoot)
							continue;
						const json_value *pDiff = json_object_get(pRoot, "diff");
						const json_value *pPayload = json_object_get(pRoot, "payload");
						if(pPayload->type == json_object)
						{
							ApplyPayload(State, pPayload, pDiff->type == json_boolean && pDiff->u.boolean);
							PublishAdapterState(State);
							GotData = true;
						}
						json_value_free(pRoot);
					}
				}

				close(Fd);
				kill(Pid, SIGTERM);
				waitpid(Pid, nullptr, 0);
				{
					std::lock_guard<std::mutex> Lock(m_Mutex);
					m_StreamPid = -1;
				}
				Failures = GotData ? 0 : Failures + 1;
				if(!ShutdownRequested())
					std::this_thread::sleep_for(std::chrono::seconds(1));
			}
			return ShutdownRequested();
		}

		static std::string RunAppleScript(const char *pScript)
		{
			return MacRunAppleScript(pScript);
		}

		static double ParseLocaleNumber(std::string Value)
		{
			std::replace(Value.begin(), Value.end(), ',', '.');
			return std::strtod(Value.c_str(), nullptr);
		}

		void SendAppleScriptCommand(int Command)
		{
			const char *pApp = m_AppleScriptService == "music" ? "Music" : "Spotify";
			const char *pVerb = Command == COMMAND_NEXT ? "next track" : (Command == COMMAND_PREVIOUS ? "previous track" : "playpause");
			char aScript[128];
			str_format(aScript, sizeof(aScript), "tell application \"%s\" to %s", pApp, pVerb);
			RunAppleScript(aScript);
		}

		// Spotify, else Music, when it has a track (playing or paused); false when neither runs or both are stopped
		bool QueryMusicApp(SNowPlayingSnapshot &Snapshot, double &PositionUs)
		{
			static const char *s_pNowPlayingScript =
				"set out to \"\"\n"
				"if application \"Spotify\" is running then\n"
				"tell application \"Spotify\"\n"
				"set ps to player state as string\n"
				"if ps is not \"stopped\" then\n"
				"set artUrl to \"\"\n"
				"try\n"
				"set artUrl to artwork url of current track as text\n"
				"end try\n"
				"set out to \"spotify\" & tab & ps & tab & (name of current track) & tab & (artist of current track) & tab & (album of current track) & tab & ((duration of current track) as string) & tab & ((player position) as string) & tab & artUrl & tab & (id of current track as text)\n"
				"end if\n"
				"end tell\n"
				"end if\n"
				"if out is \"\" and application \"Music\" is running then\n"
				"tell application \"Music\"\n"
				"set ps to player state as string\n"
				"if ps is not \"stopped\" then set out to \"music\" & tab & ps & tab & (name of current track) & tab & (artist of current track) & tab & (album of current track) & tab & (((duration of current track) * 1000) as integer as string) & tab & ((player position) as string) & tab & \"\"\n"
				"end tell\n"
				"end if\n"
				"return out";

			Snapshot = SNowPlayingSnapshot();
			PositionUs = 0.0;
			const std::string Output = RunAppleScript(s_pNowPlayingScript);
			std::vector<std::string> vFields;
			size_t Start = 0;
			while(true)
			{
				const size_t Tab = Output.find('\t', Start);
				vFields.push_back(Output.substr(Start, Tab == std::string::npos ? std::string::npos : Tab - Start));
				if(Tab == std::string::npos)
					break;
				Start = Tab + 1;
			}
			if(vFields.size() < 8 || vFields[2].empty())
				return false;

			m_AppleScriptService = vFields[0];
			Snapshot.m_Valid = true;
			Snapshot.m_ServiceId = vFields[0] == "music" ? "com.apple.Music" : "com.spotify.client";
			Snapshot.m_PlaybackState = vFields[1] == "playing" ? EMusicPlaybackState::PLAYING : EMusicPlaybackState::PAUSED;
			Snapshot.m_Title = vFields[2];
			Snapshot.m_Artist = vFields[3];
			Snapshot.m_Album = vFields[4];
			Snapshot.m_DurationMs = (int64_t)ParseLocaleNumber(vFields[5]);
			PositionUs = ParseLocaleNumber(vFields[6]) * 1000000.0;
			Snapshot.m_CanPrev = true;
			Snapshot.m_CanPlayPause = true;
			Snapshot.m_CanNext = true;
			if(vFields.size() >= 9 && IsSpotifyTrackUri(vFields[8].c_str()))
				Snapshot.m_TrackUri = vFields[8];
			if(IsUrlScheme(vFields[7], "https://") || IsUrlScheme(vFields[7], "http://"))
			{
				Snapshot.m_Art.m_Type = SMusicArt::EType::URL;
				Snapshot.m_Art.m_Url = vFields[7];
				Snapshot.m_Art.m_Key = vFields[7];
			}
			else
			{
				Snapshot.m_Art.m_Key = Snapshot.m_ServiceId + "|" + Snapshot.m_Title + "|" + Snapshot.m_Artist;
			}
			return true;
		}

		void PublishMusicAppSnapshot(SNowPlayingSnapshot &&Snapshot, double PositionUs)
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			m_ElapsedUs = PositionUs;
			m_TimestampUs = (double)MacEpochMicros();
			m_Rate = 1.0;
			m_Latest = std::move(Snapshot);
			m_HasLatest = true;
		}

		void UpdateMusicAppOverride(const SState &State)
		{
			if(State.m_Playing || MacIsMusicAppService(State.m_Bundle))
				return; // PublishAdapterState already dropped the override
			const int64_t Now = time_get();
			if(Now < m_NextMusicAppCheck)
				return;
			m_NextMusicAppCheck = Now + time_freq() * (m_MusicAppOverride ? 1 : 3);

			SNowPlayingSnapshot Snapshot;
			double PositionUs = 0.0;
			const bool Found = MacMusicAppRunning() && QueryMusicApp(Snapshot, PositionUs);
			// take over only once the music app plays; after that keep it (also paused) until the system app plays again
			if(!Found || (!m_MusicAppOverride && Snapshot.m_PlaybackState != EMusicPlaybackState::PLAYING))
			{
				if(m_MusicAppOverride)
				{
					m_MusicAppOverride = false;
					PublishAdapterState(State);
				}
				return;
			}
			m_MusicAppOverride = true;
			PublishMusicAppSnapshot(std::move(Snapshot), PositionUs);
		}

		void RunAppleScriptFallback()
		{
			while(!ShutdownRequested())
			{
				for(int Command : TakeCommands())
					SendAppleScriptCommand(Command);
				for(const std::string &Script : TakeScripts())
					RunAppleScript(Script.c_str());

				SNowPlayingSnapshot Snapshot;
				double PositionUs = 0.0;
				QueryMusicApp(Snapshot, PositionUs);
				PublishMusicAppSnapshot(std::move(Snapshot), PositionUs);

				for(int i = 0; i < 10 && !ShutdownRequested(); i++)
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(100));
					std::lock_guard<std::mutex> Lock(m_Mutex);
					if(!m_vPendingCommands.empty())
						break;
				}
			}
		}

		void Run()
		{
			if(MacPathExists(m_Framework) && MacPathExists(m_Script) && RunAdapter())
				return;
			RunAppleScriptFallback();
		}

		void QueueCommand(int Command)
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			m_vPendingCommands.push_back(Command);
		}

	public:
		CMacNowPlayingProvider()
		{
			const std::string ExeDir = MacExecutableDir();
			for(const std::string &Candidate : {ExeDir + "/MediaRemoteAdapter.framework", ExeDir + "/../Frameworks/MediaRemoteAdapter.framework"})
			{
				if(MacPathExists(Candidate + "/Resources/mediaremote-adapter.pl"))
				{
					m_Framework = Candidate;
					m_Script = Candidate + "/Resources/mediaremote-adapter.pl";
					break;
				}
			}
			m_Thread = std::thread([this]() { Run(); });
		}

		~CMacNowPlayingProvider() override
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_Shutdown = true;
				if(m_StreamPid > 0)
					kill(m_StreamPid, SIGTERM);
			}
			if(m_Thread.joinable())
				m_Thread.join();
			for(pid_t Pid : m_vCommandPids)
				waitpid(Pid, nullptr, 0);
		}

		bool Poll(SNowPlayingSnapshot &Out) override
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			if(!m_HasLatest || !m_Latest.m_Valid)
			{
				Out = SNowPlayingSnapshot();
				return false;
			}
			Out = m_Latest;
			double PositionUs = m_ElapsedUs;
			if(Out.m_PlaybackState == EMusicPlaybackState::PLAYING)
				PositionUs += ((double)MacEpochMicros() - m_TimestampUs) * m_Rate;
			Out.m_PositionMs = std::clamp<int64_t>((int64_t)(PositionUs / 1000.0), 0, Out.m_DurationMs > 0 ? Out.m_DurationMs : INT64_MAX);
			return true;
		}

		void Previous() override { QueueCommand(COMMAND_PREVIOUS); }
		void PlayPause() override { QueueCommand(COMMAND_PLAY_PAUSE); }
		void Next() override { QueueCommand(COMMAND_NEXT); }

		void PlayUri(const std::string &Uri, int64_t PositionMs) override
		{
			if(!IsSpotifyTrackUri(Uri.c_str()))
				return;
			char aScript[384];
			str_format(aScript, sizeof(aScript),
				"if application \"Spotify\" is running then\n"
				"tell application \"Spotify\"\n"
				"play track \"%s\"\n"
				"delay 0.4\n"
				"set player position to (%lld / 1000)\n"
				"end tell\n"
				"end if",
				Uri.c_str(), (long long)std::max<int64_t>(0, PositionMs + 400));
			QueueScript(aScript);
		}

		void SeekTo(int64_t PositionMs, int64_t CurrentPositionMs) override
		{
			(void)CurrentPositionMs;
			char aScript[128];
			str_format(aScript, sizeof(aScript), "tell application \"Spotify\" to set player position to (%lld / 1000)", (long long)std::max<int64_t>(0, PositionMs));
			QueueScript(aScript);
		}
	};
#endif

	class CNullNowPlayingProvider final : public IMusicPlaybackProvider
	{
	public:
		bool Poll(SNowPlayingSnapshot &Out) override
		{
			Out = SNowPlayingSnapshot();
			return false;
		}

		void Previous() override {}
		void PlayPause() override {}
		void Next() override {}
	};

#if defined(CONF_PLATFORM_LINUX) && SC_MUSICPLAYER_HAS_DBUS
	// Runs a provider whose calls block (Linux DBus round trips) on its own thread. The game thread
	// only copies the latest snapshot; commands are queued and run before the next poll.
	class CThreadedNowPlayingProvider final : public IMusicPlaybackProvider
	{
	public:
		explicit CThreadedNowPlayingProvider(std::unique_ptr<IMusicPlaybackProvider> pInner) :
			m_pInner(std::move(pInner))
		{
			m_Thread = std::thread([this]() { Run(); });
		}

		~CThreadedNowPlayingProvider() override
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_Shutdown = true;
			}
			m_Cv.notify_one();
			if(m_Thread.joinable())
				m_Thread.join();
		}

		bool Poll(SNowPlayingSnapshot &Out) override
		{
			std::lock_guard<std::mutex> Lock(m_Mutex);
			if(!m_LatestValid)
			{
				Out = SNowPlayingSnapshot();
				return false;
			}
			Out = m_Latest;
			// The worker read the position when it polled; move a playing track forward to now
			if(Out.m_PlaybackState == EMusicPlaybackState::PLAYING)
			{
				Out.m_PositionMs += std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - m_LatestTime).count();
				if(Out.m_DurationMs > 0)
					Out.m_PositionMs = std::min(Out.m_PositionMs, Out.m_DurationMs);
			}
			return true;
		}

		void Previous() override { Queue([](IMusicPlaybackProvider &Provider) { Provider.Previous(); }); }
		void PlayPause() override { Queue([](IMusicPlaybackProvider &Provider) { Provider.PlayPause(); }); }
		void Next() override { Queue([](IMusicPlaybackProvider &Provider) { Provider.Next(); }); }
		void PlayUri(const std::string &Uri, int64_t PositionMs) override
		{
			Queue([Uri, PositionMs](IMusicPlaybackProvider &Provider) { Provider.PlayUri(Uri, PositionMs); });
		}
		void SeekTo(int64_t PositionMs, int64_t CurrentPositionMs) override
		{
			Queue([PositionMs, CurrentPositionMs](IMusicPlaybackProvider &Provider) { Provider.SeekTo(PositionMs, CurrentPositionMs); });
		}

	private:
		using FCommand = std::function<void(IMusicPlaybackProvider &)>;
		static constexpr int POLL_INTERVAL_MS = 125;

		void Queue(FCommand Command)
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				if(m_Shutdown)
					return;
				m_vCommands.push_back(std::move(Command));
			}
			m_Cv.notify_one();
		}

		void Run()
		{
			while(true)
			{
				std::vector<FCommand> vCommands;
				{
					std::unique_lock<std::mutex> Lock(m_Mutex);
					m_Cv.wait_for(Lock, std::chrono::milliseconds(POLL_INTERVAL_MS), [this]() { return m_Shutdown || !m_vCommands.empty(); });
					if(m_Shutdown)
						return;
					vCommands.swap(m_vCommands);
				}
				for(FCommand &Command : vCommands)
					Command(*m_pInner);

				SNowPlayingSnapshot Snapshot;
				const bool Valid = m_pInner->Poll(Snapshot);
				const auto PolledAt = std::chrono::steady_clock::now();
				std::lock_guard<std::mutex> Lock(m_Mutex);
				m_Latest = std::move(Snapshot);
				m_LatestValid = Valid;
				m_LatestTime = PolledAt;
			}
		}

		std::unique_ptr<IMusicPlaybackProvider> m_pInner;
		std::thread m_Thread;
		std::mutex m_Mutex;
		std::condition_variable m_Cv;
		bool m_Shutdown = false;
		std::vector<FCommand> m_vCommands;
		SNowPlayingSnapshot m_Latest;
		bool m_LatestValid = false;
		std::chrono::steady_clock::time_point m_LatestTime{};
	};
#endif
} // namespace

namespace
{
	struct SMusicPlayerPalette
	{
		ColorRGBA m_Light = ColorRGBA(0.29f, 0.30f, 0.33f, 1.0f);
		ColorRGBA m_Mid = ColorRGBA(0.15f, 0.16f, 0.18f, 1.0f);
		ColorRGBA m_Dark = ColorRGBA(0.07f, 0.08f, 0.09f, 1.0f);
		ColorRGBA m_Glow = ColorRGBA(0.22f, 0.23f, 0.25f, 1.0f);
	};

	struct SArtworkColorAnalysis
	{
		ColorRGBA m_Base = ColorRGBA(0.22f, 0.24f, 0.28f, 1.0f);
		float m_Luminance = 0.22f;
		float m_Saturation = 0.0f;
		bool m_Valid = false;
		bool m_Neutral = true;
	};

	struct SCoverTintResult
	{
		ColorRGBA m_CoverTint = ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f);
		std::array<ColorRGBA, COVER_BAR_TINT_CELLS> m_aBarTint{};
		int m_BarCount = 0;
		bool m_HasCoverTint = false;
		bool m_HasBarTint = false;
	};

	struct SMusicPlayerMetrics
	{
		float m_Scale = 1.0f;
		float m_WidthScale = 1.0f;
		float m_CompactW = 0.0f;
		float m_CompactH = 0.0f;
		float m_ExpandedW = 0.0f;
		float m_ExpandedH = 0.0f;
		float m_Rounding = 0.0f;
		CUIRect m_CompactRect{};
		CUIRect m_ExpandedRect{};
		CUIRect m_ViewRect{};
	};

	static float MusicPlayerTextScale()
	{
		return std::clamp(g_Config.m_ScMusicPlayerTextScale / 100.0f, 0.7f, 1.5f);
	}

	static int MusicPlayerVisualizerColumns()
	{
		return std::clamp(g_Config.m_ScMusicPlayerVisualizerColumns, 5, 10);
	}

	static float MusicPlayerVisualizerWidth(bool Compact, float Scale, float WidthScale, float ExpandT)
	{
		// the visualizer is a wave of three lines now, its width no longer follows a bar count
		(void)Compact;
		(void)ExpandT;
		return 15.5f * Scale * WidthScale;
	}

	static float MusicPlayerTextColumnCenterX(const CUIRect &View, float CompactH, float Scale, float WidthScale)
	{
		const float VisualW = MusicPlayerVisualizerWidth(true, Scale, WidthScale, 0.0f);
		const float ArtSize = std::max(0.0f, CompactH - 1.7f * Scale);
		const float SideGap = 1.05f * Scale * WidthScale;
		const float TextLeft = View.x + (CompactH - ArtSize) * 0.5f + ArtSize + SideGap;
		const float TextRight = View.x + View.w - 1.70f * Scale * WidthScale - VisualW - SideGap;
		return (TextLeft + TextRight) * 0.5f;
	}

	static std::string MusicPlayerPrimaryText(const SNowPlayingSnapshot &Snapshot)
	{
		return Snapshot.m_Title.empty() ? Localize("No media") : Snapshot.m_Title;
	}

	static std::string MusicPlayerReferenceDigits(std::string Text)
	{
		for(char &Char : Text)
		{
			if(Char >= '0' && Char <= '9')
				Char = '8';
		}
		return Text;
	}

	static float LyricsBelowTimerFont(float Scale, float TextScale)
	{
		return 5.5f * Scale * TextScale;
	}

	static float LyricsBelowTimerPadY(float Scale)
	{
		return 1.15f * Scale;
	}

	static float LyricsBelowTimerPadX(float Scale, float WidthScale)
	{
		return 2.8f * Scale * WidthScale;
	}

	static float LyricsBelowTimerBlockHeight(float Scale, float TextScale)
	{
		return LyricsBelowTimerFont(Scale, TextScale) + LyricsBelowTimerPadY(Scale) * 2.0f;
	}

	// The game draws without multisampling, so curved edges stair-step. These helpers draw the pill and
	// the round cover with corners tessellated to the pixel size and a one pixel band that fades out.
	static void BuildRoundedPerimeter(const CUIRect &Rect, float Radius, float PixelSize, std::vector<vec2> &vPoints, std::vector<vec2> &vNormals)
	{
		vPoints.clear();
		vNormals.clear();
		const float R = std::clamp(Radius, 0.0f, std::min(Rect.w, Rect.h) * 0.5f);
		const int Segments = std::clamp((int)(R / std::max(PixelSize, 0.0001f) / 2.0f), 4, 24);
		// clockwise with y down: top right, bottom right, bottom left, top left
		const vec2 aCenters[4] = {vec2(Rect.x + Rect.w - R, Rect.y + R), vec2(Rect.x + Rect.w - R, Rect.y + Rect.h - R), vec2(Rect.x + R, Rect.y + Rect.h - R), vec2(Rect.x + R, Rect.y + R)};
		const float aStart[4] = {-pi / 2.0f, 0.0f, pi / 2.0f, pi};
		for(int Corner = 0; Corner < 4; Corner++)
		{
			for(int i = 0; i <= Segments; i++)
			{
				const float Angle = aStart[Corner] + (pi / 2.0f) * i / Segments;
				const vec2 Normal(std::cos(Angle), std::sin(Angle));
				vPoints.push_back(aCenters[Corner] + Normal * R);
				vNormals.push_back(Normal);
			}
		}
	}

	static void DrawSmoothRoundedRect(IGraphics *pGraphics, const CUIRect &Rect, float Radius, ColorRGBA Color, float PixelSize)
	{
		if(pGraphics == nullptr || Rect.w <= 0.0f || Rect.h <= 0.0f || Color.a <= 0.001f)
			return;
		static std::vector<vec2> s_vPoints, s_vNormals;
		static std::vector<IGraphics::CFreeformItem> s_vItems;
		BuildRoundedPerimeter(Rect, Radius, PixelSize, s_vPoints, s_vNormals);
		const size_t Num = s_vPoints.size();
		const vec2 Center(Rect.x + Rect.w * 0.5f, Rect.y + Rect.h * 0.5f);
		pGraphics->TextureClear();
		pGraphics->QuadsBegin();
		pGraphics->SetColor(Color);
		s_vItems.clear();
		for(size_t i = 0; i < Num; i++)
		{
			const vec2 &A = s_vPoints[i], &B = s_vPoints[(i + 1) % Num];
			s_vItems.emplace_back(Center.x, Center.y, A.x, A.y, B.x, B.y, B.x, B.y);
		}
		pGraphics->QuadsDrawFreeform(s_vItems.data(), (int)s_vItems.size());
		// the fading band: X2/X3 are the outer points (the engine colors X3 with the bottom left color)
		const ColorRGBA Clear = Color.WithAlpha(0.0f);
		pGraphics->SetColor4(Color, Color, Clear, Clear);
		s_vItems.clear();
		for(size_t i = 0; i < Num; i++)
		{
			const size_t j = (i + 1) % Num;
			const vec2 AOut = s_vPoints[i] + s_vNormals[i] * PixelSize;
			const vec2 BOut = s_vPoints[j] + s_vNormals[j] * PixelSize;
			s_vItems.emplace_back(s_vPoints[i].x, s_vPoints[i].y, s_vPoints[j].x, s_vPoints[j].y, AOut.x, AOut.y, BOut.x, BOut.y);
		}
		pGraphics->QuadsDrawFreeform(s_vItems.data(), (int)s_vItems.size());
		pGraphics->QuadsEnd();
	}

	// a soft ring over the edge of the round cover, hiding the steps of the texture's edge
	static void DrawSmoothEdgeRing(IGraphics *pGraphics, const CUIRect &Rect, float Radius, ColorRGBA Color, float PixelSize)
	{
		if(pGraphics == nullptr || Rect.w <= 0.0f || Rect.h <= 0.0f || Color.a <= 0.001f)
			return;
		static std::vector<vec2> s_vPoints, s_vNormals;
		static std::vector<IGraphics::CFreeformItem> s_vItems;
		BuildRoundedPerimeter(Rect, Radius, PixelSize, s_vPoints, s_vNormals);
		const size_t Num = s_vPoints.size();
		const ColorRGBA Clear = Color.WithAlpha(0.0f);
		pGraphics->TextureClear();
		pGraphics->QuadsBegin();
		for(int Side = 0; Side < 2; Side++)
		{
			// inside: fades in towards the edge, outside: fades out from it
			if(Side == 0)
				pGraphics->SetColor4(Clear, Clear, Color, Color);
			else
				pGraphics->SetColor4(Color, Color, Clear, Clear);
			s_vItems.clear();
			for(size_t i = 0; i < Num; i++)
			{
				const size_t j = (i + 1) % Num;
				const float Offset = Side == 0 ? -PixelSize : PixelSize;
				const vec2 &A = s_vPoints[i], &B = s_vPoints[j];
				const vec2 AOff = A + s_vNormals[i] * Offset, BOff = B + s_vNormals[j] * Offset;
				if(Side == 0)
					s_vItems.emplace_back(AOff.x, AOff.y, BOff.x, BOff.y, A.x, A.y, B.x, B.y);
				else
					s_vItems.emplace_back(A.x, A.y, B.x, B.y, AOff.x, AOff.y, BOff.x, BOff.y);
			}
			pGraphics->QuadsDrawFreeform(s_vItems.data(), (int)s_vItems.size());
		}
		pGraphics->QuadsEnd();
	}

	// A line through the points with an anti-aliased edge: a solid core of the given half widths and a
	// one pixel band on each side that fades out.
	static void DrawSmoothPolyline(IGraphics *pGraphics, const std::vector<vec2> &vPoints, const std::vector<float> &vHalfWidths, ColorRGBA Color, float PixelSize)
	{
		const size_t Num = vPoints.size();
		if(pGraphics == nullptr || Num < 2 || vHalfWidths.size() != Num || Color.a <= 0.001f)
			return;
		static std::vector<vec2> s_vNormals;
		static std::vector<IGraphics::CFreeformItem> s_vItems;
		s_vNormals.resize(Num);
		for(size_t i = 0; i < Num; i++)
		{
			const vec2 Tangent = vPoints[std::min(i + 1, Num - 1)] - vPoints[i == 0 ? 0 : i - 1];
			const float Len = length(Tangent);
			s_vNormals[i] = Len > 0.0f ? vec2(-Tangent.y / Len, Tangent.x / Len) : vec2(0.0f, -1.0f);
		}
		pGraphics->TextureClear();
		pGraphics->QuadsBegin();
		pGraphics->SetColor(Color);
		s_vItems.clear();
		for(size_t i = 0; i + 1 < Num; i++)
		{
			const vec2 ALo = vPoints[i] - s_vNormals[i] * vHalfWidths[i], AHi = vPoints[i] + s_vNormals[i] * vHalfWidths[i];
			const vec2 BLo = vPoints[i + 1] - s_vNormals[i + 1] * vHalfWidths[i + 1], BHi = vPoints[i + 1] + s_vNormals[i + 1] * vHalfWidths[i + 1];
			s_vItems.emplace_back(ALo.x, ALo.y, BLo.x, BLo.y, AHi.x, AHi.y, BHi.x, BHi.y);
		}
		pGraphics->QuadsDrawFreeform(s_vItems.data(), (int)s_vItems.size());
		const ColorRGBA Clear = Color.WithAlpha(0.0f);
		pGraphics->SetColor4(Color, Color, Clear, Clear);
		for(int Side = -1; Side <= 1; Side += 2)
		{
			s_vItems.clear();
			for(size_t i = 0; i + 1 < Num; i++)
			{
				const vec2 NA = s_vNormals[i] * (float)Side, NB = s_vNormals[i + 1] * (float)Side;
				const vec2 AEdge = vPoints[i] + NA * vHalfWidths[i], BEdge = vPoints[i + 1] + NB * vHalfWidths[i + 1];
				const vec2 AOut = AEdge + NA * PixelSize, BOut = BEdge + NB * PixelSize;
				s_vItems.emplace_back(AEdge.x, AEdge.y, BEdge.x, BEdge.y, AOut.x, AOut.y, BOut.x, BOut.y);
			}
			pGraphics->QuadsDrawFreeform(s_vItems.data(), (int)s_vItems.size());
		}
		pGraphics->QuadsEnd();
	}

	// the timer under the player: its own small pill, a short gap below the main one
	static CUIRect MakeTimerPillRect(float X, float ViewBottom, float W, float FooterH, float Scale)
	{
		const float Gap = std::min(0.9f * Scale, FooterH * 0.5f);
		CUIRect Pill;
		Pill.x = X;
		Pill.y = ViewBottom + Gap;
		Pill.w = W;
		Pill.h = std::max(0.0f, FooterH - Gap);
		return Pill;
	}

	static std::string FormatMusicPositionMs(int64_t PositionMs)
	{
		const int TotalSec = (int)(std::max<int64_t>(0, PositionMs) / 1000);
		const int Minutes = TotalSec / 60;
		const int Seconds = TotalSec % 60;
		char aBuf[32];
		if(Minutes >= 60)
			str_format(aBuf, sizeof(aBuf), "%d:%02d:%02d", Minutes / 60, Minutes % 60, Seconds);
		else
			str_format(aBuf, sizeof(aBuf), "%d:%02d", Minutes, Seconds);
		return aBuf;
	}

	static float ComputeTrackTitleTextSlotWidth(ITextRender *pTextRender, const SNowPlayingSnapshot &Snapshot, float TitleFont, float Scale, float WidthScale)
	{
		const float TextWidth = MusicPlayerTextWidth(pTextRender, TitleFont, MusicPlayerPrimaryText(Snapshot).c_str());
		const float Raw = TextWidth + 3.4f * Scale * WidthScale;
		const float MaxSlot = CMusicPlayerLyrics::LyricsTextSlotWidth(Scale, WidthScale) * 1.25f;
		return std::clamp(Raw, 0.0f, MaxSlot);
	}

	static float ComputeMiniTextSlotWidth(ITextRender *pTextRender, const SNowPlayingSnapshot &Snapshot, const SGameTimerDisplay &GameTimer, float TitleFont, float Scale, float WidthScale, bool LyricsEnabled, bool ShowTitle)
	{
		if(LyricsEnabled)
			return CMusicPlayerLyrics::LyricsTextSlotWidth(Scale, WidthScale);

		if(ShowTitle)
			return ComputeTrackTitleTextSlotWidth(pTextRender, Snapshot, TitleFont, Scale, WidthScale);

		if(GameTimer.m_Valid && !GameTimer.m_Text.empty())
		{
			const std::string Reference = MusicPlayerReferenceDigits(GameTimer.m_Text);
			const float TextWidth = MusicPlayerTextWidth(pTextRender, TitleFont, Reference.c_str());
			const float Padding = (Reference.size() > 5 ? 3.6f : 4.4f) * Scale * WidthScale;
			return TextWidth + Padding;
		}

		// idle: the pill closes to the cover and the bars
		return 0.0f;
	}

	static float ComputeStableMiniPositionTextSlotWidth(ITextRender *pTextRender, float TitleFont, float Scale, float WidthScale)
	{
		SGameTimerDisplay StableTimer;
		StableTimer.m_Valid = true;
		StableTimer.m_Text = "8:88:88";
		return ComputeMiniTextSlotWidth(pTextRender, SNowPlayingSnapshot(), StableTimer, TitleFont, Scale, WidthScale, false, false);
	}

	static float ComputeCompactTextSlotWidth(ITextRender *pTextRender, const SGameTimerDisplay &GameTimer, float TitleFont, float Scale, float WidthScale, bool LyricsEnabled)
	{
		if(LyricsEnabled)
			return CMusicPlayerLyrics::LyricsTextSlotWidth(Scale, WidthScale);

		if(pTextRender == nullptr)
			return 28.8f * Scale * WidthScale;

		std::string Reference = "88:88";
		if(GameTimer.m_Valid && !GameTimer.m_Text.empty())
			Reference = MusicPlayerReferenceDigits(GameTimer.m_Text);

		const bool WideTimer = Reference.size() > 5;
		const float TextWidth = MusicPlayerTextWidth(pTextRender, TitleFont, Reference.c_str());
		const float Padding = (WideTimer ? 4.2f : 5.4f) * Scale * WidthScale;
		return TextWidth + Padding;
	}

	static float EaseInOutCubic(float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return t < 0.5f ? 4.0f * t * t * t : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) * 0.5f;
	}

	static float ApproachAnim(float Current, float Target, float Delta, float Speed)
	{
		const float Step = 1.0f - expf(-std::max(0.0f, Speed) * std::max(0.0f, Delta));
		return mix(Current, Target, std::clamp(Step, 0.0f, 1.0f));
	}

	static ColorRGBA MixColor(const ColorRGBA &A, const ColorRGBA &B, float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return ColorRGBA(
			mix(A.r, B.r, t),
			mix(A.g, B.g, t),
			mix(A.b, B.b, t),
			mix(A.a, B.a, t));
	}

	static void GetCenteredSquareCrop(int CoverW, int CoverH, int &OutCropX, int &OutCropY, int &OutCropSize)
	{
		OutCropSize = std::min(CoverW, CoverH);
		OutCropX = std::max(0, (CoverW - OutCropSize) / 2);
		OutCropY = std::max(0, (CoverH - OutCropSize) / 2);
	}

	static bool IsSoftVisualizerRounding()
	{
		return g_Config.m_ScMusicPlayerVisualizerRounding >= 100;
	}

	static bool IsCoverVisualizerColorMode()
	{
		return g_Config.m_ScMusicPlayerColorMode == 1;
	}

	static bool IsStaticVisualizerColorMode()
	{
		return g_Config.m_ScMusicPlayerColorMode == 0;
	}

	static SCoverTintResult ExtractCoverTints(const CImageInfo &Image, int BarCount)
	{
		SCoverTintResult Result;
		BarCount = std::clamp(BarCount, 1, MUSIC_PLAYER_MAX_VISUALIZER_BARS);
		Result.m_BarCount = BarCount;
		Result.m_aBarTint.fill(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

		if(Image.m_pData == nullptr || Image.m_Width <= 0 || Image.m_Height <= 0)
			return Result;

		const int CoverW = (int)Image.m_Width;
		const int CoverH = (int)Image.m_Height;
		int CropX = 0;
		int CropY = 0;
		int CropSize = 0;
		GetCenteredSquareCrop(CoverW, CoverH, CropX, CropY, CropSize);
		if(CropSize <= 0)
			return Result;

		const size_t PixelCount = (size_t)CropSize * (size_t)CropSize;
		const size_t Step = std::max<size_t>(1u, PixelCount / COVER_TINT_TARGET_SAMPLES);

		double SumR = 0.0;
		double SumG = 0.0;
		double SumB = 0.0;
		double SumW = 0.0;

		for(size_t Pixel = 0; Pixel < PixelCount; Pixel += Step)
		{
			const int X = CropX + (int)(Pixel % (size_t)CropSize);
			const int Y = CropY + (int)(Pixel / (size_t)CropSize);
			const ColorRGBA PixelColor = Image.PixelColor((size_t)X, (size_t)Y);
			if(PixelColor.a < 0.2f)
				continue;
			const float R = PixelColor.r;
			const float G = PixelColor.g;
			const float B = PixelColor.b;
			const float MaxC = std::max(R, std::max(G, B));
			const float MinC = std::min(R, std::min(G, B));
			const float Chroma = MaxC - MinC;
			const float Luma = R * 0.2126f + G * 0.7152f + B * 0.0722f;
			const float Weight = PixelColor.a * (0.35f + Chroma * 1.6f) * (0.45f + Luma * 0.55f);
			SumR += R * Weight;
			SumG += G * Weight;
			SumB += B * Weight;
			SumW += Weight;
		}

		if(SumW > 1e-7)
		{
			float TintR = (float)(SumR / SumW);
			float TintG = (float)(SumG / SumW);
			float TintB = (float)(SumB / SumW);
			const float MaxTint = std::max(TintR, std::max(TintG, TintB));
			if(MaxTint > 0.001f)
			{
				const float Boost = std::max(1.0f, 0.72f / MaxTint);
				TintR = std::min(1.0f, TintR * Boost);
				TintG = std::min(1.0f, TintG * Boost);
				TintB = std::min(1.0f, TintB * Boost);
			}
			Result.m_CoverTint = ColorRGBA(TintR, TintG, TintB, 1.0f);
			Result.m_HasCoverTint = true;
		}

		int ValidBarTints = 0;
		for(int Bar = 0; Bar < BarCount; ++Bar)
		{
			const int X0 = CropX + (CropSize * Bar) / BarCount;
			const int X1 = CropX + std::max((CropSize * Bar) / BarCount + 1, (CropSize * (Bar + 1)) / BarCount);
			const int StepX = std::max(1, (X1 - X0) / COVER_BAR_TINT_X_SAMPLES);

			for(int Seg = 0; Seg < COVER_BAR_SEGMENTS; ++Seg)
			{
				const int Y0 = CropY + (CropSize * Seg) / COVER_BAR_SEGMENTS;
				const int Y1 = CropY + std::max((CropSize * Seg) / COVER_BAR_SEGMENTS + 1, (CropSize * (Seg + 1)) / COVER_BAR_SEGMENTS);
				const int StepY = std::max(1, (Y1 - Y0) / COVER_BAR_TINT_Y_SAMPLES);

				double BarSumR = 0.0;
				double BarSumG = 0.0;
				double BarSumB = 0.0;
				double BarSumW = 0.0;

				for(int y = Y0; y < Y1; y += StepY)
				{
					for(int x = X0; x < X1; x += StepX)
					{
						const ColorRGBA PixelColor = Image.PixelColor((size_t)x, (size_t)y);
						if(PixelColor.a < 0.15f)
							continue;

						const float R = PixelColor.r;
						const float G = PixelColor.g;
						const float B = PixelColor.b;
						const float MaxC = std::max(R, std::max(G, B));
						const float MinC = std::min(R, std::min(G, B));
						const float Chroma = MaxC - MinC;
						const float Luma = R * 0.2126f + G * 0.7152f + B * 0.0722f;
						const float Weight = PixelColor.a * (0.30f + Chroma * 1.55f) * (0.40f + Luma * 0.60f);
						BarSumR += R * Weight;
						BarSumG += G * Weight;
						BarSumB += B * Weight;
						BarSumW += Weight;
					}
				}

				const int Cell = Bar * COVER_BAR_SEGMENTS + Seg;
				if(BarSumW > 1e-7)
				{
					float BarR = (float)(BarSumR / BarSumW);
					float BarG = (float)(BarSumG / BarSumW);
					float BarB = (float)(BarSumB / BarSumW);
					const float Gray = (BarR + BarG + BarB) / 3.0f;
					const float SatBoost = 1.22f;
					BarR = std::clamp(Gray + (BarR - Gray) * SatBoost, 0.0f, 1.0f);
					BarG = std::clamp(Gray + (BarG - Gray) * SatBoost, 0.0f, 1.0f);
					BarB = std::clamp(Gray + (BarB - Gray) * SatBoost, 0.0f, 1.0f);
					Result.m_aBarTint[Cell] = ColorRGBA(BarR, BarG, BarB, 1.0f);
					ValidBarTints++;
				}
				else
				{
					Result.m_aBarTint[Cell] = Result.m_CoverTint;
				}
			}
		}

		Result.m_HasBarTint = ValidBarTints >= 3;
		return Result;
	}

	static void BuildVisualizerBarColors(
		bool UseCoverColor,
		bool HasCoverBarTint,
		bool HasCoverTint,
		int BarCount,
		int SourceBarCount,
		const std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &aCoverBarTint,
		const ColorRGBA &CoverTint,
		std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &aOutColors)
	{
		BarCount = std::clamp(BarCount, 1, MUSIC_PLAYER_MAX_VISUALIZER_BARS);
		SourceBarCount = std::clamp(SourceBarCount, 1, MUSIC_PLAYER_MAX_VISUALIZER_BARS);
		aOutColors.fill(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

		if(!UseCoverColor || (!HasCoverBarTint && !HasCoverTint))
			return;

		std::array<ColorRGBA, COVER_BAR_TINT_CELLS> aMapped{};
		aMapped.fill(CoverTint);
		for(int Bar = 0; Bar < BarCount; ++Bar)
		{
			const int SrcBar = SourceBarCount <= 1 ? 0 : (Bar * (SourceBarCount - 1) + (BarCount - 1) / 2) / std::max(1, BarCount - 1);
			for(int Seg = 0; Seg < COVER_BAR_SEGMENTS; ++Seg)
			{
				const int SrcCell = SrcBar * COVER_BAR_SEGMENTS + Seg;
				const int DstCell = Bar * COVER_BAR_SEGMENTS + Seg;
				ColorRGBA BaseColor = HasCoverBarTint ? aCoverBarTint[SrcCell] : CoverTint;
				BaseColor.r = BaseColor.r * 0.60f + CoverTint.r * 0.40f;
				BaseColor.g = BaseColor.g * 0.60f + CoverTint.g * 0.40f;
				BaseColor.b = BaseColor.b * 0.60f + CoverTint.b * 0.40f;
				aMapped[DstCell] = BaseColor;
			}
		}

		for(int Bar = 0; Bar < BarCount; ++Bar)
		{
			const int Prev = Bar > 0 ? Bar - 1 : Bar;
			const int Next = Bar + 1 < BarCount ? Bar + 1 : Bar;
			for(int Seg = 0; Seg < COVER_BAR_SEGMENTS; ++Seg)
			{
				const ColorRGBA &P = aMapped[Prev * COVER_BAR_SEGMENTS + Seg];
				const ColorRGBA &C = aMapped[Bar * COVER_BAR_SEGMENTS + Seg];
				const ColorRGBA &N = aMapped[Next * COVER_BAR_SEGMENTS + Seg];
				aOutColors[Bar * COVER_BAR_SEGMENTS + Seg] = ColorRGBA(
					P.r * 0.22f + C.r * 0.56f + N.r * 0.22f,
					P.g * 0.22f + C.g * 0.56f + N.g * 0.22f,
					P.b * 0.22f + C.b * 0.56f + N.b * 0.22f,
					1.0f);
			}
		}
	}

	static ColorRGBA BuildVisualizerBarDrawColor(
		bool UseCoverColor,
		bool HasCoverBarTint,
		bool HasCoverTint,
		const std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &aVisualizerBarColors,
		int CellIndex,
		float ContentAlpha)
	{
		ColorRGBA BarColor(1.0f, 1.0f, 1.0f, 1.0f);
		if(!UseCoverColor || (!HasCoverBarTint && !HasCoverTint))
		{
			BarColor.a = 0.8f * ContentAlpha;
			return BarColor;
		}

		BarColor = aVisualizerBarColors[CellIndex];
		const float Luma = BarColor.r * 0.2126f + BarColor.g * 0.7152f + BarColor.b * 0.0722f;
		if(Luma < 0.50f)
		{
			const float Lift = 0.50f / std::max(0.001f, Luma);
			BarColor.r = std::min(1.0f, BarColor.r * Lift);
			BarColor.g = std::min(1.0f, BarColor.g * Lift);
			BarColor.b = std::min(1.0f, BarColor.b * Lift);
		}
		const float BrightBoost = 1.10f;
		BarColor.r = std::min(1.0f, BarColor.r * BrightBoost);
		BarColor.g = std::min(1.0f, BarColor.g * BrightBoost);
		BarColor.b = std::min(1.0f, BarColor.b * BrightBoost);
		BarColor.a = 0.97f * ContentAlpha;
		return BarColor;
	}

	static ColorRGBA AverageVisualizerBarColor(
		bool UseCoverColor,
		bool HasCoverBarTint,
		bool HasCoverTint,
		const std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &aVisualizerBarColors,
		int BarIndex,
		float ContentAlpha)
	{
		ColorRGBA BarColor(0.0f, 0.0f, 0.0f, 0.0f);
		for(int Seg = 0; Seg < COVER_BAR_SEGMENTS; ++Seg)
		{
			const ColorRGBA Cell = BuildVisualizerBarDrawColor(
				UseCoverColor,
				HasCoverBarTint,
				HasCoverTint,
				aVisualizerBarColors,
				BarIndex * COVER_BAR_SEGMENTS + Seg,
				ContentAlpha);
			BarColor.r += Cell.r;
			BarColor.g += Cell.g;
			BarColor.b += Cell.b;
			BarColor.a += Cell.a;
		}
		BarColor.r /= COVER_BAR_SEGMENTS;
		BarColor.g /= COVER_BAR_SEGMENTS;
		BarColor.b /= COVER_BAR_SEGMENTS;
		BarColor.a /= COVER_BAR_SEGMENTS;
		return BarColor;
	}

	static ColorRGBA ResolveVisualizerBarColor(
		bool UseCoverColor,
		bool UseStaticColor,
		bool HasCoverBarTint,
		bool HasCoverTint,
		const std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &aVisualizerBarColors,
		int BarIndex,
		float ContentAlpha)
	{
		if(UseCoverColor)
		{
			return AverageVisualizerBarColor(
				true,
				HasCoverBarTint,
				HasCoverTint,
				aVisualizerBarColors,
				BarIndex,
				ContentAlpha);
		}

		if(UseStaticColor)
		{
			ColorRGBA BarColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ScMusicPlayerStaticColor));
			const float Luma = BarColor.r * 0.2126f + BarColor.g * 0.7152f + BarColor.b * 0.0722f;
			if(Luma < 0.50f)
			{
				const float Lift = 0.50f / std::max(0.001f, Luma);
				BarColor.r = std::min(1.0f, BarColor.r * Lift);
				BarColor.g = std::min(1.0f, BarColor.g * Lift);
				BarColor.b = std::min(1.0f, BarColor.b * Lift);
			}
			BarColor.r = std::min(1.0f, BarColor.r * 1.10f);
			BarColor.g = std::min(1.0f, BarColor.g * 1.10f);
			BarColor.b = std::min(1.0f, BarColor.b * 1.10f);
			BarColor.a = 0.97f * ContentAlpha;
			return BarColor;
		}

		return ColorRGBA(1.0f, 1.0f, 1.0f, 0.80f * ContentAlpha);
	}

	static float RelativeLuminance(const ColorRGBA &Color)
	{
		return Color.r * 0.2126f + Color.g * 0.7152f + Color.b * 0.0722f;
	}

	static float ColorSaturation(const ColorRGBA &Color)
	{
		const float MaxC = std::max(Color.r, std::max(Color.g, Color.b));
		const float MinC = std::min(Color.r, std::min(Color.g, Color.b));
		return MaxC > 0.0f ? (MaxC - MinC) / MaxC : 0.0f;
	}

	static SMusicPlayerPalette BuildPaletteFromAccent(ColorRGBA Accent);
	static ColorRGBA DefaultPreviewAccentForColorMode(int ColorMode);

	static ColorRGBA ClampColor(const ColorRGBA &Color)
	{
		return ColorRGBA(
			std::clamp(Color.r, 0.0f, 1.0f),
			std::clamp(Color.g, 0.0f, 1.0f),
			std::clamp(Color.b, 0.0f, 1.0f),
			std::clamp(Color.a, 0.0f, 1.0f));
	}

	static SMusicPlayerPalette DefaultMusicPlayerPalette()
	{
		if(g_Config.m_ScMusicPlayerColorMode == 0)
			return BuildPaletteFromAccent(color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ScMusicPlayerStaticColor)));
		return SMusicPlayerPalette();
	}

	static ColorRGBA DefaultMusicPlayerAccent()
	{
		if(g_Config.m_ScMusicPlayerColorMode == 0)
			return color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ScMusicPlayerStaticColor));
		return DefaultPreviewAccentForColorMode(g_Config.m_ScMusicPlayerColorMode);
	}

	static ColorRGBA MusicPlayerPanelColor()
	{
		return ColorRGBA(0.0f, 0.0f, 0.0f, 0.70f);
	}

	static bool MusicPlayerCardStyle()
	{
		return g_Config.m_ScMusicPlayerStyle == 1;
	}

	static CUIRect MusicPlayerCardRect(float Width, float Height)
	{
		const auto Layout = HudLayout::Get(HudLayout::MODULE_MUSIC_PLAYER, Width, Height);
		const float Scale = std::clamp(Layout.m_Scale / 100.0f, 0.25f, 3.0f);
		const float CardW = std::min(112.0f * Scale, Width * 0.5f);
		const float CardH = 24.0f * Scale;
		const float Margin = 4.0f;
		return {Width - CardW - Margin, Margin, CardW, CardH};
	}

	static SNowPlayingSnapshot MusicPlayerPreviewSnapshot()
	{
		SNowPlayingSnapshot Snapshot;
		Snapshot.m_Valid = true;
		Snapshot.m_Title = "Blinding Lights";
		Snapshot.m_Artist = "The Weeknd";
		Snapshot.m_Album = "After Hours";
		Snapshot.m_DurationMs = 200000;
		Snapshot.m_PositionMs = 101000;
		Snapshot.m_PlaybackState = EMusicPlaybackState::PLAYING;
		Snapshot.m_CanPrev = true;
		Snapshot.m_CanPlayPause = true;
		Snapshot.m_CanNext = true;
		return Snapshot;
	}

	static ColorRGBA DesaturateColor(const ColorRGBA &Color, float Amount)
	{
		const float Gray = RelativeLuminance(Color);
		return ClampColor(MixColor(Color, ColorRGBA(Gray, Gray, Gray, 1.0f), std::clamp(Amount, 0.0f, 1.0f)));
	}

	static ColorRGBA SetColorLuminance(ColorRGBA Color, float TargetLuma)
	{
		Color.a = 1.0f;
		TargetLuma = std::clamp(TargetLuma, 0.0f, 1.0f);
		const float CurrentLuma = RelativeLuminance(Color);
		if(absolute(CurrentLuma - TargetLuma) < 0.001f)
			return ClampColor(Color);

		if(TargetLuma > CurrentLuma)
		{
			const float Blend = std::clamp((TargetLuma - CurrentLuma) / std::max(1.0f - CurrentLuma, 0.001f), 0.0f, 1.0f);
			return ClampColor(MixColor(Color, ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f), Blend));
		}

		const float Blend = std::clamp((CurrentLuma - TargetLuma) / std::max(CurrentLuma, 0.001f), 0.0f, 1.0f);
		return ClampColor(MixColor(Color, ColorRGBA(0.0f, 0.0f, 0.0f, 1.0f), Blend));
	}

	static SMusicPlayerPalette BuildPaletteFromAnalysis(const SArtworkColorAnalysis &Analysis)
	{
		if(!Analysis.m_Valid)
			return DefaultMusicPlayerPalette();

		SMusicPlayerPalette Palette;
		if(Analysis.m_Neutral)
		{
			const float Tone = std::clamp(mix(Analysis.m_Luminance, 0.16f, 0.52f), 0.11f, 0.27f);
			const ColorRGBA Base(Tone, Tone, Tone, 1.0f);
			Palette.m_Light = SetColorLuminance(Base, std::clamp(Tone + 0.10f, 0.18f, 0.34f));
			Palette.m_Mid = SetColorLuminance(Base, std::clamp(Tone * 0.82f, 0.10f, 0.20f));
			Palette.m_Dark = SetColorLuminance(Base, std::clamp(Tone * 0.46f, 0.05f, 0.10f));
			Palette.m_Glow = SetColorLuminance(Base, std::clamp(Tone + 0.03f, 0.16f, 0.28f));
			return Palette;
		}

		const float BaseDesaturation = 0.10f + (1.0f - Analysis.m_Saturation) * 0.18f;
		ColorRGBA Base = DesaturateColor(ClampColor(Analysis.m_Base), BaseDesaturation);
		const float LightLuma = std::clamp(0.26f + Analysis.m_Saturation * 0.12f, 0.20f, 0.38f);
		const float MidLuma = std::clamp(LightLuma * 0.56f, 0.10f, 0.21f);
		const float DarkLuma = std::clamp(MidLuma * 0.44f, 0.04f, 0.10f);
		Palette.m_Light = SetColorLuminance(Base, LightLuma);
		Palette.m_Mid = SetColorLuminance(Base, MidLuma);
		Palette.m_Dark = SetColorLuminance(Base, DarkLuma);
		Palette.m_Glow = SetColorLuminance(DesaturateColor(Base, 0.18f), std::clamp(LightLuma + 0.03f, 0.22f, 0.38f));
		return Palette;
	}

	static SMusicPlayerPalette BuildPaletteFromAccent(ColorRGBA Accent)
	{
		SArtworkColorAnalysis Analysis;
		Analysis.m_Base = ClampColor(Accent);
		Analysis.m_Luminance = RelativeLuminance(Analysis.m_Base);
		Analysis.m_Saturation = ColorSaturation(Analysis.m_Base);
		Analysis.m_Valid = true;
		Analysis.m_Neutral = Analysis.m_Saturation < 0.11f;
		return BuildPaletteFromAnalysis(Analysis);
	}

	static ColorRGBA DefaultPreviewAccentForColorMode(int ColorMode)
	{
		if(ColorMode == 1)
			return ColorRGBA(0.18f, 0.68f, 0.52f, 1.0f);
		return ColorRGBA(0.34f, 0.53f, 0.79f, 1.0f);
	}

	static ColorRGBA SelectMusicPlayerAccent(const SArtworkColorAnalysis &Analysis)
	{
		if(IsStaticVisualizerColorMode())
			return color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ScMusicPlayerStaticColor));
		if(!Analysis.m_Valid)
			return DefaultPreviewAccentForColorMode(g_Config.m_ScMusicPlayerColorMode);
		return Analysis.m_Base;
	}

	static SArtworkColorAnalysis AnalyzeArtworkBaseColor(const CImageInfo &Image)
	{
		struct SBin
		{
			float m_Weight = 0.0f;
			float m_R = 0.0f;
			float m_G = 0.0f;
			float m_B = 0.0f;
			float m_Luma = 0.0f;
			float m_Saturation = 0.0f;
		};

		if(Image.m_pData == nullptr || Image.m_Width == 0 || Image.m_Height == 0)
			return SArtworkColorAnalysis();

		constexpr int QUANT = 6;
		std::array<SBin, QUANT * QUANT * QUANT> aBins{};
		float TotalWeight = 0.0f;
		float AvgR = 0.0f;
		float AvgG = 0.0f;
		float AvgB = 0.0f;
		float AvgLuma = 0.0f;
		float AvgSaturation = 0.0f;

		const size_t SampleBudget = 4096;
		const size_t PixelCount = Image.m_Width * Image.m_Height;
		const size_t Step = std::max<size_t>(1, (size_t)std::sqrt((double)std::max<size_t>(1, PixelCount / SampleBudget)));

		for(size_t y = 0; y < Image.m_Height; y += Step)
		{
			for(size_t x = 0; x < Image.m_Width; x += Step)
			{
				ColorRGBA Pixel = Image.PixelColor(x, y);
				if(Pixel.a < 0.08f)
					continue;

				const float Value = std::max(Pixel.r, std::max(Pixel.g, Pixel.b));
				const float Saturation = ColorSaturation(Pixel);
				const float Luma = RelativeLuminance(Pixel);
				float Weight = Pixel.a;
				Weight *= 0.55f + 0.45f * std::clamp(Value, 0.0f, 0.95f);
				Weight *= 0.82f + 0.38f * Saturation;
				if(Value > 0.96f && Saturation < 0.08f)
					Weight *= 0.08f;
				if(Value < 0.05f && Saturation > 0.25f)
					Weight *= 0.45f;
				if(Saturation < 0.06f && Luma > 0.78f)
					Weight *= 0.14f;
				if(Weight <= 0.0f)
					continue;

				const int R = std::clamp(round_to_int(Pixel.r * (QUANT - 1)), 0, QUANT - 1);
				const int G = std::clamp(round_to_int(Pixel.g * (QUANT - 1)), 0, QUANT - 1);
				const int B = std::clamp(round_to_int(Pixel.b * (QUANT - 1)), 0, QUANT - 1);
				SBin &Bin = aBins[(R * QUANT + G) * QUANT + B];
				Bin.m_Weight += Weight;
				Bin.m_R += Pixel.r * Weight;
				Bin.m_G += Pixel.g * Weight;
				Bin.m_B += Pixel.b * Weight;
				Bin.m_Luma += Luma * Weight;
				Bin.m_Saturation += Saturation * Weight;

				TotalWeight += Weight;
				AvgR += Pixel.r * Weight;
				AvgG += Pixel.g * Weight;
				AvgB += Pixel.b * Weight;
				AvgLuma += Luma * Weight;
				AvgSaturation += Saturation * Weight;
			}
		}

		if(TotalWeight <= 0.0f)
			return SArtworkColorAnalysis();

		const SBin *pBestBin = nullptr;
		float BestScore = -1.0f;
		const SBin *pBestVividBin = nullptr;
		float BestVividScore = -1.0f;
		for(const SBin &Bin : aBins)
		{
			if(Bin.m_Weight <= 0.0f)
				continue;
			const float BinLuma = Bin.m_Luma / Bin.m_Weight;
			const float BinSaturation = Bin.m_Saturation / Bin.m_Weight;
			const float BinR = Bin.m_R / Bin.m_Weight;
			const float BinG = Bin.m_G / Bin.m_Weight;
			const float BinB = Bin.m_B / Bin.m_Weight;
			const float BinValue = std::max(BinR, std::max(BinG, BinB));
			float Score = Bin.m_Weight * (0.60f + BinSaturation * 1.05f + BinValue * 0.22f + (1.0f - absolute(BinLuma - 0.30f)) * 0.20f);
			if(BinValue < 0.10f)
				Score *= 0.22f;
			else if(BinValue < 0.16f)
				Score *= 0.55f;
			if(pBestBin == nullptr || Score > BestScore)
			{
				pBestBin = &Bin;
				BestScore = Score;
			}

			if(BinSaturation >= 0.16f && BinValue >= 0.14f)
			{
				float VividScore = Bin.m_Weight * (0.26f + BinSaturation * 1.85f + BinValue * 0.72f + (1.0f - absolute(BinLuma - 0.34f)) * 0.22f);
				if(BinValue < 0.18f)
					VividScore *= std::clamp((BinValue - 0.10f) / 0.08f, 0.35f, 1.0f);
				if(pBestVividBin == nullptr || VividScore > BestVividScore)
				{
					pBestVividBin = &Bin;
					BestVividScore = VividScore;
				}
			}
		}

		SArtworkColorAnalysis Analysis;
		Analysis.m_Base = ColorRGBA(
			AvgR / TotalWeight,
			AvgG / TotalWeight,
			AvgB / TotalWeight,
			1.0f);
		Analysis.m_Luminance = AvgLuma / TotalWeight;
		Analysis.m_Saturation = AvgSaturation / TotalWeight;
		Analysis.m_Valid = true;

		float SelectedScore = BestScore;
		if(pBestVividBin != nullptr && (BestVividScore > TotalWeight * 0.018f || BestVividScore > BestScore * 0.18f))
		{
			pBestBin = pBestVividBin;
			SelectedScore = BestVividScore;
		}

		if(pBestBin != nullptr && SelectedScore > TotalWeight * 0.08f)
		{
			Analysis.m_Base = ColorRGBA(
				pBestBin->m_R / pBestBin->m_Weight,
				pBestBin->m_G / pBestBin->m_Weight,
				pBestBin->m_B / pBestBin->m_Weight,
				1.0f);
			Analysis.m_Luminance = pBestBin->m_Luma / pBestBin->m_Weight;
			Analysis.m_Saturation = pBestBin->m_Saturation / pBestBin->m_Weight;
		}

		Analysis.m_Base = ClampColor(Analysis.m_Base);
		Analysis.m_Neutral = Analysis.m_Saturation < 0.11f;
		if(Analysis.m_Neutral)
		{
			const float Tone = std::clamp(Analysis.m_Luminance, 0.06f, 0.26f);
			Analysis.m_Base = ColorRGBA(Tone, Tone, Tone, 1.0f);
		}
		return Analysis;
	}

	static CUIRect MakeMusicPlayerRect(float BaseX, float BaseY, float ExpandedW, float Width, float Height, float W, float H, float TopGap)
	{
		CUIRect Rect;
		Rect.w = W;
		Rect.h = H;
		Rect.x = std::clamp(BaseX + (ExpandedW - W) * 0.5f, 0.0f, std::max(0.0f, Width - W));
		// the pill floats a little below the top edge instead of hanging from it
		Rect.y = std::clamp(std::max(BaseY, TopGap), 0.0f, std::max(0.0f, Height - H));
		return Rect;
	}

	static SMusicPlayerMetrics ComputeMusicPlayerMetrics(const HudLayout::SModuleLayout &Layout, float Width, float Height, float SizeT, float PositionTextSlotWidth, float DisplayedTextSlotWidth, float TextScale)
	{
		SMusicPlayerMetrics Metrics;
		Metrics.m_Scale = std::clamp(Layout.m_Scale / 100.0f, 0.25f, 3.0f);
		Metrics.m_WidthScale = Width / std::max(HudLayout::CANVAS_WIDTH, 0.001f);

		const float CompactTitleFont = 6.0f * Metrics.m_Scale * TextScale;
		const float CompactPadY = 1.5f * Metrics.m_Scale;
		Metrics.m_CompactH = std::max(9.0f * Metrics.m_Scale, CompactTitleFont + CompactPadY * 2.0f);

		auto ComputeCompactW = [&](float TextSlotWidth) {
			// cover concentric with the left end, bars inside the right end (matches the render)
			const float ArtSize = std::max(0.0f, Metrics.m_CompactH - 1.7f * Metrics.m_Scale);
			const float ArtInset = (Metrics.m_CompactH - ArtSize) * 0.5f;
			const float SideGap = 1.05f * Metrics.m_Scale * Metrics.m_WidthScale;
			const float VisualRightInset = 1.70f * Metrics.m_Scale * Metrics.m_WidthScale;
			const float VisualW = MusicPlayerVisualizerWidth(true, Metrics.m_Scale, Metrics.m_WidthScale, 0.0f);
			const float DesiredWidth = ArtInset + ArtSize + SideGap + TextSlotWidth + SideGap + VisualW + VisualRightInset;
			return std::min(Width, std::max(18.0f * Metrics.m_Scale * Metrics.m_WidthScale, DesiredWidth));
		};
		Metrics.m_CompactW = ComputeCompactW(DisplayedTextSlotWidth);

		const float BottomExtraH = 19.0f * Metrics.m_Scale * TextScale;
		Metrics.m_ExpandedH = Metrics.m_CompactH + BottomExtraH;
		// the open card is at least lyrics-wide, so the controls fit even when the pill was closed
		const float MinExpandedW = ComputeCompactW(CMusicPlayerLyrics::LyricsTextSlotWidth(Metrics.m_Scale, Metrics.m_WidthScale));
		auto ComputeExpandedW = [&](float TextSlotWidth, float CompactW) {
			(void)TextSlotWidth;
			return std::max(CompactW, MinExpandedW);
		};
		Metrics.m_ExpandedW = ComputeExpandedW(DisplayedTextSlotWidth, Metrics.m_CompactW);
		const float AnchorCompactW = ComputeCompactW(PositionTextSlotWidth);
		const float AnchorExpandedW = ComputeExpandedW(PositionTextSlotWidth, AnchorCompactW);
		const float TopGap = 1.2f * Metrics.m_Scale;
		Metrics.m_CompactRect = MakeMusicPlayerRect(Layout.m_X, Layout.m_Y, AnchorExpandedW, Width, Height, Metrics.m_CompactW, Metrics.m_CompactH, TopGap);
		Metrics.m_ExpandedRect = MakeMusicPlayerRect(Layout.m_X, Layout.m_Y, AnchorExpandedW, Width, Height, Metrics.m_ExpandedW, Metrics.m_ExpandedH, TopGap);
		Metrics.m_ViewRect = MakeMusicPlayerRect(Layout.m_X, Layout.m_Y, AnchorExpandedW, Width, Height, mix(Metrics.m_CompactW, Metrics.m_ExpandedW, SizeT), mix(Metrics.m_CompactH, Metrics.m_ExpandedH, SizeT), TopGap);
		Metrics.m_Rounding = Metrics.m_CompactH * 0.5f; // pill
		return Metrics;
	}

	static bool IsPointInsideRect(const CUIRect &Rect, vec2 Pos, float Margin = 0.0f)
	{
		return Pos.x >= Rect.x - Margin && Pos.x <= Rect.x + Rect.w + Margin &&
		       Pos.y >= Rect.y - Margin && Pos.y <= Rect.y + Rect.h + Margin;
	}

	static bool RectsOverlap(const CUIRect &A, const CUIRect &B, float Padding = 0.0f)
	{
		return A.x - Padding < B.x + B.w &&
		       A.x + A.w + Padding > B.x &&
		       A.y - Padding < B.y + B.h &&
		       A.y + A.h + Padding > B.y;
	}

	static void SnapRectXToPixelGrid(float PixelWidth, float &X, float &W)
	{
		if(PixelWidth <= 0.0f || W <= 0.0f)
			return;

		const float SnappedLeft = roundf(X / PixelWidth) * PixelWidth;
		float SnappedRight = roundf((X + W) / PixelWidth) * PixelWidth;
		if(SnappedRight <= SnappedLeft)
			SnappedRight = SnappedLeft + PixelWidth;
		X = SnappedLeft;
		W = SnappedRight - SnappedLeft;
	}

	static float RoundedArtInset(float LocalX, float W, float Radius)
	{
		if(Radius <= 0.0f || W <= 0.0f)
			return 0.0f;

		if(LocalX < Radius)
		{
			const float DeltaX = Radius - LocalX;
			return Radius - sqrtf(std::max(0.0f, Radius * Radius - DeltaX * DeltaX));
		}
		if(LocalX > W - Radius)
		{
			const float DeltaX = LocalX - (W - Radius);
			return Radius - sqrtf(std::max(0.0f, Radius * Radius - DeltaX * DeltaX));
		}
		return 0.0f;
	}

	struct SArtCropProfile
	{
		float m_Left = 0.06f;
		float m_Right = 0.06f;
		float m_Top = 0.06f;
		float m_Bottom = 0.06f;
	};

	static SArtCropProfile MusicArtCropProfile(std::string_view ServiceId)
	{
		SArtCropProfile Profile;
		if(SixClientVisualizer::MediaSourceContainsI(ServiceId, "spotify"))
		{
			Profile.m_Left = 0.10f;
			Profile.m_Right = 0.10f;
			Profile.m_Top = 0.08f;
			Profile.m_Bottom = 0.20f;
		}
		return Profile;
	}

	static void DrawRoundedTexture(IGraphics *pGraphics, IGraphics::CTextureHandle Texture, const CUIRect &Rect, float Rounding, int TextureWidth, int TextureHeight, const SArtCropProfile &CropProfile)
	{
		if(pGraphics == nullptr || !Texture.IsValid() || Rect.w <= 0.0f || Rect.h <= 0.0f)
			return;

		const float Radius = std::min(std::min(Rounding, std::min(Rect.w, Rect.h) * 0.5f), 64.0f);
		constexpr int NumSlices = 32;
		float U0 = 0.0f;
		float U1 = 1.0f;
		float V0 = 0.0f;
		float V1 = 1.0f;
		if(TextureWidth > 0 && TextureHeight > 0)
		{
			if(TextureWidth > TextureHeight)
			{
				const float Visible = TextureHeight / (float)TextureWidth;
				const float Crop = (1.0f - Visible) * 0.5f;
				U0 = Crop;
				U1 = 1.0f - Crop;
			}
			else if(TextureHeight > TextureWidth)
			{
				const float Visible = TextureWidth / (float)TextureHeight;
				const float Crop = (1.0f - Visible) * 0.5f;
				V0 = Crop;
				V1 = 1.0f - Crop;
			}
		}
		const float OriginalU0 = U0;
		const float OriginalU1 = U1;
		const float OriginalV0 = V0;
		const float OriginalV1 = V1;
		U0 = mix(OriginalU0, OriginalU1, std::clamp(CropProfile.m_Left, 0.0f, 0.45f));
		U1 = mix(OriginalU1, OriginalU0, std::clamp(CropProfile.m_Right, 0.0f, 0.45f));
		V0 = mix(OriginalV0, OriginalV1, std::clamp(CropProfile.m_Top, 0.0f, 0.45f));
		V1 = mix(OriginalV1, OriginalV0, std::clamp(CropProfile.m_Bottom, 0.0f, 0.45f));

		pGraphics->TextureSet(Texture);
		pGraphics->QuadsBegin();
		pGraphics->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		for(int i = 0; i < NumSlices; ++i)
		{
			const float SliceT0 = i / (float)NumSlices;
			const float SliceT1 = (i + 1) / (float)NumSlices;
			const float SliceU0 = mix(U0, U1, SliceT0);
			const float SliceU1 = mix(U0, U1, SliceT1);
			const float LocalX0 = Rect.w * SliceT0;
			const float LocalX1 = Rect.w * SliceT1;
			const float Inset0 = RoundedArtInset(LocalX0, Rect.w, Radius);
			const float Inset1 = RoundedArtInset(LocalX1, Rect.w, Radius);
			const float RenderX0 = Rect.x + LocalX0;
			const float RenderX1 = Rect.x + LocalX1;

			const vec2 TopLeft(RenderX0, Rect.y + Inset0);
			const vec2 TopRight(RenderX1, Rect.y + Inset1);
			const vec2 BottomLeft(RenderX0, Rect.y + Rect.h - Inset0);
			const vec2 BottomRight(RenderX1, Rect.y + Rect.h - Inset1);

			const float RenderV0Top = std::clamp((TopLeft.y - Rect.y) / std::max(Rect.h, 0.001f), 0.0f, 1.0f);
			const float RenderV1Top = std::clamp((TopRight.y - Rect.y) / std::max(Rect.h, 0.001f), 0.0f, 1.0f);
			const float RenderV0Bottom = std::clamp((BottomLeft.y - Rect.y) / std::max(Rect.h, 0.001f), 0.0f, 1.0f);
			const float RenderV1Bottom = std::clamp((BottomRight.y - Rect.y) / std::max(Rect.h, 0.001f), 0.0f, 1.0f);
			const float SliceV0Top = mix(V0, V1, RenderV0Top);
			const float SliceV1Top = mix(V0, V1, RenderV1Top);
			const float SliceV0Bottom = mix(V0, V1, RenderV0Bottom);
			const float SliceV1Bottom = mix(V0, V1, RenderV1Bottom);

			pGraphics->QuadsSetSubsetFree(SliceU0, SliceV0Top, SliceU1, SliceV1Top, SliceU0, SliceV0Bottom, SliceU1, SliceV1Bottom);
			const IGraphics::CFreeformItem Item(TopLeft, TopRight, BottomLeft, BottomRight);
			pGraphics->QuadsDrawFreeform(&Item, 1);
		}
		pGraphics->QuadsEnd();
		pGraphics->TextureClear();
	}

	static void DrawRoundedFallbackArt(IGraphics *pGraphics, IGraphics::CTextureHandle LogoTexture, const CUIRect &Rect, const SMusicPlayerPalette &Palette, float HoverT, float Scale, float Rounding)
	{
		if(pGraphics == nullptr || Rect.w <= 0.0f || Rect.h <= 0.0f)
			return;

		if(LogoTexture.IsValid() && !LogoTexture.IsNullTexture())
		{
			const float LogoSize = std::min(Rect.w, Rect.h) * 0.96f;
			const CUIRect LogoRect = {
				Rect.x + (Rect.w - LogoSize) * 0.5f,
				Rect.y + (Rect.h - LogoSize) * 0.5f,
				LogoSize,
				LogoSize};

			pGraphics->TextureSet(LogoTexture);
			pGraphics->QuadsBegin();
			pGraphics->SetColor(1.0f, 1.0f, 1.0f, 0.96f + 0.04f * HoverT);
			pGraphics->QuadsSetSubset(0.0f, 0.0f, 1.0f, 1.0f);
			const IGraphics::CQuadItem QuadItem(LogoRect.x, LogoRect.y, LogoRect.w, LogoRect.h);
			pGraphics->QuadsDrawTL(&QuadItem, 1);
			pGraphics->QuadsEnd();
			pGraphics->TextureClear();
		}
	}

	// 667client: the visualizer styles of the pill and the card
	enum
	{
		VISUALIZER_STYLE_WAVES = 0,
		VISUALIZER_STYLE_BARS,
		VISUALIZER_STYLE_SPECTRUM,
		VISUALIZER_STYLE_DOTS,
		VISUALIZER_STYLE_PULSE,
	};

	enum
	{
		VISUALIZER_GROW_BOTTOM = 0,
		VISUALIZER_GROW_CENTER,
		VISUALIZER_GROW_UP,
	};

	static int MusicPlayerVisualizerStyle()
	{
		return std::clamp(g_Config.m_ScMusicPlayerVisualizerStyle, 0, 4);
	}

	static int MusicPlayerVisualizerGrow()
	{
		return std::clamp(g_Config.m_ScMusicPlayerVisualizerMode, 0, 2);
	}

	// what a visualizer draws from: the levels from low to high frequencies with a color for each, and
	// the motion the waves and the pulse keep between frames, one value per band (bass, mids, treble)
	struct SMusicVisualizerFrame
	{
		CUIRect m_Rect;
		float m_PadX = 0.0f;
		const float *m_pLevels = nullptr;
		const ColorRGBA *m_pColors = nullptr;
		int m_NumBars = 0;
		ColorRGBA m_LineColor;
		float m_Alpha = 1.0f;
		float m_Scale = 1.0f;
		float m_PixelWidth = 1.0f;
		float m_Delta = 0.0f;
		float *m_pBandPhase = nullptr;
		float *m_pBandAverage = nullptr;
		float *m_pBandEnergy = nullptr;
		float *m_pBarHeight = nullptr;
		float *m_pBarAverage = nullptr;
	};

	static CUIRect VisualizerLane(const SMusicVisualizerFrame &Frame)
	{
		return {Frame.m_Rect.x + Frame.m_PadX, Frame.m_Rect.y, std::max(1.0f, Frame.m_Rect.w - Frame.m_PadX * 2.0f), Frame.m_Rect.h};
	}

	static float VisualizerLevel(const SMusicVisualizerFrame &Frame, int Index)
	{
		return std::clamp(Frame.m_pLevels[std::clamp(Index, 0, Frame.m_NumBars - 1)], 0.0f, 1.0f);
	}

	// A hit is the band's level rising above its slow average. The energy follows the level and the hits,
	// rising fast and falling slowly, so quiet parts calm down.
	static float UpdateBandEnergy(const SMusicVisualizerFrame &Frame, int Band, float &Hit)
	{
		const int From = Band * Frame.m_NumBars / 3, To = std::max(From + 1, (Band + 1) * Frame.m_NumBars / 3);
		float Level = 0.0f;
		for(int i = From; i < To; i++)
			Level += VisualizerLevel(Frame, i);
		Level /= (float)(To - From);
		float &Average = Frame.m_pBandAverage[Band];
		float &Energy = Frame.m_pBandEnergy[Band];
		Average += (Level - Average) * std::min(1.0f, Frame.m_Delta * 2.0f);
		Hit = std::clamp((Level - Average) * 1.6f, 0.0f, 1.0f);
		const float EnergyTarget = std::clamp(0.06f + 0.8f * Level + 0.6f * Hit, 0.0f, 1.0f);
		Energy += (EnergyTarget - Energy) * std::min(1.0f, Frame.m_Delta * (EnergyTarget > Energy ? 12.0f : 4.0f));
		return Energy;
	}

	// three waves for bass, mids and treble; they meet at both ends, which never move
	static void DrawVisualizerWaves(IGraphics *pGraphics, const SMusicVisualizerFrame &Frame)
	{
		struct SWave
		{
			int m_Band;
			float m_Cycles; // across the width
			float m_Speed; // phase, radians per second
			float m_AmpShare; // of the lane's half height
			float m_WidthPx; // line width in pixels at scale 1
			float m_Alpha;
		};
		static constexpr SWave s_aWaves[] = {
			{2, 4.6f, 4.5f, 0.6f, 1.3f, 0.45f}, // treble
			{1, 2.4f, 3.0f, 0.8f, 1.8f, 0.7f}, // mids
			{0, 1.25f, 2.0f, 1.0f, 2.5f, 1.0f}, // bass, drawn last so it is on top
		};
		const CUIRect Lane = VisualizerLane(Frame);
		const float MidY = Lane.y + Lane.h * 0.5f;
		const float MaxAmp = Lane.h * 0.44f;
		const int NumPoints = std::clamp((int)(Lane.w / std::max(Frame.m_PixelWidth, 0.0001f) / 2.0f), 16, 64);
		static std::vector<vec2> s_vPoints;
		static std::vector<float> s_vHalfWidths;
		for(const SWave &Wave : s_aWaves)
		{
			// the music drives the height and the flow: a hit makes the line jump and pushes it forward
			const int Band = Wave.m_Band;
			float Hit;
			const float Energy = UpdateBandEnergy(Frame, Band, Hit);
			Frame.m_pBandPhase[Band] = std::fmod(Frame.m_pBandPhase[Band] + Frame.m_Delta * Wave.m_Speed * (0.15f + 1.0f * Energy + 1.0f * Hit), 2.0f * pi * 64.0f);
			const float Phase = Frame.m_pBandPhase[Band];
			const float Amp = std::min(MaxAmp * Wave.m_AmpShare * Energy, Lane.h * 0.5f); // hits may not leave the lane
			const float HalfWidth = 0.5f * Wave.m_WidthPx * Frame.m_PixelWidth * std::max(1.0f, Frame.m_Scale);
			s_vPoints.resize(NumPoints + 1);
			s_vHalfWidths.resize(NumPoints + 1);
			for(int i = 0; i <= NumPoints; i++)
			{
				const float U = i / (float)NumPoints;
				// the envelope stays flat near the ends, so only the middle part waves
				const float Envelope = std::pow(std::sin(U * pi), 2.2f);
				const float Y = MidY + std::sin(U * Wave.m_Cycles * 2.0f * pi + Phase) * Amp * Envelope;
				s_vPoints[i] = vec2(Lane.x + U * Lane.w, Y);
				s_vHalfWidths[i] = HalfWidth * (0.55f + 0.45f * Envelope);
			}
			DrawSmoothPolyline(pGraphics, s_vPoints, s_vHalfWidths, Frame.m_LineColor.WithMultipliedAlpha(Wave.m_Alpha * Frame.m_Alpha), Frame.m_PixelWidth);
		}
	}

	// the top, or both edges in the middle, of a bar, column of dots or spectrum point of the given height
	static void VisualizerSpan(const CUIRect &Lane, float Height, float &Top, float &Bottom)
	{
		switch(MusicPlayerVisualizerGrow())
		{
		case VISUALIZER_GROW_CENTER:
			Top = Lane.y + (Lane.h - Height) * 0.5f;
			break;
		case VISUALIZER_GROW_UP:
			Top = Lane.y;
			break;
		default:
			Top = Lane.y + Lane.h - Height;
			break;
		}
		Bottom = Top + Height;
	}

	// Thin bars as wide as the gaps between them, on whole pixels, fading from the tip to the base. Each
	// bar pushes its level away from its own slow average, so hits shoot up, quiet parts drop low and a
	// steady sound does not leave the bars standing still at one height.
	static void DrawVisualizerBars(IGraphics *pGraphics, const SMusicVisualizerFrame &Frame)
	{
		const CUIRect Lane = VisualizerLane(Frame);
		const int Num = Frame.m_NumBars;
		const float Px = std::max(Frame.m_PixelWidth, 0.0001f);
		const auto Snap = [&](float Value) { return std::round(Value / Px) * Px; };
		const float BarW = std::max(Px, Snap(Lane.w / (Num * 2 - 1)));
		const float Gap = std::max(Px, Snap((Lane.w - BarW * Num) / std::max(1, Num - 1)));
		const float StartX = Snap(Lane.x + (Lane.w - (BarW * Num + Gap * (Num - 1))) * 0.5f);
		const bool Soft = IsSoftVisualizerRounding();
		const float Rounding = Soft ? BarW * 0.5f : std::min(Px, BarW * 0.25f);
		const float MaxH = Lane.h;
		const float MinH = std::min(MaxH, std::max(Lane.h * 0.08f, Soft ? BarW : Px));
		const float MidY = Lane.y + Lane.h * 0.5f;
		const int Grow = MusicPlayerVisualizerGrow();

		pGraphics->TextureClear();
		pGraphics->QuadsBegin();
		for(int i = 0; i < Num; i++)
		{
			const float Level = VisualizerLevel(Frame, i);
			float &Average = Frame.m_pBarAverage[i];
			Average += (Level - Average) * std::min(1.0f, Frame.m_Delta * 1.5f);
			const float Target = std::clamp(Level + (Level - Average) * 1.8f, 0.0f, 1.0f);
			float &Shown = Frame.m_pBarHeight[i];
			Shown += (Target - Shown) * std::min(1.0f, Frame.m_Delta * (Target > Shown ? 30.0f : 12.0f));

			const float H = std::max(MinH, Snap(MinH + (MaxH - MinH) * Shown));
			const float X = StartX + i * (BarW + Gap);
			const ColorRGBA Color = Frame.m_pColors[i];
			const ColorRGBA Tip = Color.WithMultipliedAlpha(Frame.m_Alpha);
			const ColorRGBA Base = Color.WithMultipliedAlpha(0.38f * Frame.m_Alpha);
			if(Grow == VISUALIZER_GROW_CENTER)
			{
				const float Half = Snap(H * 0.5f);
				pGraphics->DrawRectExt4(X, MidY - Half, BarW, Half, Tip, Tip, Base, Base, Rounding, IGraphics::CORNER_T);
				pGraphics->DrawRectExt4(X, MidY, BarW, Half, Base, Base, Tip, Tip, Rounding, IGraphics::CORNER_B);
			}
			else if(Grow == VISUALIZER_GROW_UP)
				pGraphics->DrawRectExt4(X, Lane.y, BarW, H, Base, Base, Tip, Tip, Rounding, IGraphics::CORNER_ALL);
			else
				pGraphics->DrawRectExt4(X, Lane.y + Lane.h - H, BarW, H, Tip, Tip, Base, Base, Rounding, IGraphics::CORNER_ALL);
		}
		pGraphics->QuadsEnd();
	}

	// a filled curve through the levels with a bright line on its edge
	static void DrawVisualizerSpectrum(IGraphics *pGraphics, const SMusicVisualizerFrame &Frame)
	{
		const CUIRect Lane = VisualizerLane(Frame);
		const int Num = Frame.m_NumBars;
		const int NumPoints = std::clamp((int)(Lane.w / std::max(Frame.m_PixelWidth, 0.0001f) / 2.0f), 16, 64);
		const int Grow = MusicPlayerVisualizerGrow();
		static std::vector<vec2> s_vTop, s_vBottom;
		static std::vector<float> s_vHalfWidths;
		static std::vector<ColorRGBA> s_vColors;
		s_vTop.resize(NumPoints + 1);
		s_vBottom.resize(NumPoints + 1);
		s_vHalfWidths.resize(NumPoints + 1);
		s_vColors.resize(NumPoints + 1);
		for(int i = 0; i <= NumPoints; i++)
		{
			const float U = i / (float)NumPoints;
			// smooth between the columns, and down to a sliver at both ends
			const float Position = U * (Num - 1);
			const int Index = std::min((int)Position, Num - 2);
			const float T = Position - Index;
			const float Smooth = (1.0f - std::cos(T * pi)) * 0.5f;
			const float Level = mix(VisualizerLevel(Frame, Index), VisualizerLevel(Frame, Index + 1), Smooth);
			const float Envelope = std::pow(std::sin(U * pi), 0.7f);
			const float Height = std::max(Frame.m_PixelWidth * 2.0f, Lane.h * (0.08f + 0.92f * Level) * Envelope);
			float Top, Bottom;
			VisualizerSpan(Lane, Height, Top, Bottom);
			const float X = Lane.x + U * Lane.w;
			s_vTop[i] = vec2(X, Top);
			s_vBottom[i] = vec2(X, Bottom);
			s_vHalfWidths[i] = 0.5f * 1.6f * Frame.m_PixelWidth * std::max(1.0f, Frame.m_Scale);
			s_vColors[i] = Frame.m_pColors[std::clamp((int)std::round(Position), 0, Num - 1)];
		}

		// the fill fades towards where the curve grows from
		const float EdgeAlpha = 0.55f * Frame.m_Alpha;
		const float BaseAlpha = (Grow == VISUALIZER_GROW_CENTER ? 0.55f : 0.06f) * Frame.m_Alpha;
		pGraphics->TextureClear();
		pGraphics->QuadsBegin();
		for(int i = 0; i < NumPoints; i++)
		{
			const ColorRGBA A = s_vColors[i], B = s_vColors[i + 1];
			const bool FromTop = Grow == VISUALIZER_GROW_UP;
			const ColorRGBA TopA = A.WithMultipliedAlpha(FromTop ? BaseAlpha : EdgeAlpha), TopB = B.WithMultipliedAlpha(FromTop ? BaseAlpha : EdgeAlpha);
			const ColorRGBA BottomA = A.WithMultipliedAlpha(FromTop ? EdgeAlpha : BaseAlpha), BottomB = B.WithMultipliedAlpha(FromTop ? EdgeAlpha : BaseAlpha);
			pGraphics->SetColor4(TopA, TopB, BottomA, BottomB);
			const IGraphics::CFreeformItem Item(s_vTop[i], s_vTop[i + 1], s_vBottom[i], s_vBottom[i + 1]);
			pGraphics->QuadsDrawFreeform(&Item, 1);
		}
		pGraphics->QuadsEnd();
		const ColorRGBA LineColor = Frame.m_LineColor.WithMultipliedAlpha(Frame.m_Alpha);
		if(Grow != VISUALIZER_GROW_UP)
			DrawSmoothPolyline(pGraphics, s_vTop, s_vHalfWidths, LineColor, Frame.m_PixelWidth);
		if(Grow != VISUALIZER_GROW_BOTTOM)
			DrawSmoothPolyline(pGraphics, s_vBottom, s_vHalfWidths, LineColor, Frame.m_PixelWidth);
	}

	// an LED meter: a column of dots for each level, the lit ones in its color
	static void DrawVisualizerDots(IGraphics *pGraphics, const SMusicVisualizerFrame &Frame)
	{
		const CUIRect Lane = VisualizerLane(Frame);
		const int Num = Frame.m_NumBars;
		const float ColumnW = Lane.w / Num;
		const int Rows = std::clamp((int)std::round(Lane.h / ColumnW), 3, 7);
		const float Cell = std::min(ColumnW, Lane.h / Rows);
		const float Dot = Cell * 0.7f;
		const float Rounding = IsSoftVisualizerRounding() ? Dot * 0.5f : Dot * 0.18f;
		const float StartX = Lane.x + (Lane.w - Num * Cell) * 0.5f;
		const float StartY = Lane.y + (Lane.h - Rows * Cell) * 0.5f;
		const int Grow = MusicPlayerVisualizerGrow();
		pGraphics->TextureClear();
		pGraphics->QuadsBegin();
		for(int i = 0; i < Num; i++)
		{
			const int Lit = std::clamp((int)std::round(VisualizerLevel(Frame, i) * Rows), 1, Rows);
			for(int Row = 0; Row < Rows; Row++)
			{
				bool On;
				if(Grow == VISUALIZER_GROW_UP)
					On = Row < Lit;
				else if(Grow == VISUALIZER_GROW_CENTER)
					On = std::abs(Row - (Rows - 1) * 0.5f) < Lit * 0.5f;
				else
					On = Row >= Rows - Lit;
				pGraphics->SetColor(Frame.m_pColors[i].WithMultipliedAlpha((On ? 1.0f : 0.16f) * Frame.m_Alpha));
				pGraphics->DrawRectExt(StartX + i * Cell + (Cell - Dot) * 0.5f, StartY + Row * Cell + (Cell - Dot) * 0.5f, Dot, Dot, Rounding, IGraphics::CORNER_ALL);
			}
		}
		pGraphics->QuadsEnd();
	}

	// three round lights for bass, mids and treble that swell with their band and glow on hits
	static void DrawVisualizerPulse(IGraphics *pGraphics, const SMusicVisualizerFrame &Frame)
	{
		const CUIRect Lane = VisualizerLane(Frame);
		const float Slot = Lane.w / 3.0f;
		const float MaxSize = std::min(Slot * 0.92f, Lane.h);
		for(int Band = 0; Band < 3; Band++)
		{
			float Hit;
			const float Energy = UpdateBandEnergy(Frame, Band, Hit);
			const ColorRGBA Color = Frame.m_pColors[std::clamp(Band * (Frame.m_NumBars - 1) / 2, 0, Frame.m_NumBars - 1)];
			const vec2 Center(Lane.x + Slot * (Band + 0.5f), Lane.y + Lane.h * 0.5f);
			const float Size = MaxSize * (0.32f + 0.5f * Energy);
			const float Glow = std::min(MaxSize, Size * (1.25f + 0.35f * Hit));
			const CUIRect GlowRect = {Center.x - Glow * 0.5f, Center.y - Glow * 0.5f, Glow, Glow};
			const CUIRect CoreRect = {Center.x - Size * 0.5f, Center.y - Size * 0.5f, Size, Size};
			DrawSmoothRoundedRect(pGraphics, GlowRect, Glow * 0.5f, Color.WithMultipliedAlpha((0.14f + 0.3f * Hit) * Frame.m_Alpha), Frame.m_PixelWidth);
			DrawSmoothRoundedRect(pGraphics, CoreRect, Size * 0.5f, Color.WithMultipliedAlpha(Frame.m_Alpha), Frame.m_PixelWidth);
		}
	}

	static void DrawVisualizer(IGraphics *pGraphics, const SMusicVisualizerFrame &Frame)
	{
		if(Frame.m_NumBars < 2 || Frame.m_Rect.w <= 0.0f || Frame.m_Rect.h <= 0.0f)
			return;
		switch(MusicPlayerVisualizerStyle())
		{
		case VISUALIZER_STYLE_BARS: DrawVisualizerBars(pGraphics, Frame); break;
		case VISUALIZER_STYLE_SPECTRUM: DrawVisualizerSpectrum(pGraphics, Frame); break;
		case VISUALIZER_STYLE_DOTS: DrawVisualizerDots(pGraphics, Frame); break;
		case VISUALIZER_STYLE_PULSE: DrawVisualizerPulse(pGraphics, Frame); break;
		default: DrawVisualizerWaves(pGraphics, Frame); break;
		}
	}

} // namespace

class CMusicPlayerArtDecodeJob : public IJob
{
	IGraphics *m_pGraphics;
	std::vector<unsigned char> m_vData;
	char m_aContextName[512];
	SMediaDecodedFrames m_DecodedFrames;
	bool m_Success = false;

protected:
	void Run() override
	{
		if(State() == IJob::STATE_ABORTED || m_vData.empty())
			return;

		m_Success = MediaDecoder::DecodeStaticImageCpu(m_pGraphics, m_vData.data(), m_vData.size(), m_aContextName, m_DecodedFrames, MUSIC_ART_MAX_DIMENSION);
		if(!m_Success)
		{
			SMediaDecodeLimits Limits;
			Limits.m_MaxDimension = MUSIC_ART_MAX_DIMENSION;
			Limits.m_MaxFrames = MUSIC_ART_MAX_FRAMES;
			Limits.m_MaxTotalBytes = 12ull * 1024ull * 1024ull;
			Limits.m_MaxAnimationDurationMs = 10000;
			Limits.m_DecodeAllFrames = true;
			m_Success = MediaDecoder::DecodeImageWithFfmpegCpu(m_pGraphics, m_vData.data(), m_vData.size(), m_aContextName, m_DecodedFrames, Limits);
		}

		if(State() == IJob::STATE_ABORTED)
		{
			m_Success = false;
			m_DecodedFrames.Free();
		}
	}

public:
	CMusicPlayerArtDecodeJob(IGraphics *pGraphics, const unsigned char *pData, size_t DataSize, const char *pContextName) :
		m_pGraphics(pGraphics)
	{
		Abortable(true);
		if(pData != nullptr && DataSize > 0)
			m_vData.assign(pData, pData + DataSize);
		str_copy(m_aContextName, pContextName ? pContextName : "", sizeof(m_aContextName));
	}

	~CMusicPlayerArtDecodeJob() override = default;

	bool Success() const { return m_Success; }
	SMediaDecodedFrames &DecodedFrames() { return m_DecodedFrames; }
};

	struct SVisualizerLevelInput
	{
		bool m_Valid = false;
		EMusicPlaybackState m_PlaybackState = EMusicPlaybackState::STOPPED;
		bool m_HasVisualizer = false;
		SixClientVisualizer::SVisualizerFrame m_Visualizer;
		int64_t m_DurationMs = 0;
		int64_t m_PositionMs = 0;
		std::string m_ServiceId;
		std::string m_Title;
		std::string m_Artist;
		int m_RequestedBars = 2;
		float m_TimeSeconds = 0.0f;
	};

	struct SVisualizerMotion
	{
		std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> m_aVelocity{};
		std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> m_aSmoothedTarget{};
		float m_LiveCeiling = 0.35f;
	};

	static void ApplyVisualizerMotion(std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> &aLevels, SVisualizerMotion &Motion, const std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> &aTarget, float Delta, float RiseHz, float FallHz)
	{
		constexpr float MAX_STEP = 1.0f / 240.0f;
		const int Steps = std::clamp((int)std::ceil(Delta / MAX_STEP), 1, 32);
		const float Step = Delta / Steps;
		for(int i = 0; i < MUSIC_PLAYER_MAX_VISUALIZER_BARS; ++i)
		{
			const float Target = std::clamp(aTarget[i], 0.0f, 1.0f);
			float Level = aLevels[i];
			float Velocity = Motion.m_aVelocity[i];
			for(int Sub = 0; Sub < Steps; ++Sub)
			{
				const float Omega = 2.0f * pi * (Target > Level ? RiseHz : FallHz);
				Velocity += (Omega * Omega * (Target - Level) - 2.0f * Omega * Velocity) * Step;
				Level += Velocity * Step;
			}
			aLevels[i] = std::clamp(Level, 0.0f, 1.0f);
			Motion.m_aVelocity[i] = Velocity;
		}
	}

	void AdvanceVisualizerLevels(std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> &aLevels, SVisualizerMotion &Motion, const SVisualizerLevelInput &Input, float Delta)
	{
		const int RequestedBars = std::clamp(Input.m_RequestedBars, 2, MUSIC_PLAYER_MAX_VISUALIZER_BARS);
		SNowPlayingSnapshot Snapshot;
		Snapshot.m_Valid = Input.m_Valid;
		Snapshot.m_PlaybackState = Input.m_PlaybackState;
		Snapshot.m_HasVisualizer = Input.m_HasVisualizer;
		Snapshot.m_Visualizer = Input.m_Visualizer;
		Snapshot.m_DurationMs = Input.m_DurationMs;
		Snapshot.m_PositionMs = Input.m_PositionMs;
		Snapshot.m_ServiceId = Input.m_ServiceId;
		Snapshot.m_Title = Input.m_Title;
		Snapshot.m_Artist = Input.m_Artist;

		std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> aTarget{};
		const bool Playing = Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING;
		const auto Status = Snapshot.m_HasVisualizer ? Snapshot.m_Visualizer.m_BackendStatus : SixClientVisualizer::EVisualizerBackendStatus::FALLBACK;
		if(Playing && Status == SixClientVisualizer::EVisualizerBackendStatus::LIVE)
		{
			std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> aRaw{};
			SixClientVisualizer::BuildRenderBars(Snapshot.m_Visualizer, aRaw.data(), RequestedBars);
			float Loudest = 0.0f;
			for(int i = 0; i < RequestedBars; ++i)
				Loudest = std::max(Loudest, aRaw[i]);
			const float CeilingRate = Loudest > Motion.m_LiveCeiling ? 3.0f : 0.35f;
			Motion.m_LiveCeiling += (Loudest - Motion.m_LiveCeiling) * (1.0f - std::exp(-Delta * CeilingRate));
			Motion.m_LiveCeiling = std::max(Motion.m_LiveCeiling, 0.08f);
			const float TargetBlend = 1.0f - std::exp(-Delta * 14.0f);
			for(int i = 0; i < RequestedBars; ++i)
			{
				const float Prev = i > 0 ? aRaw[i - 1] : aRaw[i];
				const float Next = i + 1 < RequestedBars ? aRaw[i + 1] : aRaw[i];
				const float Shaped = Prev * 0.16f + aRaw[i] * 0.68f + Next * 0.16f;
				const float Normalized = std::pow(std::clamp(Shaped / Motion.m_LiveCeiling * 0.92f, 0.0f, 1.0f), 0.85f);
				Motion.m_aSmoothedTarget[i] += (Normalized - Motion.m_aSmoothedTarget[i]) * TargetBlend;
				aTarget[i] = Motion.m_aSmoothedTarget[i];
			}
			ApplyVisualizerMotion(aLevels, Motion, aTarget, Delta, 4.2f, 2.4f);
			return;
		}

		if(Status == SixClientVisualizer::EVisualizerBackendStatus::CONNECTING || Status == SixClientVisualizer::EVisualizerBackendStatus::SILENT)
		{
			aTarget.fill(0.04f);
			Motion.m_aSmoothedTarget.fill(0.04f);
			ApplyVisualizerMotion(aLevels, Motion, aTarget, Delta, 2.0f, 1.2f);
			return;
		}

		if(!Playing)
		{
			for(int i = 0; i < RequestedBars; ++i)
				aTarget[i] = 0.14f + 0.08f * (0.5f + 0.5f * std::sin(Input.m_TimeSeconds * 1.6f - i * 0.75f));
			ApplyVisualizerMotion(aLevels, Motion, aTarget, Delta, 1.2f, 1.0f);
			return;
		}

		const float PositionSeconds = Input.m_PositionMs > 0 ? Input.m_PositionMs / 1000.0f : Input.m_TimeSeconds;
		for(int i = 0; i < RequestedBars; ++i)
			aTarget[i] = VisualizerBarTargetLevel(Snapshot, Input.m_TimeSeconds, PositionSeconds, i, RequestedBars);
		ApplyVisualizerMotion(aLevels, Motion, aTarget, Delta, 3.6f, 2.2f);
	}

	class CVisualizerLevelThread
	{
	public:
		CVisualizerLevelThread()
		{
			m_aLevels.fill(0.18f);
			m_aPublished.fill(0.18f);
			m_PublishSeq.store(0, std::memory_order_relaxed);
			m_LastStep = std::chrono::steady_clock::now();
			m_Thread = std::thread([this]() { ThreadMain(); });
		}

		~CVisualizerLevelThread()
		{
			Stop();
		}

		void Stop()
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				if(m_Shutdown)
					return;
				m_Shutdown = true;
			}
			m_Cv.notify_one();
			if(m_Thread.joinable())
				m_Thread.join();
		}

		void Reset()
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				if(m_Shutdown)
					return;
				// The worker publishes the reset levels: the seqlock only allows one writer
				m_Reset = true;
			}
			m_Cv.notify_one();
		}

		void Submit(SVisualizerLevelInput Input)
		{
			{
				std::lock_guard<std::mutex> Lock(m_Mutex);
				if(m_Shutdown)
					return;
				m_Input = std::move(Input);
				m_HasInput = true;
			}
			m_Cv.notify_one();
		}

		std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> Levels() const
		{
			std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> Result{};
			uint32_t Seq1 = 0;
			uint32_t Seq2 = 0;
			do
			{
				Seq1 = m_PublishSeq.load(std::memory_order_acquire);
				int Spins = 0;
				while(Seq1 & 1)
				{
					if(++Spins > 32)
					{
						std::this_thread::yield();
						break;
					}
#if defined(_MSC_VER)
					_mm_pause();
#elif defined(__x86_64__) || defined(__i386__)
					__builtin_ia32_pause();
#else
					std::atomic_thread_fence(std::memory_order_relaxed);
#endif
					Seq1 = m_PublishSeq.load(std::memory_order_acquire);
				}
				Result = m_aPublished;
				std::atomic_thread_fence(std::memory_order_acquire);
				Seq2 = m_PublishSeq.load(std::memory_order_relaxed);
			} while(Seq1 != Seq2);
			return Result;
		}

	private:
		void PublishLevels(const std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> &Levels)
		{
			m_PublishSeq.fetch_add(1, std::memory_order_acq_rel);
			m_aPublished = Levels;
			m_PublishSeq.fetch_add(1, std::memory_order_release);
		}

		void ThreadMain()
		{
			while(true)
			{
				SVisualizerLevelInput Input;
				bool HasInput = false;
				bool Reset = false;
				{
					std::unique_lock<std::mutex> Lock(m_Mutex);
					m_Cv.wait(Lock, [&]() { return m_Shutdown || m_HasInput || m_Reset; });
					if(m_Shutdown)
						break;
					Reset = m_Reset;
					m_Reset = false;
					HasInput = m_HasInput;
					if(HasInput)
						Input = std::move(m_Input);
					m_HasInput = false;
				}

				const auto Now = std::chrono::steady_clock::now();
				float Delta = std::chrono::duration<float>(Now - m_LastStep).count();
				m_LastStep = Now;
				Delta = std::clamp(Delta, 0.0f, 0.1f);

				if(Reset)
				{
					m_aLevels.fill(0.18f);
					m_Motion = SVisualizerMotion();
				}
				if(HasInput)
					AdvanceVisualizerLevels(m_aLevels, m_Motion, Input, Delta);

				PublishLevels(m_aLevels);
			}
		}

		std::thread m_Thread;
		mutable std::mutex m_Mutex;
		std::condition_variable m_Cv;
		bool m_Shutdown = false;
		bool m_HasInput = false;
		bool m_Reset = false;
		SVisualizerLevelInput m_Input;
		std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> m_aLevels{};
		SVisualizerMotion m_Motion;

		mutable std::atomic<uint32_t> m_PublishSeq{0};
		std::array<float, MUSIC_PLAYER_MAX_VISUALIZER_BARS> m_aPublished{};
		std::chrono::steady_clock::time_point m_LastStep{};
	};

// A one-line HUD text kept in a text container while its text, size and color stay the same
struct SCachedHudText
{
	ITextRender *m_pTextRender = nullptr;
	STextContainerIndex m_Container;
	std::string m_Text;
	float m_FontSize = 0.0f;
	ColorRGBA m_Color;

	void Reset()
	{
		if(m_pTextRender)
			m_pTextRender->DeleteTextContainer(m_Container);
		m_Text.clear();
	}

	void Draw(ITextRender *pTextRender, float X, float Y, float FontSize, const char *pText)
	{
		m_pTextRender = pTextRender;
		const ColorRGBA Color = pTextRender->GetTextColor();
		if(!m_Container.Valid() || m_FontSize != FontSize || m_Color != Color || str_comp(m_Text.c_str(), pText) != 0)
		{
			pTextRender->DeleteTextContainer(m_Container);
			m_Text = pText;
			m_FontSize = FontSize;
			m_Color = Color;
			CTextCursor Cursor;
			Cursor.m_FontSize = FontSize;
			pTextRender->CreateTextContainer(m_Container, &Cursor, pText);
		}
		if(m_Container.Valid())
			pTextRender->RenderTextContainer(m_Container, pTextRender->DefaultTextColor(), pTextRender->DefaultTextOutlineColor(), X, Y);
	}
};

class CMusicPlayer::CImpl
{
public:
	static constexpr int VISUALIZER_BARS = MUSIC_PLAYER_MAX_VISUALIZER_BARS;

	std::unique_ptr<IMusicPlaybackProvider> m_pProvider;
	std::unique_ptr<SixClientVisualizer::CRealtimeMusicVisualizer> m_pVisualizer;
	std::unique_ptr<CVisualizerLevelThread> m_pLevelThread;
	SNowPlayingSnapshot m_Snapshot;
	SixClientVisualizer::SVisualizerFrame m_VisualizerData;
	int64_t m_LastSnapshotTick = 0;
	int64_t m_LastPollTick = 0;
	int64_t m_LastVisualizerPollTick = 0;
	float m_ExpandAnim = 0.0f;
	float m_HoverAnim = 0.0f;
	float m_VisualPositionMs = 0.0f;
	std::string m_VisualTrackKey;
	std::string m_PlaybackTrackKey;
	int64_t m_PlaybackAnchorPositionMs = 0;
	int64_t m_PlaybackAnchorTick = 0;
	int64_t m_LastRawSnapshotPositionMs = -1;
	EMusicPlaybackState m_PlaybackAnchorState = EMusicPlaybackState::STOPPED;
	// after play or pause is pressed the button and the time show the new state at once, until the
	// player reports it or a few seconds pass
	int m_PendingPlaying = -1;
	int64_t m_PendingPlayingUntil = 0;
	std::string m_LastArtKey;
	std::string m_LoadedArtTrackKey;
	std::string m_ArtRetryKey;
	int m_ArtRetryCount = 0;
	int64_t m_ArtRetryTick = 0;
	std::shared_ptr<IHttpRequest> m_pArtRequest;
	std::shared_ptr<CMusicPlayerArtDecodeJob> m_pArtDecodeJob;
	std::optional<SMediaDecodedFrames> m_OptArtDecodedFrames;
	int m_ArtUploadIndex = 0;
	std::vector<SMediaFrame> m_vArtFrames;
	bool m_ArtAnimated = false;
	int m_ArtWidth = 0;
	int m_ArtHeight = 0;
	int64_t m_ArtAnimationStart = 0;
	float m_CompactTextSlotWidthAnim = 0.0f;
	int64_t m_TrackChangedAt = 0; // the title shows for a few seconds after a track change, then the pill closes
	// the wave visualizer (bass, mids, treble): flow phase, slow level average and the energy that drives the height
	float m_aWavePhase[3] = {};
	float m_aWaveAverage[3] = {};
	float m_aWaveEnergy[3] = {};
	// 667client: the bars visualizer: shown height and slow average level of each column
	float m_aBarHeight[VISUALIZER_BARS] = {};
	float m_aBarAverage[VISUALIZER_BARS] = {};
	float m_LyricsTimerWidthAnim = 0.0f;
	float m_LyricsTimerHeightAnim = 0.0f;
	CMusicPlayer::SHudReservation m_HudReservation;
	SMusicPlayerPalette m_Palette = DefaultMusicPlayerPalette();
	ColorRGBA m_Accent = DefaultMusicPlayerAccent();
	SArtworkColorAnalysis m_LastArtAnalysis;
	ColorRGBA m_CoverTint = ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f);
	std::array<ColorRGBA, COVER_BAR_TINT_CELLS> m_aCoverBarTint{};
	std::array<ColorRGBA, COVER_BAR_TINT_CELLS> m_aVisualizerBarColors{};
	int m_CoverTintBarCount = 0;
	bool m_HasCoverTint = false;
	bool m_HasCoverBarTint = false;
	bool m_VisualizerBarColorsInitialized = false;
	int m_LastAppliedColorMode = -1;
	unsigned m_LastAppliedStaticColor = 0;
	float m_LayoutHudWidth = -1.0f;
	int m_LayoutWindowWidth = -1;
	float m_LayoutTextScale = -1.0f;
	HudLayout::SModuleLayout m_LayoutResolved{};
	bool m_LayoutHadOverride = false;
	int64_t m_LayoutTick = 0;
	bool m_DebugLastProviderValid = false;
	std::string m_DebugLastProviderTrackKey;
	EMusicPlaybackState m_DebugLastProviderPlaybackState = EMusicPlaybackState::STOPPED;
	SixClientVisualizer::EVisualizerBackendStatus m_DebugLastVisualizerBackendStatus = SixClientVisualizer::EVisualizerBackendStatus::FALLBACK;
	bool m_DebugLastVisualizerSignal = false;
	int64_t m_DebugNextVisualizerVerboseTick = 0;
	std::string m_DebugLastRenderPath;
	int64_t m_DebugNextRenderVerboseTick = 0;
	CMusicPlayerLyrics m_Lyrics;
	SCachedHudText m_TitleText;
	SCachedHudText m_TimerText;
	IGraphics::CTextureHandle m_LogoTexture;
	bool m_LogoLoadAttempted = false;

	CImpl()
	{
		m_aCoverBarTint.fill(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		m_aVisualizerBarColors.fill(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		m_VisualizerData.m_IsPassiveFallback = true;
		m_VisualizerData.m_BackendStatus = SixClientVisualizer::EVisualizerBackendStatus::FALLBACK;
	}

	void EnsureBackgroundServices()
	{
		if(!m_pProvider)
		{
#if defined(CONF_PLATFORM_LINUX)
#if SC_MUSICPLAYER_HAS_DBUS
			m_pProvider = std::make_unique<CThreadedNowPlayingProvider>(std::make_unique<CLinuxNowPlayingProvider>());
#else
			m_pProvider = std::make_unique<CNullNowPlayingProvider>();
#endif
#elif defined(CONF_FAMILY_WINDOWS) && SC_MUSICPLAYER_HAS_WINRT
			m_pProvider = std::make_unique<CWindowsNowPlayingProvider>();
#elif defined(CONF_PLATFORM_MACOS)
			m_pProvider = std::make_unique<CMacNowPlayingProvider>();
#else
			m_pProvider = std::make_unique<CNullNowPlayingProvider>();
#endif
		}
		if(!m_pVisualizer)
			m_pVisualizer = std::make_unique<SixClientVisualizer::CRealtimeMusicVisualizer>();
		if(!m_pLevelThread)
			m_pLevelThread = std::make_unique<CVisualizerLevelThread>();
	}

	void StopBackgroundServices()
	{
		if(m_pLevelThread)
		{
			m_pLevelThread->Stop();
			m_pLevelThread.reset();
		}
		m_pProvider.reset();
		m_pVisualizer.reset();
		m_VisualizerData = SixClientVisualizer::SVisualizerFrame();
		m_VisualizerData.m_IsPassiveFallback = true;
		m_VisualizerData.m_BackendStatus = SixClientVisualizer::EVisualizerBackendStatus::FALLBACK;
		m_LastPollTick = 0;
		m_LastVisualizerPollTick = 0;
	}

	void ResetHudState()
	{
		m_ExpandAnim = 0.0f;
		m_HoverAnim = 0.0f;
		m_VisualPositionMs = 0.0f;
		m_VisualTrackKey.clear();
		if(m_pLevelThread)
			m_pLevelThread->Reset();
		m_CompactTextSlotWidthAnim = 0.0f;
		m_LyricsTimerWidthAnim = 0.0f;
		m_LyricsTimerHeightAnim = 0.0f;
		m_HudReservation = CMusicPlayer::SHudReservation();
		m_DebugLastRenderPath.clear();
		m_DebugNextRenderVerboseTick = 0;
		m_Lyrics.ClearActiveTrack();
	}

	void ResetPlaybackAnchor()
	{
		m_PlaybackTrackKey.clear();
		m_PlaybackAnchorPositionMs = 0;
		m_PlaybackAnchorTick = 0;
		m_LastRawSnapshotPositionMs = -1;
		m_PlaybackAnchorState = EMusicPlaybackState::STOPPED;
		m_VisualTrackKey.clear();
		m_VisualPositionMs = 0.0f;
	}

	void DebugLogProviderSnapshot(const SNowPlayingSnapshot &Snapshot)
	{
		if(!MusicPlayerDebugEnabled(1))
			return;

		const std::string TrackKey = Snapshot.m_Valid ? BuildSnapshotTrackKey(Snapshot) : std::string();
		const bool Changed =
			Snapshot.m_Valid != m_DebugLastProviderValid ||
			(Snapshot.m_Valid && (TrackKey != m_DebugLastProviderTrackKey || Snapshot.m_PlaybackState != m_DebugLastProviderPlaybackState));
		if(Changed)
		{
			if(Snapshot.m_Valid)
			{
				MusicPlayerDebugLog(1, "provider", "snapshot valid: service='%s' title='%s' artist='%s' state=%s visualizer=%d",
					Snapshot.m_ServiceId.c_str(), Snapshot.m_Title.c_str(), Snapshot.m_Artist.c_str(),
					MusicPlaybackStateName(Snapshot.m_PlaybackState), Snapshot.m_HasVisualizer ? 1 : 0);
			}
			else
			{
				MusicPlayerDebugLog(1, "provider", "snapshot invalid");
			}
		}
		m_DebugLastProviderValid = Snapshot.m_Valid;
		m_DebugLastProviderTrackKey = TrackKey;
		m_DebugLastProviderPlaybackState = Snapshot.m_PlaybackState;
	}

	void DebugLogProviderPollFailure(bool UsedGrace) const
	{
		MusicPlayerDebugLog(1, "provider", "poll failed: stale_snapshot_grace=%d snapshot_valid=%d",
			UsedGrace ? 1 : 0, m_Snapshot.m_Valid ? 1 : 0);
	}

	void DebugLogVisualizerState(const char *pSource)
	{
		if(!MusicPlayerDebugEnabled(1))
			return;

		const bool StateChanged =
			m_VisualizerData.m_BackendStatus != m_DebugLastVisualizerBackendStatus ||
			m_VisualizerData.m_HasRealtimeSignal != m_DebugLastVisualizerSignal;
		if(StateChanged)
		{
			MusicPlayerDebugLog(1, "visualizer", "%s: backend=%s signal=%d passive=%d peak=%.4f rms=%.4f bins=%s",
				pSource,
				SixClientVisualizer::VisualizerBackendStatusName(m_VisualizerData.m_BackendStatus),
				m_VisualizerData.m_HasRealtimeSignal ? 1 : 0,
				m_VisualizerData.m_IsPassiveFallback ? 1 : 0,
				m_VisualizerData.m_Peak,
				m_VisualizerData.m_Rms,
				MusicVisualizerBinsSummary(m_VisualizerData).c_str());
		}
		if(MusicPlayerDebugEnabled(2) && time_get() >= m_DebugNextVisualizerVerboseTick)
		{
			m_DebugNextVisualizerVerboseTick = time_get() + time_freq();
			MusicPlayerDebugLog(2, "visualizer", "%s periodic: backend=%s signal=%d peak=%.4f rms=%.4f bins=%s",
				pSource,
				SixClientVisualizer::VisualizerBackendStatusName(m_VisualizerData.m_BackendStatus),
				m_VisualizerData.m_HasRealtimeSignal ? 1 : 0,
				m_VisualizerData.m_Peak,
				m_VisualizerData.m_Rms,
				MusicVisualizerBinsSummary(m_VisualizerData).c_str());
		}

		m_DebugLastVisualizerBackendStatus = m_VisualizerData.m_BackendStatus;
		m_DebugLastVisualizerSignal = m_VisualizerData.m_HasRealtimeSignal;
	}

	void DebugLogRenderDecision(const char *pPath, const SNowPlayingSnapshot &Snapshot)
	{
		if(!MusicPlayerDebugEnabled(1))
			return;

		const bool Changed = m_DebugLastRenderPath != pPath;
		if(Changed)
		{
			MusicPlayerDebugLog(1, "render", "path=%s playback=%s has_music=%d backend=%s signal=%d",
				pPath,
				MusicPlaybackStateName(Snapshot.m_PlaybackState),
				Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING ? 1 : 0,
				SixClientVisualizer::VisualizerBackendStatusName(Snapshot.m_Visualizer.m_BackendStatus),
				Snapshot.m_Visualizer.m_HasRealtimeSignal ? 1 : 0);
			m_DebugLastRenderPath = pPath;
		}
		if(MusicPlayerDebugEnabled(2) && time_get() >= m_DebugNextRenderVerboseTick)
		{
			m_DebugNextRenderVerboseTick = time_get() + time_freq();
			MusicPlayerDebugLog(2, "render", "path=%s playback=%s peak=%.4f rms=%.4f",
				pPath,
				MusicPlaybackStateName(Snapshot.m_PlaybackState),
				Snapshot.m_Visualizer.m_Peak,
				Snapshot.m_Visualizer.m_Rms);
		}
	}

	void ClearCoverVisualizerTints()
	{
		m_CoverTint = ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f);
		m_aCoverBarTint.fill(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		m_aVisualizerBarColors.fill(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		m_CoverTintBarCount = 0;
		m_HasCoverTint = false;
		m_HasCoverBarTint = false;
		m_VisualizerBarColorsInitialized = false;
	}

	void ApplyCoverVisualizerTints(const CImageInfo &Image)
	{
		const SCoverTintResult Result = ExtractCoverTints(Image, MUSIC_PLAYER_MAX_VISUALIZER_BARS);
		m_CoverTint = Result.m_CoverTint;
		m_aCoverBarTint = Result.m_aBarTint;
		m_CoverTintBarCount = Result.m_BarCount;
		m_HasCoverTint = Result.m_HasCoverTint;
		m_HasCoverBarTint = Result.m_HasBarTint;
		m_VisualizerBarColorsInitialized = false;
	}

	const std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &UpdateVisualizerBarColors(int BarCount, float FrameTime, bool UseCoverColor)
	{
		BarCount = std::clamp(BarCount, 1, VISUALIZER_BARS);
		std::array<ColorRGBA, COVER_BAR_TINT_CELLS> aTargetColors{};
		BuildVisualizerBarColors(
			UseCoverColor,
			m_HasCoverBarTint,
			m_HasCoverTint,
			BarCount,
			std::max(1, m_CoverTintBarCount),
			m_aCoverBarTint,
			m_CoverTint,
			aTargetColors);

		if(!m_VisualizerBarColorsInitialized)
		{
			m_aVisualizerBarColors = aTargetColors;
			m_VisualizerBarColorsInitialized = true;
			return m_aVisualizerBarColors;
		}

		const float Blend = 1.0f - std::exp(-FrameTime * 4.0f);
		for(size_t i = 0; i < m_aVisualizerBarColors.size(); ++i)
			m_aVisualizerBarColors[i] = MixColor(m_aVisualizerBarColors[i], aTargetColors[i], Blend);
		return m_aVisualizerBarColors;
	}

	void EnsureLogoTexture(IGraphics *pGraphics)
	{
		if(m_LogoLoadAttempted || pGraphics == nullptr)
			return;
		m_LogoLoadAttempted = true;
		m_LogoTexture = pGraphics->LoadTexture("667Client/icon.png", IStorage::TYPE_ALL);
	}

	void ResetLogoTexture(IGraphics *pGraphics)
	{
		if(pGraphics != nullptr && m_LogoTexture.IsValid())
			pGraphics->UnloadTexture(&m_LogoTexture);
		m_LogoTexture = IGraphics::CTextureHandle();
		m_LogoLoadAttempted = false;
	}

	void ResetArtwork(IGraphics *pGraphics)
	{
		if(m_pArtRequest)
		{
			m_pArtRequest->Abort();
			m_pArtRequest.reset();
		}
		if(m_pArtDecodeJob)
		{
			m_pArtDecodeJob->Abort();
			m_pArtDecodeJob = nullptr;
		}
		m_OptArtDecodedFrames.reset();
		m_ArtUploadIndex = 0;
		m_LastArtKey.clear();
		m_LoadedArtTrackKey.clear();
		m_ArtRetryKey.clear();
		m_ArtRetryCount = 0;
		m_ArtRetryTick = 0;
		MediaDecoder::UnloadFrames(pGraphics, m_vArtFrames);
		m_ArtAnimated = false;
		m_ArtWidth = 0;
		m_ArtHeight = 0;
		m_ArtAnimationStart = 0;
		m_LastArtAnalysis = SArtworkColorAnalysis();
		ClearCoverVisualizerTints();
		m_Palette = DefaultMusicPlayerPalette();
		m_Accent = DefaultMusicPlayerAccent();
	}

	void RefreshPaletteForConfig()
	{
		if(m_LastArtAnalysis.m_Valid)
		{
			m_Accent = SelectMusicPlayerAccent(m_LastArtAnalysis);
			m_Palette = BuildPaletteFromAccent(m_Accent);
		}
		else
		{
			m_Accent = DefaultMusicPlayerAccent();
			m_Palette = DefaultMusicPlayerPalette();
		}
	}

	void Reset(IGraphics *pGraphics)
	{
		m_Snapshot = SNowPlayingSnapshot();
		m_VisualizerData = SixClientVisualizer::SVisualizerFrame();
		m_LastSnapshotTick = 0;
		m_LastPollTick = 0;
		m_LastVisualizerPollTick = 0;
		ResetHudState();
		ResetPlaybackAnchor();
		ResetArtwork(pGraphics);
		m_Lyrics.Reset();
		ResetTextCaches();
	}

	void ResetTextCaches()
	{
		m_Lyrics.ResetTextCache();
		m_TitleText.Reset();
		m_TimerText.Reset();
	}

	void Shutdown(IGraphics *pGraphics)
	{
		StopBackgroundServices();
		Reset(pGraphics);
		ResetLogoTexture(pGraphics);
	}

	void StartArtDecode(CMusicPlayer *pOwner, const unsigned char *pData, size_t DataSize, const char *pContextName)
	{
		if(pOwner == nullptr || pData == nullptr || DataSize == 0)
			return;

		if(m_pArtDecodeJob)
		{
			m_pArtDecodeJob->Abort();
			m_pArtDecodeJob = nullptr;
		}
		m_OptArtDecodedFrames.reset();
		m_ArtUploadIndex = 0;

		m_pArtDecodeJob = std::make_shared<CMusicPlayerArtDecodeJob>(pOwner->Graphics(), pData, DataSize, pContextName);
		pOwner->Engine()->AddJob(m_pArtDecodeJob);
	}

	void UpdateArtDecodeAndUpload(CMusicPlayer *pOwner)
	{
		if(pOwner == nullptr)
			return;

		if(m_pArtDecodeJob && m_pArtDecodeJob->Done())
		{
			if(m_pArtDecodeJob->State() == IJob::STATE_DONE && m_pArtDecodeJob->Success() && !m_pArtDecodeJob->DecodedFrames().Empty())
			{
				const int Width = m_pArtDecodeJob->DecodedFrames().m_Width;
				const int Height = m_pArtDecodeJob->DecodedFrames().m_Height;
				m_OptArtDecodedFrames.emplace(std::move(m_pArtDecodeJob->DecodedFrames()));
				m_ArtUploadIndex = 0;
				m_ArtWidth = Width;
				m_ArtHeight = Height;
				m_ArtAnimated = false;
				m_ArtAnimationStart = 0;

				if(!m_OptArtDecodedFrames->m_vFrames.empty())
				{
					const CImageInfo &ArtImage = m_OptArtDecodedFrames->m_vFrames.front().m_Image;
					const SArtworkColorAnalysis Analysis = AnalyzeArtworkBaseColor(ArtImage);
					m_LastArtAnalysis = Analysis;
					m_Accent = SelectMusicPlayerAccent(Analysis);
					m_Palette = BuildPaletteFromAccent(m_Accent);
					ApplyCoverVisualizerTints(ArtImage);
				}
				else
				{
					m_LastArtAnalysis = SArtworkColorAnalysis();
					ClearCoverVisualizerTints();
					m_Palette = DefaultMusicPlayerPalette();
					m_Accent = DefaultMusicPlayerAccent();
				}
			}
			else
			{
				m_OptArtDecodedFrames.reset();
				m_ArtUploadIndex = 0;
				m_ArtWidth = 0;
				m_ArtHeight = 0;
				m_ArtAnimated = false;
				m_ArtAnimationStart = 0;
				m_LastArtAnalysis = SArtworkColorAnalysis();
				ClearCoverVisualizerTints();
				m_Palette = DefaultMusicPlayerPalette();
				m_Accent = DefaultMusicPlayerAccent();
				MediaDecoder::UnloadFrames(pOwner->Graphics(), m_vArtFrames);
			}
			m_pArtDecodeJob = nullptr;
		}

		if(!m_OptArtDecodedFrames.has_value())
			return;

		SMediaDecodedFrames &DecodedFrames = *m_OptArtDecodedFrames;
		if(DecodedFrames.m_vFrames.empty())
		{
			m_OptArtDecodedFrames.reset();
			m_ArtUploadIndex = 0;
			return;
		}

		const int64_t UploadStart = time_get();
		int UploadedThisFrame = 0;
		while(m_ArtUploadIndex < (int)DecodedFrames.m_vFrames.size())
		{
			if(UploadedThisFrame >= MUSIC_ART_MAX_TEXTURE_UPLOADS_PER_FRAME)
				break;

			const int64_t ElapsedUs = ((time_get() - UploadStart) * 1000000) / time_freq();
			if(ElapsedUs >= MUSIC_ART_TEXTURE_UPLOAD_BUDGET_US)
				break;

			SMediaRawFrame &RawFrame = DecodedFrames.m_vFrames[m_ArtUploadIndex];
			SMediaFrame Frame;
			Frame.m_DurationMs = RawFrame.m_DurationMs;
			Frame.m_Texture = pOwner->Graphics()->LoadTextureRawMove(RawFrame.m_Image, 0, "music_player_art");
			if(!Frame.m_Texture.IsValid())
			{
				m_OptArtDecodedFrames.reset();
				m_ArtUploadIndex = 0;
				MediaDecoder::UnloadFrames(pOwner->Graphics(), m_vArtFrames);
				m_ArtAnimated = false;
				m_ArtAnimationStart = 0;
				m_ArtWidth = 0;
				m_ArtHeight = 0;
				m_LastArtAnalysis = SArtworkColorAnalysis();
				ClearCoverVisualizerTints();
				m_Palette = DefaultMusicPlayerPalette();
				m_Accent = DefaultMusicPlayerAccent();
				return;
			}
			m_vArtFrames.push_back(Frame);
			m_ArtUploadIndex++;
			UploadedThisFrame++;
		}

		const bool Finished = m_ArtUploadIndex >= (int)DecodedFrames.m_vFrames.size();
		if(!Finished)
			return;

		m_OptArtDecodedFrames.reset();
		m_ArtUploadIndex = 0;
		m_ArtAnimated = m_vArtFrames.size() > 1;
		m_ArtAnimationStart = m_ArtAnimated ? time_get() : 0;
		m_LoadedArtTrackKey = BuildSnapshotTrackKey(m_Snapshot);
	}

	static bool ArtIsLoadable(const SMusicArt &Art)
	{
		if(Art.m_Type == SMusicArt::EType::BYTES)
			return !Art.m_vBytes.empty();
		if(Art.m_Type == SMusicArt::EType::URL)
			return !Art.m_Url.empty();
		return false;
	}

	void ClearLoadedArtwork(CMusicPlayer *pOwner)
	{
		if(m_pArtRequest)
		{
			m_pArtRequest->Abort();
			m_pArtRequest.reset();
		}
		if(m_pArtDecodeJob)
		{
			m_pArtDecodeJob->Abort();
			m_pArtDecodeJob = nullptr;
		}
		m_OptArtDecodedFrames.reset();
		m_ArtUploadIndex = 0;
		MediaDecoder::UnloadFrames(pOwner->Graphics(), m_vArtFrames);
		m_ArtAnimated = false;
		m_ArtWidth = 0;
		m_ArtHeight = 0;
		m_ArtAnimationStart = 0;
		m_LoadedArtTrackKey.clear();
		m_LastArtAnalysis = SArtworkColorAnalysis();
		ClearCoverVisualizerTints();
		m_Palette = DefaultMusicPlayerPalette();
		m_Accent = DefaultMusicPlayerAccent();
	}

	void BeginArtLoad(CMusicPlayer *pOwner)
	{
		if(m_Snapshot.m_Art.m_Key == m_LastArtKey)
			return;

		if(!ArtIsLoadable(m_Snapshot.m_Art))
		{
			if(!m_vArtFrames.empty() && m_LoadedArtTrackKey == BuildSnapshotTrackKey(m_Snapshot))
				return;
			ClearLoadedArtwork(pOwner);
			m_LastArtKey = m_Snapshot.m_Art.m_Key;
			return;
		}

		ClearLoadedArtwork(pOwner);
		m_LastArtKey = m_Snapshot.m_Art.m_Key;
		if(m_ArtRetryKey != m_LastArtKey)
		{
			m_ArtRetryKey = m_LastArtKey;
			m_ArtRetryCount = 0;
			m_ArtRetryTick = 0;
		}

		if(m_Snapshot.m_Art.m_Type == SMusicArt::EType::BYTES)
		{
			StartArtDecode(pOwner, m_Snapshot.m_Art.m_vBytes.data(), m_Snapshot.m_Art.m_vBytes.size(), "music_player_art_bytes");
			return;
		}

		if(IsUrlScheme(m_Snapshot.m_Art.m_Url, "file://"))
		{
			void *pFileData = nullptr;
			unsigned FileSize = 0;
			const std::string Path = FileUrlToPath(m_Snapshot.m_Art.m_Url);
			if(pOwner->Storage()->ReadFile(Path.c_str(), IStorage::TYPE_ABSOLUTE, &pFileData, &FileSize))
			{
				StartArtDecode(pOwner, static_cast<unsigned char *>(pFileData), FileSize, Path.c_str());
				free(pFileData);
			}
			return;
		}

		if(!IsUrlScheme(m_Snapshot.m_Art.m_Url, "https://") && !IsUrlScheme(m_Snapshot.m_Art.m_Url, "http://"))
			return;

		m_pArtRequest = HttpGet(m_Snapshot.m_Art.m_Url.c_str());
		m_pArtRequest->Timeout(CTimeout{4000, 12000, 500, 8});
		m_pArtRequest->MaxResponseSize(8 * 1024 * 1024);
		m_pArtRequest->HeaderString("User-Agent", "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.0 Safari/605.1.15");
		m_pArtRequest->HeaderString("Accept", "image/avif,image/webp,image/apng,image/jpeg,image/png,image/*,*/*;q=0.8");
		if(m_Snapshot.m_Art.m_Url.find("scdn.co") != std::string::npos || m_Snapshot.m_Art.m_Url.find("spotifycdn.com") != std::string::npos)
			m_pArtRequest->HeaderString("Referer", "https://open.spotify.com/");
		m_pArtRequest->FailOnErrorStatus(false);
		if(IsUrlScheme(m_Snapshot.m_Art.m_Url, "http://"))
			m_pArtRequest->AllowHttp(true);
		pOwner->Http()->Run(m_pArtRequest);
	}

	void ScheduleArtRetry()
	{
		if(m_ArtRetryCount >= 3)
			return;
		m_ArtRetryTick = time_get() + time_freq() * (2 << m_ArtRetryCount);
		++m_ArtRetryCount;
	}

	void UpdateArtwork(CMusicPlayer *pOwner)
	{
		if(m_ArtRetryTick != 0 && !m_pArtRequest && time_get() >= m_ArtRetryTick)
		{
			m_ArtRetryTick = 0;
			if(m_Snapshot.m_Art.m_Key == m_ArtRetryKey)
				m_LastArtKey.clear();
		}
		BeginArtLoad(pOwner);
		if(m_pArtRequest && m_pArtRequest->Done())
		{
			std::shared_ptr<IHttpRequest> pFinished = m_pArtRequest;
			m_pArtRequest.reset();
			if(pFinished->State() != EHttpState::DONE || pFinished->StatusCode() < 200 || pFinished->StatusCode() >= 400)
			{
				ScheduleArtRetry();
				UpdateArtDecodeAndUpload(pOwner);
				return;
			}

			unsigned char *pData = nullptr;
			size_t DataSize = 0;
			pFinished->Result(&pData, &DataSize);
			StartArtDecode(pOwner, pData, DataSize, "music_player_http_art");
		}

		UpdateArtDecodeAndUpload(pOwner);
	}

	int64_t DisplayPositionMs() const
	{
		int64_t Position = std::max<int64_t>(0, m_PlaybackAnchorPositionMs);
		if(m_PlaybackAnchorState == EMusicPlaybackState::PLAYING && m_PlaybackAnchorTick > 0)
			Position += ((time_get() - m_PlaybackAnchorTick) * 1000) / time_freq();
		if(m_Snapshot.m_DurationMs > 0)
			Position = std::min(Position, m_Snapshot.m_DurationMs);
		return Position;
	}

	void AttachVisualizerData(SNowPlayingSnapshot &Snapshot) const
	{
		Snapshot.m_HasVisualizer = false;
		Snapshot.m_Visualizer = SixClientVisualizer::SVisualizerFrame();
		if(!m_pVisualizer)
			return;

		Snapshot.m_HasVisualizer = true;
		Snapshot.m_Visualizer = m_VisualizerData;
		if(Snapshot.m_Visualizer.m_BackendStatus == SixClientVisualizer::EVisualizerBackendStatus::LIVE)
			Snapshot.m_Visualizer.m_IsPassiveFallback = false;
	}

	void RefreshVisualizerData()
	{
		m_VisualizerData = SixClientVisualizer::SVisualizerFrame();
		if(!m_pVisualizer)
		{
			m_VisualizerData.m_IsPassiveFallback = true;
			m_VisualizerData.m_BackendStatus = SixClientVisualizer::EVisualizerBackendStatus::FALLBACK;
			DebugLogVisualizerState("refresh_disabled");
			return;
		}

		SixClientVisualizer::SVisualizerPlaybackHint Hint;
		Hint.m_ServiceId = m_Snapshot.m_ServiceId;
		Hint.m_Title = m_Snapshot.m_Title;
		Hint.m_Artist = m_Snapshot.m_Artist;
		Hint.m_Playing = m_Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING;
		m_pVisualizer->SetPlaybackHint(Hint);
		m_pVisualizer->PollFrame(m_VisualizerData);
		if(m_VisualizerData.m_BackendStatus == SixClientVisualizer::EVisualizerBackendStatus::LIVE)
			m_VisualizerData.m_IsPassiveFallback = false;
		else if(m_VisualizerData.m_BackendStatus == SixClientVisualizer::EVisualizerBackendStatus::FALLBACK || m_VisualizerData.m_BackendStatus == SixClientVisualizer::EVisualizerBackendStatus::UNAVAILABLE)
			m_VisualizerData.m_IsPassiveFallback = true;
		DebugLogVisualizerState("refresh");
	}

	void RefreshCurrentSnapshotVisualizer()
	{
		if(!m_Snapshot.m_Valid)
			return;
		AttachVisualizerData(m_Snapshot);
	}

	void SetPendingPlaying(bool Playing)
	{
		if(!m_Snapshot.m_Valid)
			return;
		const int64_t Now = time_get();
		m_PlaybackAnchorPositionMs = DisplayPositionMs();
		m_PlaybackAnchorTick = Now;
		m_PlaybackAnchorState = Playing ? EMusicPlaybackState::PLAYING : EMusicPlaybackState::PAUSED;
		m_Snapshot.m_PlaybackState = m_PlaybackAnchorState;
		m_PendingPlaying = Playing ? 1 : 0;
		m_PendingPlayingUntil = Now + time_freq() * 3;
	}

	void ApplySnapshot(SNowPlayingSnapshot Snapshot, int64_t Now)
	{
		if(!Snapshot.m_Valid)
		{
			m_Snapshot = SNowPlayingSnapshot();
			m_LastSnapshotTick = 0;
			m_PendingPlaying = -1;
			ResetPlaybackAnchor();
			return;
		}

		if(m_PendingPlaying >= 0)
		{
			const EMusicPlaybackState Pending = m_PendingPlaying ? EMusicPlaybackState::PLAYING : EMusicPlaybackState::PAUSED;
			if(Snapshot.m_PlaybackState == Pending || Now >= m_PendingPlayingUntil || BuildSnapshotTrackKey(Snapshot) != m_PlaybackTrackKey)
				m_PendingPlaying = -1;
			else
			{
				// a poll from before the player took the command: keep what was pressed
				Snapshot.m_PlaybackState = Pending;
				Snapshot.m_PositionMs = DisplayPositionMs();
			}
		}

		const std::string TrackKey = BuildSnapshotTrackKey(Snapshot);
		const int64_t SnapshotPosition = std::clamp<int64_t>(Snapshot.m_PositionMs, 0, std::max<int64_t>(Snapshot.m_DurationMs, Snapshot.m_PositionMs));
		const bool NewTrack = TrackKey != m_PlaybackTrackKey;
		const bool TrackIdentityChanged = NewTrack &&
			(Snapshot.m_ServiceId != m_Snapshot.m_ServiceId ||
				Snapshot.m_Title != m_Snapshot.m_Title ||
				Snapshot.m_Artist != m_Snapshot.m_Artist);
		if(TrackIdentityChanged && !Snapshot.m_Title.empty())
			m_TrackChangedAt = Now;
		const bool StateChanged = Snapshot.m_PlaybackState != m_PlaybackAnchorState;
		const int64_t PredictedPosition = DisplayPositionMs();
		const int64_t Drift = SnapshotPosition - PredictedPosition;
		const bool SnapshotSeekedBackwards =
			m_LastRawSnapshotPositionMs >= 0 &&
			SnapshotPosition + 500 < m_LastRawSnapshotPositionMs;
		const bool StaleRewind = Drift < -1500 && !SnapshotSeekedBackwards;
		const bool NeedsHardResync =
			TrackIdentityChanged ||
			m_PlaybackAnchorTick == 0 ||
			(!StaleRewind && (StateChanged || Drift > 1500 || Drift < -1500));

		if(NeedsHardResync)
		{
			m_PlaybackAnchorPositionMs = SnapshotPosition;
			m_PlaybackAnchorTick = Now;
		}
		else if(Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING)
		{
			const int64_t GentleCorrection = std::clamp<int64_t>(Drift, 0, 120);
			m_PlaybackAnchorPositionMs = std::max<int64_t>(0, PredictedPosition + GentleCorrection);
			m_PlaybackAnchorTick = Now;
		}
		else
		{
			m_PlaybackAnchorPositionMs = std::max<int64_t>(0, PredictedPosition);
			m_PlaybackAnchorTick = Now;
		}

		m_LastRawSnapshotPositionMs = SnapshotPosition;
		m_PlaybackTrackKey = TrackKey;
		m_PlaybackAnchorState = Snapshot.m_PlaybackState;
		m_Snapshot = std::move(Snapshot);
		m_LastSnapshotTick = Now;
	}

	float VisualPositionMs(float Delta)
	{
		const float Target = (float)DisplayPositionMs();
		if(m_PlaybackTrackKey != m_VisualTrackKey)
		{
			m_VisualTrackKey = m_PlaybackTrackKey;
			m_VisualPositionMs = Target;
		}
		else if(m_Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING)
		{
			m_VisualPositionMs = mix(m_VisualPositionMs + std::max(0.0f, Delta) * 1000.0f, Target, std::clamp(Delta * 6.0f, 0.0f, 1.0f));
		}
		else
		{
			m_VisualPositionMs = mix(m_VisualPositionMs, Target, std::clamp(Delta * 10.0f, 0.0f, 1.0f));
		}

		if(m_Snapshot.m_DurationMs > 0)
			m_VisualPositionMs = std::clamp(m_VisualPositionMs, 0.0f, (float)m_Snapshot.m_DurationMs);
		else
			m_VisualPositionMs = std::max(0.0f, m_VisualPositionMs);
		return m_VisualPositionMs;
	}

	void SubmitVisualizerLevels(const SNowPlayingSnapshot &Snapshot, int64_t PositionMs, int RequestedBars)
	{
		if(!m_pLevelThread)
			return;

		RequestedBars = std::clamp(RequestedBars, 2, VISUALIZER_BARS);
		const bool UseRealtimeVisualizer =
			Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING &&
			Snapshot.m_HasVisualizer &&
			Snapshot.m_Visualizer.m_BackendStatus == SixClientVisualizer::EVisualizerBackendStatus::LIVE;
		if(UseRealtimeVisualizer)
			DebugLogRenderDecision("live", Snapshot);
		else if(Snapshot.m_HasVisualizer && Snapshot.m_Visualizer.m_BackendStatus == SixClientVisualizer::EVisualizerBackendStatus::SILENT)
			DebugLogRenderDecision("silent", Snapshot);
		else if(Snapshot.m_HasVisualizer && Snapshot.m_Visualizer.m_BackendStatus == SixClientVisualizer::EVisualizerBackendStatus::CONNECTING)
			DebugLogRenderDecision("connecting", Snapshot);
		else if(Snapshot.m_PlaybackState != EMusicPlaybackState::PLAYING)
			DebugLogRenderDecision("passive_idle", Snapshot);
		else
			DebugLogRenderDecision("fallback_motion", Snapshot);

		SVisualizerLevelInput Input;
		Input.m_Valid = Snapshot.m_Valid;
		Input.m_PlaybackState = Snapshot.m_PlaybackState;
		Input.m_HasVisualizer = Snapshot.m_HasVisualizer;
		Input.m_Visualizer = Snapshot.m_Visualizer;
		Input.m_DurationMs = Snapshot.m_DurationMs;
		Input.m_PositionMs = PositionMs;
		Input.m_ServiceId = Snapshot.m_ServiceId;
		Input.m_Title = Snapshot.m_Title;
		Input.m_Artist = Snapshot.m_Artist;
		Input.m_RequestedBars = RequestedBars;
		Input.m_TimeSeconds = (float)(time_get() / (double)time_freq());
		m_pLevelThread->Submit(std::move(Input));
	}

	std::array<float, VISUALIZER_BARS> VisualizerLevels() const
	{
		if(!m_pLevelThread)
		{
			std::array<float, VISUALIZER_BARS> aLevels{};
			aLevels.fill(0.18f);
			return aLevels;
		}
		return m_pLevelThread->Levels();
	}

	bool TitleFlashActive() const
	{
		return m_TrackChangedAt != 0 && m_Snapshot.m_Valid && time_get() - m_TrackChangedAt < time_freq() * 4;
	}

	void UpdateHudReservation(CMusicPlayer *pOwner)
	{
		if(g_Config.m_ClFocusMode && g_Config.m_ClFocusModeHideSongPlayer)
		{
			ResetHudState();
			return;
		}

		const float Height = HudLayout::CANVAS_HEIGHT;
		const float Width = Height * pOwner->Graphics()->ScreenAspect();
		if(MusicPlayerCardStyle())
		{
			m_ExpandAnim = 0.0f;
			m_HoverAnim = 0.0f;
			m_HudReservation = CMusicPlayer::SHudReservation();
			if(m_Snapshot.m_Valid)
			{
				m_HudReservation.m_Rect = MusicPlayerCardRect(Width, Height);
				m_HudReservation.m_PillRect = m_HudReservation.m_Rect;
				m_HudReservation.m_Visible = true;
				m_HudReservation.m_Active = true;
				m_HudReservation.m_PushAmount = 1.0f;
			}
			return;
		}
		const auto Layout = HudLayout::Get(HudLayout::MODULE_MUSIC_PLAYER, Width, Height);
		const SGameTimerDisplay GameTimer = BuildGameTimerDisplay(pOwner->GameClient()->m_Snap.m_pGameInfoObj, pOwner->Client()->GameTick(g_Config.m_ClDummy), pOwner->Client()->GameTickSpeed(), false);
		const float TextScale = MusicPlayerTextScale();
		const float CompactScale = std::clamp(Layout.m_Scale / 100.0f, 0.25f, 3.0f);
		const float CompactWidthScale = Width / std::max(HudLayout::CANVAS_WIDTH, 0.001f);
		const float CompactTitleFont = 6.6f * CompactScale * TextScale;
		const float MiniTitleFont = 6.0f * CompactScale * TextScale;
		const bool LyricsEnabled = g_Config.m_ScMusicPlayerShowLyrics != 0;
		const float CompactTextSlotWidthBase = ComputeCompactTextSlotWidth(pOwner->TextRender(), GameTimer, CompactTitleFont, CompactScale, CompactWidthScale, false);
		const float MiniTextSlotWidthBase = ComputeMiniTextSlotWidth(pOwner->TextRender(), m_Snapshot, GameTimer, MiniTitleFont, CompactScale, CompactWidthScale, false, TitleFlashActive());
		const float CompactTextSlotWidthLyrics = CMusicPlayerLyrics::LyricsTextSlotWidth(CompactScale, CompactWidthScale);
		const float MiniTextSlotWidthLyrics = CMusicPlayerLyrics::LyricsTextSlotWidth(CompactScale, CompactWidthScale);
		float CompactTextSlotWidth [[maybe_unused]] = CompactTextSlotWidthBase;
		float MiniTextSlotWidth = MiniTextSlotWidthBase;
		const CUIRect UiScreen = *pOwner->Ui()->Screen();
		if(UiScreen.w <= 0.0f || UiScreen.h <= 0.0f)
		{
			ResetHudState();
			return;
		}

		const vec2 WindowSize(std::max(1.0f, (float)pOwner->Graphics()->WindowWidth()), std::max(1.0f, (float)pOwner->Graphics()->WindowHeight()));
		const vec2 UiMousePos = pOwner->Ui()->UpdatedMousePos() * vec2(UiScreen.w, UiScreen.h) / WindowSize;
		const vec2 UiToHudScale(Width / UiScreen.w, Height / UiScreen.h);
		const vec2 MousePos = UiMousePos * UiToHudScale;
		const bool ChatActive = pOwner->GameClient()->m_Chat.IsActive();
		const bool ScoreboardCursorActive = pOwner->GameClient()->m_Scoreboard.IsMouseUnlocked();
		const bool AllowInteraction = ChatActive || ScoreboardCursorActive;
		const bool FreezeNonChatLayout = !ChatActive &&
						 (pOwner->GameClient()->m_GameConsole.IsActive() || pOwner->GameClient()->m_Menus.IsActive());

		const float Delta = std::clamp(pOwner->Client()->RenderFrameTime(), 0.0f, 0.1f);
		if(LyricsEnabled)
		{
			m_Lyrics.TickDisplay(Delta);
			const float CompactLyricsMeasureFont = 5.25f * CompactScale * TextScale;
			CompactTextSlotWidth = m_Lyrics.PreferredTextSlotWidth(pOwner->TextRender(), CompactLyricsMeasureFont, CompactTextSlotWidthLyrics, CompactScale, CompactWidthScale);
			MiniTextSlotWidth = m_Lyrics.PreferredTextSlotWidth(pOwner->TextRender(), MiniTitleFont, MiniTextSlotWidthLyrics, CompactScale, CompactWidthScale);
		}

		const float ProbeT = m_ExpandAnim;
		const float ProbeTextSlotWidth = m_CompactTextSlotWidthAnim > 0.0f ? m_CompactTextSlotWidthAnim : MiniTextSlotWidth;
		const float PositionTextSlotWidth = ComputeStableMiniPositionTextSlotWidth(pOwner->TextRender(), MiniTitleFont, CompactScale, CompactWidthScale);
		const SMusicPlayerMetrics ProbeMetrics = ComputeMusicPlayerMetrics(Layout, Width, Height, ProbeT, PositionTextSlotWidth, ProbeTextSlotWidth, TextScale);
		const CUIRect UiView = HudToUiRect(ProbeMetrics.m_ViewRect, UiScreen, Width, Height);
		const CUIRect UiExpandedRect = HudToUiRect(ProbeMetrics.m_ExpandedRect, UiScreen, Width, Height);
		const float UiMargin = 2.5f * ProbeMetrics.m_Scale * UiScreen.h / Height;
		bool HoverCandidate = false;
		if(AllowInteraction && !g_Config.m_ScMusicDock)
		{
			HoverCandidate =
				IsPointInsideRect(ProbeMetrics.m_ViewRect, MousePos, 2.5f * ProbeMetrics.m_Scale) ||
				IsPointInsideRect(UiView, UiMousePos, UiMargin);
			if(!HoverCandidate && (m_ExpandAnim > 0.01f || m_HoverAnim > 0.01f))
			{
				HoverCandidate =
					IsPointInsideRect(ProbeMetrics.m_ExpandedRect, MousePos, 3.0f * ProbeMetrics.m_Scale) ||
					IsPointInsideRect(UiExpandedRect, UiMousePos, UiMargin * 2.0f);
			}
		}

		if(m_CompactTextSlotWidthAnim <= 0.0f)
			m_CompactTextSlotWidthAnim = MiniTextSlotWidth;
		const float HoverTitleSlotWidth = ComputeTrackTitleTextSlotWidth(pOwner->TextRender(), m_Snapshot, MiniTitleFont, CompactScale, CompactWidthScale);
		if(!FreezeNonChatLayout)
		{
			const float TargetExpand = HoverCandidate ? 1.0f : 0.0f;
			const float WidthTarget = LyricsEnabled ? MiniTextSlotWidth : (HoverCandidate ? HoverTitleSlotWidth : MiniTextSlotWidth);
			const float WidthSpeed = WidthTarget > m_CompactTextSlotWidthAnim ? 10.0f : 8.0f;
			m_CompactTextSlotWidthAnim = ApproachAnim(m_CompactTextSlotWidthAnim, WidthTarget, Delta, WidthSpeed);
			const float TargetGlow = HoverCandidate ? 1.0f : 0.0f;
			m_HoverAnim = ApproachAnim(m_HoverAnim, TargetGlow, Delta, TargetGlow > m_HoverAnim ? 7.5f : 6.0f);
			m_ExpandAnim = ApproachAnim(m_ExpandAnim, TargetExpand, Delta, TargetExpand > m_ExpandAnim ? 6.0f : 5.0f);
		}
		else
		{
			const float WidthTarget = MiniTextSlotWidth;
			const float WidthSpeed = WidthTarget > m_CompactTextSlotWidthAnim ? 10.0f : 8.0f;
			m_CompactTextSlotWidthAnim = ApproachAnim(m_CompactTextSlotWidthAnim, WidthTarget, Delta, WidthSpeed);
			m_ExpandAnim = 0.0f;
			m_HoverAnim = 0.0f;
		}

		const float SizeT = m_ExpandAnim;
		const SMusicPlayerMetrics Metrics = ComputeMusicPlayerMetrics(Layout, Width, Height, SizeT, PositionTextSlotWidth, m_CompactTextSlotWidthAnim, TextScale);

		const float BaseSlotWidth = MiniTextSlotWidthBase;
		const float LyricsSlotWidth = MiniTextSlotWidthLyrics;
		const float WidthSpan = std::max(1.0f, LyricsSlotWidth - BaseSlotWidth);
		const float LyricsWidthPushT = LyricsEnabled ? 1.0f : std::clamp((m_CompactTextSlotWidthAnim - BaseSlotWidth) / WidthSpan, 0.0f, 1.0f);
		const bool WantLyricsTimer = LyricsEnabled && g_Config.m_ScMusicPlayerShowCurrentTime != 0;
		const float TimerHeightTarget = WantLyricsTimer ? LyricsBelowTimerBlockHeight(Metrics.m_Scale, TextScale) : 0.0f;
		const float TimerHeightSpeed = TimerHeightTarget > m_LyricsTimerHeightAnim ? 10.0f : 8.0f;
		m_LyricsTimerHeightAnim = ApproachAnim(m_LyricsTimerHeightAnim, TimerHeightTarget, Delta, TimerHeightSpeed);

		float TimerWidthTarget = 0.0f;
		if(WantLyricsTimer || m_LyricsTimerHeightAnim > 0.01f)
		{
			const std::string TimerText = GameTimer.m_Valid ? GameTimer.m_Text : FormatMusicPositionMs(m_Snapshot.m_PositionMs);
			const float TimerFont = LyricsBelowTimerFont(Metrics.m_Scale, TextScale);
			const float TimerTextW = MusicPlayerTextWidth(pOwner->TextRender(), TimerFont, TimerText.c_str());
			TimerWidthTarget = std::min(Metrics.m_ViewRect.w * 0.92f, TimerTextW + LyricsBelowTimerPadX(Metrics.m_Scale, CompactWidthScale) * 2.0f);
			if(!WantLyricsTimer)
				TimerWidthTarget = m_LyricsTimerWidthAnim > 0.0f ? m_LyricsTimerWidthAnim : TimerWidthTarget;
		}
		if(m_LyricsTimerWidthAnim <= 0.0f && TimerWidthTarget > 0.0f)
			m_LyricsTimerWidthAnim = TimerWidthTarget;
		const float TimerWidthSpeed = TimerWidthTarget > m_LyricsTimerWidthAnim ? 10.0f : 8.0f;
		m_LyricsTimerWidthAnim = ApproachAnim(m_LyricsTimerWidthAnim, WantLyricsTimer ? TimerWidthTarget : (m_LyricsTimerHeightAnim > 0.01f ? TimerWidthTarget : 0.0f), Delta, TimerWidthSpeed);

		CUIRect ReservationRect = Metrics.m_ViewRect;
		if(WantLyricsTimer)
		{
			const float ColumnCenter = MusicPlayerTextColumnCenterX(ReservationRect, Metrics.m_CompactH, Metrics.m_Scale, Metrics.m_WidthScale);
			const float Shift = (ReservationRect.x + ReservationRect.w * 0.5f) - ColumnCenter;
			ReservationRect.x = std::clamp(ReservationRect.x - Shift, 0.0f, std::max(0.0f, Width - ReservationRect.w));
		}
		const CUIRect PillRect = ReservationRect;
		if(m_LyricsTimerHeightAnim > 0.01f && LyricsWidthPushT > 0.001f)
			ReservationRect.h += m_LyricsTimerHeightAnim * LyricsWidthPushT;

		m_HudReservation.m_Rect = ReservationRect;
		m_HudReservation.m_PillRect = PillRect;
		m_HudReservation.m_Visible = true;
		m_HudReservation.m_Active = true;
		m_HudReservation.m_PushAmount = 1.0f;
	}
};

CMusicPlayer::CMusicPlayer() :
	m_pImpl(std::make_unique<CImpl>()),
	m_pSpotifyConnect(std::make_unique<CSpotifyConnect>())
{
}

CMusicPlayer::~CMusicPlayer() = default;

void CMusicPlayer::EnsureImpl()
{
	if(!m_pImpl)
		m_pImpl = std::make_unique<CImpl>();
}

void CMusicPlayer::OnReset()
{
	MusicPlayerClearTextWidthCache();
	EnsureImpl();
	m_pImpl->Reset(Graphics());
}

void CMusicPlayer::OnShutdown()
{
	m_pSpotifyConnect->Stop();
	if(m_pImpl)
	{
		m_pImpl->Shutdown(Graphics());
		m_pImpl.reset();
	}
}

void CMusicPlayer::OnWindowResize()
{
	MusicPlayerClearTextWidthCache();
	if(!m_pImpl)
		return;
	m_pImpl->ResetArtwork(Graphics());
	m_pImpl->ResetTextCaches();
}

CMusicPlayer::SHudReservation CMusicPlayer::HudReservation() const
{
	if(!m_pImpl)
		return SHudReservation();
	return m_pImpl->m_HudReservation;
}

vec2 CMusicPlayer::GetHudPushOffsetForRect(const CUIRect &Rect, float CanvasWidth, float CanvasHeight, float Padding) const
{
	const SHudReservation Reservation = HudReservation();
	if(!Reservation.m_Visible || !Reservation.m_Active || Reservation.m_PushAmount <= 0.0f || Rect.w <= 0.0f || Rect.h <= 0.0f || CanvasWidth <= 0.0f || CanvasHeight <= 0.0f)
		return vec2(0.0f, 0.0f);

	const float Gap = std::max(Padding, 2.0f);
	if(!RectsOverlap(Reservation.m_Rect, Rect, Gap))
		return vec2(0.0f, 0.0f);

	struct SPushCandidate
	{
		vec2 m_Offset;
		float m_Alignment;
		float m_Distance;
	};
	std::array<SPushCandidate, 4> aCandidates{};
	int CandidateCount = 0;
	const vec2 RectCenter(Rect.x + Rect.w * 0.5f, Rect.y + Rect.h * 0.5f);
	const vec2 PlayerCenter(Reservation.m_Rect.x + Reservation.m_Rect.w * 0.5f, Reservation.m_Rect.y + Reservation.m_Rect.h * 0.5f);
	const vec2 Away = RectCenter - PlayerCenter;
	const float AwayLength = length(Away);

	auto AddCandidate = [&](vec2 Offset) {
		const float TargetX = Rect.x + Offset.x;
		const float TargetY = Rect.y + Offset.y;
		if(TargetX < -0.001f || TargetY < -0.001f || TargetX + Rect.w > CanvasWidth + 0.001f || TargetY + Rect.h > CanvasHeight + 0.001f)
			return;

		const float Distance = length(Offset);
		if(Distance <= 0.001f)
			return;

		const float Alignment = AwayLength > 0.001f ? dot(Offset / Distance, Away / AwayLength) : 0.0f;
		aCandidates[CandidateCount++] = {Offset, Alignment, Distance};
	};

	AddCandidate(vec2(Reservation.m_Rect.x - Gap - Rect.w - Rect.x, 0.0f));
	AddCandidate(vec2(Reservation.m_Rect.x + Reservation.m_Rect.w + Gap - Rect.x, 0.0f));
	AddCandidate(vec2(0.0f, Reservation.m_Rect.y - Gap - Rect.h - Rect.y));
	AddCandidate(vec2(0.0f, Reservation.m_Rect.y + Reservation.m_Rect.h + Gap - Rect.y));
	if(CandidateCount == 0)
		return vec2(0.0f, 0.0f);

	const SPushCandidate *pBest = &aCandidates[0];
	for(int i = 1; i < CandidateCount; ++i)
	{
		const SPushCandidate &Candidate = aCandidates[i];
		if(Candidate.m_Distance < pBest->m_Distance - 0.001f ||
			(Candidate.m_Distance <= pBest->m_Distance + 0.001f && Candidate.m_Alignment > pBest->m_Alignment))
			pBest = &Candidate;
	}
	return pBest->m_Offset * Reservation.m_PushAmount;
}

bool CMusicPlayer::GetDockInfo(SDockInfo &Out) const
{
	Out = SDockInfo();
	if(!m_pImpl)
		return false;

	const SNowPlayingSnapshot &Snapshot = m_pImpl->m_Snapshot;
	Out.m_HudVisible = m_pImpl->m_HudReservation.m_Visible;
	Out.m_HudRect = m_pImpl->m_HudReservation.m_Rect;
	Out.m_HudPillRect = m_pImpl->m_HudReservation.m_PillRect;
	if(!Snapshot.m_Valid)
		return false;

	Out.m_Valid = true;
	Out.m_Title = Snapshot.m_Title;
	Out.m_Artist = Snapshot.m_Artist;
	Out.m_Album = Snapshot.m_Album;
	Out.m_DurationMs = Snapshot.m_DurationMs;
	Out.m_PositionMs = m_pImpl->DisplayPositionMs();
	Out.m_Playing = Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING;
	Out.m_CanPrev = Snapshot.m_CanPrev;
	Out.m_CanPlayPause = Snapshot.m_CanPlayPause;
	Out.m_CanNext = Snapshot.m_CanNext;
	Out.m_HasArt = !m_pImpl->m_vArtFrames.empty() &&
		       MediaDecoder::GetCurrentFrameTexture(m_pImpl->m_vArtFrames, m_pImpl->m_ArtAnimated, m_pImpl->m_ArtAnimationStart, Out.m_ArtTexture);
	Out.m_Accent = m_pImpl->m_Accent;
	Out.m_PaletteMid = m_pImpl->m_Palette.m_Mid;
	Out.m_PaletteDark = m_pImpl->m_Palette.m_Dark;
	Out.m_LyricsState = m_pImpl->m_Lyrics.State();
	Out.m_Lyrics = m_pImpl->m_Lyrics.LineWindow();
	return true;
}

void CMusicPlayer::DockPrevious()
{
	if(m_pImpl && m_pImpl->m_pProvider)
		m_pImpl->m_pProvider->Previous();
}

bool CMusicPlayer::DrawCoverArt(const CUIRect &Rect, float Rounding)
{
	IGraphics::CTextureHandle ArtTexture;
	if(!m_pImpl || !m_pImpl->m_Snapshot.m_Valid || m_pImpl->m_vArtFrames.empty() ||
		!MediaDecoder::GetCurrentFrameTexture(m_pImpl->m_vArtFrames, m_pImpl->m_ArtAnimated, m_pImpl->m_ArtAnimationStart, ArtTexture) ||
		!ArtTexture.IsValid())
		return false;
	DrawRoundedTexture(Graphics(), ArtTexture, Rect, Rounding, m_pImpl->m_ArtWidth, m_pImpl->m_ArtHeight, MusicArtCropProfile(m_pImpl->m_Snapshot.m_ServiceId));
	return true;
}

void CMusicPlayer::DockPlayPause()
{
	if(m_pImpl && m_pImpl->m_pProvider)
	{
		if(m_pImpl->m_Snapshot.m_Valid && m_pImpl->m_Snapshot.m_CanPlayPause)
			m_pImpl->SetPendingPlaying(m_pImpl->m_Snapshot.m_PlaybackState != EMusicPlaybackState::PLAYING);
		m_pImpl->m_pProvider->PlayPause();
	}
}

bool CMusicPlayer::GetSpotifyTrack(SSpotifyTrack &Out) const
{
	Out = SSpotifyTrack();
	CSpotifyConnect::SState Connect;
	const bool HasConnect = m_pSpotifyConnect->GetState(Connect) && IsSpotifyTrackUri(Connect.m_Uri.c_str()) && !Connect.m_Title.empty();
	if(HasConnect && Connect.m_Active)
	{
		Out.m_Valid = true;
		Out.m_Playing = Connect.m_Playing;
		Out.m_Buffering = Connect.m_Buffering;
		Out.m_FromConnect = true;
		Out.m_Title = Connect.m_Title;
		Out.m_Artist = Connect.m_Artist;
		Out.m_Album = Connect.m_Album;
		Out.m_Uri = Connect.m_Uri;
		Out.m_PositionMs = Connect.m_PositionMs;
		Out.m_DurationMs = Connect.m_DurationMs;
		if(Out.m_Artist.empty() && m_pImpl && m_pImpl->m_Snapshot.m_Valid && str_comp_nocase(m_pImpl->m_Snapshot.m_Title.c_str(), Out.m_Title.c_str()) == 0)
			Out.m_Artist = m_pImpl->m_Snapshot.m_Artist;
		return true;
	}

	if(!m_pImpl || !m_pImpl->m_Snapshot.m_Valid)
		return false;
	const SNowPlayingSnapshot &Snapshot = m_pImpl->m_Snapshot;
	if(!SixClientVisualizer::MediaSourceContainsI(Snapshot.m_ServiceId, "spotify") || Snapshot.m_Title.empty())
		return false;
	Out.m_Valid = true;
	Out.m_Playing = Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING;
	Out.m_Title = Snapshot.m_Title;
	Out.m_Artist = Snapshot.m_Artist;
	Out.m_Album = Snapshot.m_Album;
	Out.m_Uri = Snapshot.m_TrackUri;
	int64_t Position = Snapshot.m_PositionMs;
	if(Out.m_Playing && m_pImpl->m_LastSnapshotTick > 0)
		Position += (time_get() - m_pImpl->m_LastSnapshotTick) * 1000 / time_freq();
	if(Snapshot.m_DurationMs > 0)
		Position = std::min(Position, Snapshot.m_DurationMs);
	Out.m_PositionMs = std::max<int64_t>(0, Position);
	Out.m_DurationMs = Snapshot.m_DurationMs;
	if(Out.m_Uri.empty() && HasConnect && str_comp_nocase(Connect.m_Title.c_str(), Out.m_Title.c_str()) == 0)
		Out.m_Uri = Connect.m_Uri;
	return true;
}

void CMusicPlayer::PlaySpotifyTrack(const char *pUri, int64_t PositionMs)
{
	if(!IsSpotifyTrackUri(pUri))
		return;
	if(SpotifyConnectReady())
		m_pSpotifyConnect->Play(pUri, PositionMs);
	else if(m_pImpl && m_pImpl->m_pProvider)
		m_pImpl->m_pProvider->PlayUri(pUri, PositionMs);
}

void CMusicPlayer::SeekSpotifyTo(int64_t PositionMs)
{
	if(SpotifyConnectReady())
		m_pSpotifyConnect->Seek(PositionMs);
	else if(m_pImpl && m_pImpl->m_pProvider)
		m_pImpl->m_pProvider->SeekTo(PositionMs, m_pImpl->DisplayPositionMs());
}

void CMusicPlayer::SetSpotifyPlaying(bool Playing)
{
	if(SpotifyConnectReady())
	{
		CSpotifyConnect::SState State;
		if(!m_pSpotifyConnect->GetState(State) || State.m_Playing != Playing)
		{
			if(Playing)
				m_pSpotifyConnect->Resume();
			else
				m_pSpotifyConnect->Pause();
		}
		return;
	}
	if(!m_pImpl || !m_pImpl->m_pProvider || !m_pImpl->m_Snapshot.m_Valid)
		return;
	if((m_pImpl->m_Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING) != Playing)
		m_pImpl->m_pProvider->PlayPause();
}

bool CMusicPlayer::SpotifyConnectReady() const
{
	return m_pSpotifyConnect->Ready();
}

void CMusicPlayer::UpdateSpotifyConnect()
{
	if(g_Config.m_ScSpotifyConnect == 0)
	{
		if(m_pSpotifyConnect->Running())
			m_pSpotifyConnect->Stop();
		return;
	}
	if(!m_pSpotifyConnect->Running())
	{
		if(!m_SpotifyHelperChecked)
		{
			m_SpotifyHelperChecked = true;
			char aPath[IO_MAX_PATH_LENGTH];
			if(fs_executable_path(aPath, sizeof(aPath)) == 0 && fs_parent_dir(aPath) == 0)
			{
#if defined(CONF_FAMILY_WINDOWS)
				str_append(aPath, "/CecenClient-spotify.exe");
#else
				str_append(aPath, "/CecenClient-spotify");
#endif
				if(fs_is_file(aPath))
					m_SpotifyHelperPath = aPath;
			}
			if(m_SpotifyHelperPath.empty())
				log_info("spotify", "Spotify Connect helper not found next to the game, listen along uses the system player");
		}
		if(m_SpotifyHelperPath.empty())
			return;
		char aDataDir[IO_MAX_PATH_LENGTH];
		Storage()->GetCompletePath(IStorage::TYPE_SAVE, "667Client/spotify", aDataDir, sizeof(aDataDir));
		m_pSpotifyConnect->Start(m_SpotifyHelperPath.c_str(), aDataDir);
	}
	m_pSpotifyConnect->Update();
}

void CMusicPlayer::DockNext()
{
	if(m_pImpl && m_pImpl->m_pProvider)
		m_pImpl->m_pProvider->Next();
}

CUIRect CMusicPlayer::GetHudEditorRect(bool ForcePreview) const
{
	if(!m_pImpl)
		return CUIRect{};
	if(!ForcePreview)
	{
		const SHudReservation Reservation = HudReservation();
		if(Reservation.m_Visible)
			return Reservation.m_Rect;
	}

	const float Height = HudLayout::CANVAS_HEIGHT;
	const float Width = Height * Graphics()->ScreenAspect();
	if(MusicPlayerCardStyle())
		return MusicPlayerCardRect(Width, Height);
	const CScreenRect PreviousScreen = Graphics()->GetScreen();
	Graphics()->MapScreenToSize(Width, Height);
	const auto Layout = HudLayout::Get(HudLayout::MODULE_MUSIC_PLAYER, Width, Height);
	const float TextScale = MusicPlayerTextScale();
	const float LayoutScale = std::clamp(Layout.m_Scale / 100.0f, 0.25f, 3.0f);
	const float LayoutWidthScale = Width / std::max(HudLayout::CANVAS_WIDTH, 0.001f);
	const float MiniTitleFont = 6.0f * LayoutScale * TextScale;
	const SGameTimerDisplay GameTimer = BuildGameTimerDisplay(GameClient()->m_Snap.m_pGameInfoObj, Client()->GameTick(g_Config.m_ClDummy), Client()->GameTickSpeed(), true);
	SNowPlayingSnapshot PreviewSnapshot;
	PreviewSnapshot.m_Title = "Blinding Lights";
	const bool LyricsEnabled = g_Config.m_ScMusicPlayerShowLyrics != 0;
	const float MiniTextSlotWidth = ComputeMiniTextSlotWidth(TextRender(), PreviewSnapshot, GameTimer, MiniTitleFont, LayoutScale, LayoutWidthScale, LyricsEnabled, true);
	const float PositionTextSlotWidth = ComputeStableMiniPositionTextSlotWidth(TextRender(), MiniTitleFont, LayoutScale, LayoutWidthScale);
	const SMusicPlayerMetrics Metrics = ComputeMusicPlayerMetrics(Layout, Width, Height, 0.0f, PositionTextSlotWidth, MiniTextSlotWidth, TextScale);
	Graphics()->MapScreen(PreviousScreen);
	return Metrics.m_ViewRect;
}

void CMusicPlayer::RenderHudEditor(bool ForcePreview)
{
	RenderMusicPlayer(ForcePreview);
}

void CMusicPlayer::OnUpdate()
{
	EnsureImpl();
	{
		const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_SPOTIFY_CONNECT); // 667client
		UpdateSpotifyConnect();
	}
	if(g_Config.m_ScMusicPlayer == 0)
	{
		if(m_pImpl->m_pProvider || m_pImpl->m_pVisualizer || m_pImpl->m_pLevelThread || m_pImpl->m_Snapshot.m_Valid)
		{
			const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_MUSIC_SERVICES); // 667client
			const bool HadSnapshot = m_pImpl->m_Snapshot.m_Valid;
			m_pImpl->StopBackgroundServices();
			m_pImpl->ResetHudState();
			m_pImpl->m_Lyrics.Disable();
			if(HadSnapshot)
				m_pImpl->ApplySnapshot(SNowPlayingSnapshot(), time_get());
		}
		return;
	}

	{
		const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_MUSIC_SERVICES); // 667client
		m_pImpl->EnsureBackgroundServices();
	}
	g_Config.m_ScMusicPlayerColorMode = std::clamp(g_Config.m_ScMusicPlayerColorMode, 0, 1);
	if(m_pImpl->m_LastAppliedColorMode != g_Config.m_ScMusicPlayerColorMode ||
		m_pImpl->m_LastAppliedStaticColor != g_Config.m_ScMusicPlayerStaticColor)
	{
		m_pImpl->m_LastAppliedColorMode = g_Config.m_ScMusicPlayerColorMode;
		m_pImpl->m_LastAppliedStaticColor = g_Config.m_ScMusicPlayerStaticColor;
		m_pImpl->RefreshPaletteForConfig();
	}
	const int64_t Now = time_get();
	if(m_pImpl->m_pVisualizer &&
		(m_pImpl->m_LastVisualizerPollTick == 0 || Now - m_pImpl->m_LastVisualizerPollTick >= time_freq() / 60))
	{
		const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_VISUALIZER); // 667client
		m_pImpl->RefreshVisualizerData();
		m_pImpl->RefreshCurrentSnapshotVisualizer();
		m_pImpl->m_LastVisualizerPollTick = Now;
	}
	if(m_pImpl->m_LastPollTick == 0 || Now - m_pImpl->m_LastPollTick >= time_freq() / 8)
	{
		const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_MEDIA_SESSION); // 667client
		SNowPlayingSnapshot Snapshot;
		if(m_pImpl->m_pProvider && m_pImpl->m_pProvider->Poll(Snapshot))
		{
			m_pImpl->AttachVisualizerData(Snapshot);
			m_pImpl->DebugLogProviderSnapshot(Snapshot);
			m_pImpl->ApplySnapshot(std::move(Snapshot), Now);
		}
		else
		{
			const bool UseStaleSnapshotGrace = m_pImpl->m_Snapshot.m_Valid && Now - m_pImpl->m_LastSnapshotTick <= time_freq() * 2;
			m_pImpl->DebugLogProviderPollFailure(UseStaleSnapshotGrace);
			if(UseStaleSnapshotGrace)
				m_pImpl->RefreshCurrentSnapshotVisualizer();
			else
				m_pImpl->ApplySnapshot(SNowPlayingSnapshot(), Now);
		}
		m_pImpl->m_LastPollTick = Now;
	}

	{
		const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_ARTWORK); // 667client
		m_pImpl->UpdateArtwork(this);
	}
	const bool LyricsAllowed = Client()->State() == IClient::STATE_ONLINE || Client()->State() == IClient::STATE_DEMOPLAYBACK;
	if(LyricsAllowed && g_Config.m_ScMusicPlayerShowLyrics != 0 && m_pImpl->m_Snapshot.m_Valid)
	{
		const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_LYRICS); // 667client
		m_pImpl->m_Lyrics.Update(
			Http(),
			m_pImpl->m_Snapshot.m_Title.c_str(),
			m_pImpl->m_Snapshot.m_Artist.c_str(),
			m_pImpl->m_Snapshot.m_Album.c_str(),
			m_pImpl->m_Snapshot.m_DurationMs,
			m_pImpl->DisplayPositionMs(),
			m_pImpl->m_Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING);
	}
	else
	{
		m_pImpl->m_Lyrics.Disable();
	}
}

void CMusicPlayer::UpdateLayout()
{
	const float HudHeight = HudLayout::CANVAS_HEIGHT;
	const float HudWidth = HudHeight * Graphics()->ScreenAspect();
	const bool HasOverride = HudLayout::HasPositionOverride(HudLayout::MODULE_MUSIC_PLAYER);
	const auto Layout = HudLayout::Get(HudLayout::MODULE_MUSIC_PLAYER, HudWidth, HudHeight);
	const float TextScale = MusicPlayerTextScale();
	const int64_t LayoutNow = time_get();
	const bool LayoutChanged = g_Config.m_ScHudMusicPlayerLayoutMigrated < 5 ||
				   m_pImpl->m_LayoutHudWidth != HudWidth ||
				   m_pImpl->m_LayoutWindowWidth != Graphics()->WindowWidth() ||
				   m_pImpl->m_LayoutTextScale != TextScale ||
				   m_pImpl->m_LayoutHadOverride != HasOverride ||
				   m_pImpl->m_LayoutResolved.m_X != Layout.m_X ||
				   m_pImpl->m_LayoutResolved.m_Y != Layout.m_Y ||
				   m_pImpl->m_LayoutResolved.m_Scale != Layout.m_Scale ||
				   m_pImpl->m_LayoutResolved.m_Mode != Layout.m_Mode ||
				   LayoutNow - m_pImpl->m_LayoutTick >= time_freq();
	if(LayoutChanged)
	{
		m_pImpl->m_LayoutHudWidth = HudWidth;
		m_pImpl->m_LayoutWindowWidth = Graphics()->WindowWidth();
		m_pImpl->m_LayoutTextScale = TextScale;
		m_pImpl->m_LayoutHadOverride = HasOverride;
		m_pImpl->m_LayoutResolved = Layout;
		m_pImpl->m_LayoutTick = LayoutNow;
	}
	struct SHudScreenScope
	{
		IGraphics *m_pGraphics;
		CScreenRect m_Previous;
		SHudScreenScope(IGraphics *pGraphics, float Width, float Height) :
			m_pGraphics(pGraphics),
			m_Previous(pGraphics->GetScreen())
		{
			pGraphics->MapScreenToSize(Width, Height);
		}
		~SHudScreenScope()
		{
			m_pGraphics->MapScreen(m_Previous);
		}
	} HudScreen(Graphics(), HudWidth, HudHeight);
	if(LayoutChanged)
		HudLayout::TryApplyMusicPlayerLegacyPositionFix(HudWidth, HudHeight, TextRender());
	if(LayoutChanged && !HudLayout::HasPositionOverride(HudLayout::MODULE_MUSIC_PLAYER))
	{
		const float LayoutScale = std::clamp(Layout.m_Scale / 100.0f, 0.25f, 3.0f);
		const float LayoutWidthScale = HudWidth / std::max(HudLayout::CANVAS_WIDTH, 0.001f);
		const float MiniTitleFont = 6.0f * LayoutScale * TextScale;
		const float PositionTextSlotWidth = ComputeStableMiniPositionTextSlotWidth(TextRender(), MiniTitleFont, LayoutScale, LayoutWidthScale);
		const SMusicPlayerMetrics Metrics = ComputeMusicPlayerMetrics(Layout, HudWidth, HudHeight, 0.0f, PositionTextSlotWidth, PositionTextSlotWidth, TextScale);
		const float Nudge = 2.5f * HudWidth / std::max(1.0f, (float)Graphics()->WindowWidth());
		HudLayout::SetMusicPlayerResolvedDefaultX((HudWidth - Metrics.m_ExpandedW) * 0.5f + Nudge, HudWidth);
	}
	m_pImpl->UpdateHudReservation(this);
}

void CMusicPlayer::OnRender()
{
	if(!m_pImpl)
		return;
	if(g_Config.m_ScMusicPlayer != 0)
	{
		const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_MUSIC_LAYOUT); // 667client
		UpdateLayout();
	}
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;
	if(GameClient()->m_Menus.IsActive() && !GameClient()->m_Menus.IsIngameGamePage())
		return;

	const BetaProbe::CPartScope ProbeScope(BetaProbe::PART_MUSIC_HUD); // 667client
	RenderMusicPlayer(false);
}

void CMusicPlayer::RenderMusicPlayer(bool ForcePreview)
{
	if(!m_pImpl)
		return;
	if(!ForcePreview && !HudLayout::IsEnabled(HudLayout::MODULE_MUSIC_PLAYER))
		return;
	if(!ForcePreview && g_Config.m_ScMusicPlayer == 0)
		return;
	if(!ForcePreview && g_Config.m_ClFocusMode && g_Config.m_ClFocusModeHideSongPlayer)
		return;

	if(MusicPlayerCardStyle())
	{
		RenderMusicPlayerCard(ForcePreview);
		return;
	}
	// the dock grows out of the pill and draws it while open
	if(!ForcePreview && GameClient()->m_MusicDock.OpenAmount() > 0.0f)
		return;

	// the settings preview shows the song that is playing; the HUD editor always shows the sample
	const bool SampleData = ForcePreview && !(m_RectPreview && m_pImpl->m_Snapshot.m_Valid);
	const SNowPlayingSnapshot PreviewSnapshot = SampleData ? MusicPlayerPreviewSnapshot() : SNowPlayingSnapshot();
	const SNowPlayingSnapshot &Snapshot = SampleData ? PreviewSnapshot : m_pImpl->m_Snapshot;

	const float Height = HudLayout::CANVAS_HEIGHT;
	const float Width = Height * Graphics()->ScreenAspect();
	MapHudScreen(Width, Height);
	const auto Layout = HudLayout::Get(HudLayout::MODULE_MUSIC_PLAYER, Width, Height);
	const float ModuleAlpha = HudLayout::AlphaFactor(HudLayout::MODULE_MUSIC_PLAYER);
	const SGameTimerDisplay GameTimer = BuildGameTimerDisplay(GameClient()->m_Snap.m_pGameInfoObj, Client()->GameTick(g_Config.m_ClDummy), Client()->GameTickSpeed(), ForcePreview);
	const float TextScale = MusicPlayerTextScale();
	const float LayoutScale = std::clamp(Layout.m_Scale / 100.0f, 0.25f, 3.0f);
	const float LayoutWidthScale = Width / std::max(HudLayout::CANVAS_WIDTH, 0.001f);
	const float MiniTitleFont = 6.0f * LayoutScale * TextScale;
	const bool LyricsEnabled = !ForcePreview && g_Config.m_ScMusicPlayerShowLyrics != 0;
	const bool TitleFlash = ForcePreview || m_pImpl->TitleFlashActive();
	const float MiniTextSlotWidth = ComputeMiniTextSlotWidth(TextRender(), Snapshot, GameTimer, MiniTitleFont, LayoutScale, LayoutWidthScale, LyricsEnabled, TitleFlash);
	const int NumBars = MusicPlayerVisualizerColumns();

	const CUIRect UiScreen = *Ui()->Screen();
	const vec2 WindowSize(std::max(1.0f, (float)Graphics()->WindowWidth()), std::max(1.0f, (float)Graphics()->WindowHeight()));
	const float PixelWidth = Width / WindowSize.x * PreviewPixelFactor(Height);
	const vec2 UiMousePos = Ui()->UpdatedMousePos() * vec2(UiScreen.w, UiScreen.h) / WindowSize;
	const vec2 UiToHudScale(Width / std::max(UiScreen.w, 1.0f), Height / std::max(UiScreen.h, 1.0f));
	const vec2 MousePos = UiMousePos * UiToHudScale;
	const bool AllowInteraction = !ForcePreview && (GameClient()->m_Chat.IsActive() || GameClient()->m_Scoreboard.IsMouseUnlocked());

	const float ExpandT = ForcePreview ? 0.0f : m_pImpl->m_ExpandAnim;
	const float HoverT = ForcePreview ? 1.0f : SCUiAnimations::EaseOutCubic(m_pImpl->m_HoverAnim);
	const float Delta = std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f);
	const float AnimatedTextSlotWidth = ForcePreview ?
						MiniTextSlotWidth :
						(m_pImpl->m_CompactTextSlotWidthAnim > 0.0f ? m_pImpl->m_CompactTextSlotWidthAnim : MiniTextSlotWidth);
	const float PositionTextSlotWidth = ComputeStableMiniPositionTextSlotWidth(TextRender(), MiniTitleFont, LayoutScale, LayoutWidthScale);
	const SMusicPlayerMetrics Metrics = ComputeMusicPlayerMetrics(Layout, Width, Height, ExpandT, PositionTextSlotWidth, AnimatedTextSlotWidth, TextScale);
	const bool CompactMiniLayout = ExpandT < 0.001f &&
					       absolute(Metrics.m_ViewRect.w - Metrics.m_CompactRect.w) < 0.001f &&
					       absolute(Metrics.m_ViewRect.h - Metrics.m_CompactRect.h) < 0.001f;
	const float BottomReveal = std::clamp((Metrics.m_ViewRect.h - Metrics.m_CompactH) / std::max(0.001f, Metrics.m_ExpandedH - Metrics.m_CompactH), 0.0f, 1.0f);
	const float TextT = CompactMiniLayout ? 1.0f : SCUiAnimations::EaseOutCubic(std::clamp((BottomReveal - 0.12f) / 0.88f, 0.0f, 1.0f));
	const float ControlsT = SCUiAnimations::EaseOutCubic(std::clamp((BottomReveal - 0.18f) / 0.82f, 0.0f, 1.0f));
	const float Scale = Metrics.m_Scale;
	const float WidthScale = Metrics.m_WidthScale;
	CUIRect View = Metrics.m_ViewRect;
	SnapRectXToPixelGrid(PixelWidth, View.x, View.w);
	const float UiFontScale = UiScreen.h / std::max(Height, 1.0f);

	const SMusicPlayerPalette Palette = SampleData ?
						    BuildPaletteFromAccent(g_Config.m_ScMusicPlayerColorMode == 0 ? color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ScMusicPlayerStaticColor)) : DefaultPreviewAccentForColorMode(g_Config.m_ScMusicPlayerColorMode)) :
						    m_pImpl->m_Palette;
	const bool CoverColorMode = IsCoverVisualizerColorMode();
	const bool StaticVisualizerColorMode = IsStaticVisualizerColorMode();
	ColorRGBA PanelColor = MusicPlayerPanelColor();
	PanelColor.a *= ModuleAlpha;
	ColorRGBA GlowColor = ColorRGBA(0.0f, 0.0f, 0.0f, 0.0f);
	const float OuterPad = 0.42f * Scale + HoverT * 0.48f * Scale;
	const float LyricsTimerFooterH = (!ForcePreview && LyricsEnabled) ? m_pImpl->m_LyricsTimerHeightAnim : ((LyricsEnabled && g_Config.m_ScMusicPlayerShowCurrentTime != 0) ? LyricsBelowTimerBlockHeight(Scale, TextScale) : 0.0f);
	const float LyricsTimerTabW = (!ForcePreview && LyricsEnabled) ? m_pImpl->m_LyricsTimerWidthAnim : 0.0f;
	const bool DrawLyricsTimerTab = LyricsTimerFooterH > 0.05f && (ForcePreview || LyricsTimerTabW > 0.05f);
	bool LockLyricsTimerAnchor = false;
	float LyricsTimerAnchorX = 0.0f;
	if(LyricsEnabled && g_Config.m_ScMusicPlayerShowCurrentTime != 0)
	{
		LockLyricsTimerAnchor = true;
		LyricsTimerAnchorX = MusicPlayerTextColumnCenterX(View, Metrics.m_CompactH, Scale, WidthScale);
		float Shift = (View.x + View.w * 0.5f) - LyricsTimerAnchorX;
		if(PixelWidth > 0.0f)
			Shift = roundf(Shift / PixelWidth) * PixelWidth;
		View.x = std::clamp(View.x - Shift, 0.0f, std::max(0.0f, Width - View.w));
	}

	if(GlowColor.a > 0.001f)
	{
		const float GlowH = View.h + (DrawLyricsTimerTab ? LyricsTimerFooterH * 0.55f : 0.0f);
		const int Corners = HudLayout::BackgroundCorners(IGraphics::CORNER_ALL, View.x - OuterPad, View.y - OuterPad, View.w + OuterPad * 2.0f, GlowH + OuterPad * 2.0f, Width, Height);
		Graphics()->DrawRect(View.x - OuterPad, View.y - OuterPad, View.w + OuterPad * 2.0f, GlowH + OuterPad * 2.0f, GlowColor, Corners, Metrics.m_Rounding + OuterPad);
	}
	CUIRect Content = View;
	Content.Margin(1.70f * Scale, &Content);

	const bool RenderVisualizer = true;
	const float TopBandH = Metrics.m_CompactH;
	const float TopBandY = View.y;
	const float BottomBandY = View.y + TopBandH;
	const float BottomBandH = std::max(0.0f, View.h - TopBandH);
	const float VisualW = MusicPlayerVisualizerWidth(true, Scale, WidthScale, 0.0f);
	const float VisualH = std::max(0.0f, TopBandH - 1.8f * Scale);
	const float ArtSize = std::max(0.0f, TopBandH - 1.7f * Scale);
	const float SideGap = 1.05f * Scale * WidthScale;
	const float CoverPad = SideGap;
	const float VisualPad = SideGap;
	const float ArtInset = (TopBandH - ArtSize) * 0.5f; // concentric with the pill's left end
	const float VisualRightInset = 1.70f * Scale * WidthScale;
	CUIRect ArtRect = {View.x + ArtInset, TopBandY + ArtInset, ArtSize, ArtSize};
	CUIRect VisualRect = RenderVisualizer ?
		CUIRect{View.x + View.w - VisualRightInset - VisualW, TopBandY + (TopBandH - VisualH) * 0.5f, VisualW, VisualH} :
		CUIRect{View.x + View.w, TopBandY, 0.0f, 0.0f};
	CUIRect TextArea = Content;
	TextArea.x = ArtRect.x + ArtRect.w + CoverPad;
	TextArea.w = RenderVisualizer ? std::max(0.0f, VisualRect.x - VisualPad - TextArea.x) : std::max(0.0f, Content.x + Content.w - TextArea.x);
	CUIRect LayoutTextArea = TextArea;
	if(CompactMiniLayout && !LyricsEnabled)
	{
		const float MiniTextInset = 0.35f * Scale * WidthScale;
		const float MiniTextRightInset = 0.25f * Scale * WidthScale;
		LayoutTextArea.x += MiniTextInset;
		LayoutTextArea.w = std::max(0.0f, LayoutTextArea.w - MiniTextInset - MiniTextRightInset);
		const float MiniSlotWidth = std::max(0.0f, AnimatedTextSlotWidth + 0.20f * Scale * WidthScale);
		LayoutTextArea.w = std::min(LayoutTextArea.w, MiniSlotWidth);
	}
	const float LyricsColumnCenterX = TextArea.x + TextArea.w * 0.5f;
	const float LyricsTimerCenterX = LockLyricsTimerAnchor ? LyricsTimerAnchorX : LyricsColumnCenterX;

	{
		const int Corners = HudLayout::BackgroundCorners(IGraphics::CORNER_ALL, View.x, View.y, View.w, View.h, Width, Height);
		if(Corners == IGraphics::CORNER_ALL)
			DrawSmoothRoundedRect(Graphics(), View, std::min(Metrics.m_Rounding, View.h * 0.5f), PanelColor, PixelWidth);
		else // placed against a screen edge: square corners there
			Graphics()->DrawRect(View.x, View.y, View.w, View.h, PanelColor, Corners, std::min(Metrics.m_Rounding, View.h * 0.5f));
	}
	if(DrawLyricsTimerTab)
	{
		const float TabW = ForcePreview ? std::min(View.w * 0.45f, LyricsBelowTimerFont(Scale, TextScale) * 6.5f) : LyricsTimerTabW;
		const CUIRect TimerPill = MakeTimerPillRect(LyricsTimerCenterX - TabW * 0.5f, View.y + View.h, TabW, LyricsTimerFooterH, Scale);
		if(TimerPill.h > 0.05f && TimerPill.w > 0.05f)
			DrawSmoothRoundedRect(Graphics(), TimerPill, TimerPill.h * 0.5f, PanelColor, PixelWidth);
	}

	const float ArtRounding = ArtRect.w * 0.5f; // round cover
	IGraphics::CTextureHandle ArtTexture;
	if(ArtRect.w > 0.0f &&
		!(m_RectPreview && SampleData) &&
		!m_pImpl->m_vArtFrames.empty() &&
		MediaDecoder::GetCurrentFrameTexture(m_pImpl->m_vArtFrames, m_pImpl->m_ArtAnimated, m_pImpl->m_ArtAnimationStart, ArtTexture) &&
		ArtTexture.IsValid())
	{
		Graphics()->DrawRect(ArtRect.x, ArtRect.y, ArtRect.w, ArtRect.h, MixColor(Palette.m_Mid, Palette.m_Dark, 0.42f).WithAlpha(0.38f + 0.08f * HoverT), IGraphics::CORNER_ALL, ArtRounding);
		DrawRoundedTexture(Graphics(), ArtTexture, ArtRect, ArtRounding, m_pImpl->m_ArtWidth, m_pImpl->m_ArtHeight, MusicArtCropProfile(Snapshot.m_ServiceId));
	}
	else if(ArtRect.w > 0.0f)
	{
		Graphics()->DrawRect(ArtRect.x, ArtRect.y, ArtRect.w, ArtRect.h, MixColor(Palette.m_Mid, Palette.m_Dark, 0.42f).WithAlpha(0.38f + 0.08f * HoverT), IGraphics::CORNER_ALL, ArtRounding);
		m_pImpl->EnsureLogoTexture(Graphics());
		DrawRoundedFallbackArt(Graphics(), m_pImpl->m_LogoTexture, ArtRect, Palette, HoverT, Scale, ArtRounding);
	}
	const bool ShowPausedArt = Snapshot.m_Valid && Snapshot.m_PlaybackState == EMusicPlaybackState::PAUSED && ArtRect.w > 0.0f;
	if(ShowPausedArt)
		DrawSmoothRoundedRect(Graphics(), ArtRect, ArtRounding, ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f * ModuleAlpha), PixelWidth);
	if(ArtRect.w > 0.0f)
		DrawSmoothEdgeRing(Graphics(), ArtRect, ArtRounding, ColorRGBA(0.0f, 0.0f, 0.0f, 0.55f * ModuleAlpha), PixelWidth);

	const CUIRect UiViewRect = HudToUiRect(View, UiScreen, Width, Height);
	const bool PlayerHovered = ForcePreview ||
				   (IsPointInsideRect(View, MousePos, 1.5f * Scale) || IsPointInsideRect(UiViewRect, UiMousePos, 1.5f * Scale * UiFontScale));
	const std::string TrackTitle = MusicPlayerPrimaryText(Snapshot);
	const bool ShowGameTimer = !LyricsEnabled && GameTimer.m_Valid && !TitleFlash && (CompactMiniLayout || !PlayerHovered);
	const bool ShowLyricsLine = LyricsEnabled && (!m_pImpl->m_Lyrics.HasSyncedLines() || ExpandT < 0.25f);
	// the title shows while it flashes after a track change or while the card is open; once the flash
	// ends it fades out as the pill closes to the cover and the bars
	bool ShowTitleText = !ShowLyricsLine && !ShowGameTimer;
	float TitleTextAlpha = 1.0f;
	if(ShowTitleText && CompactMiniLayout && !TitleFlash)
	{
		const float FullSlot = ComputeTrackTitleTextSlotWidth(TextRender(), Snapshot, MiniTitleFont, LayoutScale, LayoutWidthScale);
		TitleTextAlpha = std::clamp((AnimatedTextSlotWidth - MiniTextSlotWidth) / std::max(0.001f, FullSlot - MiniTextSlotWidth), 0.0f, 1.0f);
		ShowTitleText = TitleTextAlpha > 0.02f;
	}
	const std::string Title = ShowGameTimer ? GameTimer.m_Text : TrackTitle;
	const std::string Artist = Snapshot.m_Artist.empty() ? Localize("Unknown artist") : Snapshot.m_Artist;
	const float TitleFont = (ShowLyricsLine ? 6.0f : (CompactMiniLayout ? 6.0f : (ShowGameTimer ? 6.6f : 5.25f))) * Scale * TextScale;
	const float ArtistFont = 3.45f * Scale * TextScale;
	const bool ShowArtist = BottomBandH > 1.5f * Scale && TextT > 0.20f;
	CUIRect TitleRect = LayoutTextArea;
	TitleRect.h = TitleFont + (CompactMiniLayout ? 1.2f : 1.8f) * Scale;
	TitleRect.y = TopBandY + (TopBandH - TitleRect.h) * 0.5f;

	const float BottomPadX = 2.0f * Scale * WidthScale;
	const float BottomPadTop = 0.9f * Scale;
	const float ArtistLineH = ArtistFont + 1.1f * Scale;
	CUIRect ArtistRect = {
		View.x + BottomPadX,
		BottomBandY + BottomPadTop,
		std::max(0.0f, View.w - BottomPadX * 2.0f),
		ArtistLineH};
	if(ShowGameTimer)
	{
		const float PixelHeight = Height / WindowSize.y * PreviewPixelFactor(Height);
		TitleRect.x += 2.0f * PixelWidth;
		TitleRect.y -= 1.0f * PixelHeight;
	}

	const float VisualPositionMs = SampleData ? (float)Snapshot.m_PositionMs : m_pImpl->VisualPositionMs(Delta);
	const float PositionMs = VisualPositionMs;

	if(RenderVisualizer)
		m_pImpl->SubmitVisualizerLevels(Snapshot, (int64_t)PositionMs, NumBars);
	ColorRGBA AccentColor(0.92f, 0.93f, 0.96f, 1.0f);

	if(RenderVisualizer)
	{
		// the visualizer in the right end of the pill, in the style picked in the settings
		if(m_RectPreview)
		{
			UiClipEnable(HudToUiRect({View.x, TopBandY, View.w, TopBandH}, UiScreen, Width, Height), Height);
		}
		else
		{
			const float ClipXScale = Graphics()->ScreenWidth() / Width;
			const float ClipYScale = Graphics()->ScreenHeight() / Height;
			Graphics()->ClipEnable(
				(int)(View.x * ClipXScale),
				(int)(TopBandY * ClipYScale),
				(int)(View.w * ClipXScale) + 1,
				(int)(TopBandH * ClipYScale) + 1);
		}

		const bool UseCoverVisualizerColor = CoverColorMode && (m_pImpl->m_HasCoverTint || m_pImpl->m_HasCoverBarTint);
		const float ContentAlpha = std::clamp(0.86f + 0.08f * HoverT, 0.0f, 1.0f);
		const std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &aVisualizerBarColors = m_pImpl->UpdateVisualizerBarColors(NumBars, Delta, UseCoverVisualizerColor);
		const ColorRGBA LineColor = ResolveVisualizerBarColor(
			UseCoverVisualizerColor,
			StaticVisualizerColorMode,
			m_pImpl->m_HasCoverBarTint,
			m_pImpl->m_HasCoverTint,
			aVisualizerBarColors,
			NumBars / 2,
			ContentAlpha);
		AccentColor = LineColor.WithAlpha(1.0f);

		const std::array<float, CImpl::VISUALIZER_BARS> aVisualizerLevels = m_pImpl->VisualizerLevels();
		std::array<ColorRGBA, CImpl::VISUALIZER_BARS> aVisualizerColors;
		for(int i = 0; i < NumBars; i++)
			aVisualizerColors[i] = ResolveVisualizerBarColor(UseCoverVisualizerColor, StaticVisualizerColorMode, m_pImpl->m_HasCoverBarTint, m_pImpl->m_HasCoverTint, aVisualizerBarColors, i, ContentAlpha);
		SMusicVisualizerFrame Frame;
		Frame.m_Rect = VisualRect;
		Frame.m_PadX = 0.8f * Scale * WidthScale;
		Frame.m_pLevels = aVisualizerLevels.data();
		Frame.m_pColors = aVisualizerColors.data();
		Frame.m_NumBars = NumBars;
		Frame.m_LineColor = LineColor;
		Frame.m_Scale = Scale;
		Frame.m_PixelWidth = PixelWidth;
		Frame.m_Delta = Delta;
		Frame.m_pBandPhase = m_pImpl->m_aWavePhase;
		Frame.m_pBandAverage = m_pImpl->m_aWaveAverage;
		Frame.m_pBandEnergy = m_pImpl->m_aWaveEnergy;
		Frame.m_pBarHeight = m_pImpl->m_aBarHeight;
		Frame.m_pBarAverage = m_pImpl->m_aBarAverage;
		DrawVisualizer(Graphics(), Frame);
		if(m_RectPreview)
			Ui()->ClipDisable();
		else
			Graphics()->ClipDisable();
	}

	const float ControlsRenderT = ControlsT;
	const float ProgressFont = 3.0f * Scale * TextScale;
	const CUIRect ProgressRow = {
		View.x + BottomPadX,
		ArtistRect.y + ArtistRect.h + 0.5f * Scale,
		std::max(0.0f, View.w - BottomPadX * 2.0f),
		ProgressFont + 0.8f * Scale};
	const float ProgressTimeW = ProgressFont * 2.8f;
	CUIRect PrevRect;
	CUIRect PlayRect;
	CUIRect NextRect;
	{
		const float ButtonsPad = BottomPadX;
		const float ButtonGap = 1.15f * Scale * WidthScale;
		const float ButtonRowTop = ProgressRow.y + ProgressRow.h + 0.55f * Scale;
		const float ButtonRowBottom = View.y + View.h - 0.85f * Scale;
		const float ButtonRowH = std::max(4.8f * Scale * TextScale, ButtonRowBottom - ButtonRowTop);
		const float ButtonsAreaW = std::max(0.0f, View.w - ButtonsPad * 2.0f);
		const float ButtonW = std::max(0.0f, (ButtonsAreaW - ButtonGap * 2.0f) / 3.0f);
		const float ButtonH = std::min(ButtonRowH, 7.2f * Scale * TextScale);
		const float ButtonsY = ButtonRowTop + std::max(0.0f, (ButtonRowH - ButtonH) * 0.5f);
		PrevRect = {View.x + ButtonsPad, ButtonsY, ButtonW, ButtonH};
		PlayRect = {PrevRect.x + ButtonW + ButtonGap, ButtonsY, ButtonW, ButtonH};
		NextRect = {PlayRect.x + ButtonW + ButtonGap, ButtonsY, ButtonW, ButtonH};
	}
	const CUIRect UiPrevRect = HudToUiRect(PrevRect, UiScreen, Width, Height);
	const CUIRect UiPlayRect = HudToUiRect(PlayRect, UiScreen, Width, Height);
	const CUIRect UiNextRect = HudToUiRect(NextRect, UiScreen, Width, Height);
	const bool ControlsInteractive = AllowInteraction && ControlsT > 0.45f && BottomBandH > 1.0f * Scale;
	const bool Clicked = ControlsInteractive && (Ui()->MouseButtonClicked(0) || Input()->KeyPress(KEY_MOUSE_1));
	const float HitMargin = 1.8f * Scale;
	const float UiHitMargin = 1.8f * Scale * UiFontScale;
	const bool PrevHovered = ControlsInteractive && Snapshot.m_CanPrev &&
				 (IsPointInsideRect(PrevRect, MousePos, HitMargin) || IsPointInsideRect(UiPrevRect, UiMousePos, UiHitMargin));
	const bool PlayHovered = ControlsInteractive && Snapshot.m_CanPlayPause &&
				 (IsPointInsideRect(PlayRect, MousePos, HitMargin) || IsPointInsideRect(UiPlayRect, UiMousePos, UiHitMargin));
	const bool NextHovered = ControlsInteractive && Snapshot.m_CanNext &&
				 (IsPointInsideRect(NextRect, MousePos, HitMargin) || IsPointInsideRect(UiNextRect, UiMousePos, UiHitMargin));

	if(m_pImpl->m_pProvider)
	{
		if(Clicked && PrevHovered)
			m_pImpl->m_pProvider->Previous();
		if(Clicked && PlayHovered)
			m_pImpl->m_pProvider->PlayPause();
		if(Clicked && NextHovered)
			m_pImpl->m_pProvider->Next();
	}

	const CUIRect UiTextArea = HudToUiRect(LayoutTextArea, UiScreen, Width, Height);
	const CUIRect UiTitleRect = HudToUiRect(TitleRect, UiScreen, Width, Height);
	const CUIRect UiArtistRect = HudToUiRect(ArtistRect, UiScreen, Width, Height);

	SLabelProperties Props;
	Props.m_EllipsisAtEnd = true;
	Props.m_MaxWidth = UiTextArea.w;

	CUIRect BelowTimerHud{};
	std::string BelowTimerText;
	bool ShowBelowGameTimer = false;
	const bool ShowLyricsTimer = DrawLyricsTimerTab;
	if(ShowLyricsTimer)
	{
		ShowBelowGameTimer = GameTimer.m_Valid;
		BelowTimerText = ShowBelowGameTimer ? GameTimer.m_Text : FormatMusicPositionMs((int64_t)PositionMs);
		const float TabW = ForcePreview ? std::min(View.w * 0.45f, LyricsBelowTimerFont(Scale, TextScale) * 6.5f) : std::max(LyricsTimerTabW, 1.0f);
		BelowTimerHud = MakeTimerPillRect(LyricsTimerCenterX - TabW * 0.5f, View.y + View.h, TabW, LyricsTimerFooterH, Scale);
	}

	const bool ShowControls = ControlsRenderT > 0.001f && BottomBandH > 1.0f * Scale;
	const bool ShowProgress = ShowControls && Snapshot.m_DurationMs > 0;
	if(ShowProgress)
	{
		const float BarH = 0.9f * Scale;
		const CUIRect Bar = {ProgressRow.x + ProgressTimeW, ProgressRow.y + (ProgressRow.h - BarH) * 0.5f, std::max(0.0f, ProgressRow.w - ProgressTimeW * 2.0f), BarH};
		const float Fill = std::clamp(PositionMs / (float)Snapshot.m_DurationMs, 0.0f, 1.0f);
		Graphics()->DrawRect(Bar.x, Bar.y, Bar.w, Bar.h, ColorRGBA(1.0f, 1.0f, 1.0f, 0.16f * ControlsRenderT * ModuleAlpha), IGraphics::CORNER_ALL, BarH * 0.5f);
		if(Fill > 0.0f)
			Graphics()->DrawRect(Bar.x, Bar.y, std::max(BarH, Bar.w * Fill), Bar.h, AccentColor.WithAlpha(0.95f * ControlsRenderT * ModuleAlpha), IGraphics::CORNER_ALL, BarH * 0.5f);
	}
	if(ShowControls)
	{
		// play/pause sits in a filled light circle
		const float D = std::min(PlayRect.w, PlayRect.h);
		const float Grow = PlayHovered ? 0.06f * D : 0.0f;
		const CUIRect PlayCircle = {PlayRect.x + (PlayRect.w - D) * 0.5f - Grow, PlayRect.y + (PlayRect.h - D) * 0.5f - Grow, D + Grow * 2.0f, D + Grow * 2.0f};
		DrawSmoothRoundedRect(Graphics(), PlayCircle, PlayCircle.h * 0.5f, ColorRGBA(0.95f, 0.96f, 0.97f, (Snapshot.m_CanPlayPause ? 1.0f : 0.5f) * ControlsRenderT * ModuleAlpha), PixelWidth);
	}

	MapUiScreen(Height);
	const float UiTitleFont = TitleFont * UiFontScale;
	if(ShowLyricsLine)
	{
		const CUIRect LyricsClip = PreviewClipRect(UiTitleRect, Height);
		m_pImpl->m_Lyrics.Render(TextRender(), Ui(), UiTitleRect, UiTitleFont, Delta, &LyricsClip);
	}
	else if(ShowGameTimer || ShowTitleText)
	{
		ColorRGBA TitleColor = ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f).WithAlpha(0.98f * (ShowGameTimer ? 1.0f : TitleTextAlpha));
		if(ShowGameTimer && GameTimer.m_Warning)
			TitleColor = ColorRGBA(1.0f, 0.25f, 0.25f, GameTimer.m_Blink ? 0.5f : 1.0f);
		TextRender()->TextColor(TitleColor);
		const float TitleWidth = MusicPlayerTextWidth(TextRender(), UiTitleFont, Title.c_str());
		if(ShowGameTimer)
		{
			if(CompactMiniLayout)
			{
				if(TitleWidth > UiTitleRect.w)
				{
					CUIRect ClipRect = UiTitleRect;
					UiClipEnable(ClipRect, Height);
					const float CenteredX = ClipRect.x + (ClipRect.w - TitleWidth) * 0.5f;
					m_pImpl->m_TitleText.Draw(TextRender(), CenteredX, ClipRect.y + (ClipRect.h - UiTitleFont) * 0.5f, UiTitleFont, Title.c_str());
					Ui()->ClipDisable();
				}
				else
				{
					m_pImpl->m_TitleText.Draw(TextRender(), UiTitleRect.x + (UiTitleRect.w - TitleWidth) * 0.5f, UiTitleRect.y + (UiTitleRect.h - UiTitleFont) * 0.5f, UiTitleFont, Title.c_str());
				}
			}
			else if(TitleWidth > UiTitleRect.w)
			{
				CUIRect ClipRect = UiTitleRect;
				UiClipEnable(ClipRect, Height);
				const float RightAlignedX = ClipRect.x + ClipRect.w - TitleWidth;
				m_pImpl->m_TitleText.Draw(TextRender(), RightAlignedX, ClipRect.y + (ClipRect.h - UiTitleFont) * 0.5f, UiTitleFont, Title.c_str());
				Ui()->ClipDisable();
			}
			else
			{
				m_pImpl->m_TitleText.Draw(TextRender(), UiTitleRect.x + UiTitleRect.w - TitleWidth, UiTitleRect.y + (UiTitleRect.h - UiTitleFont) * 0.5f, UiTitleFont, Title.c_str());
			}
		}
		else
		{
			const float ScrollThreshold = UiTitleRect.w - 2.0f * UiFontScale;
			if(TitleWidth > ScrollThreshold)
			{
				CUIRect ClipRect = UiTitleRect;
				UiClipEnable(ClipRect, Height);
				const float Overflow = TitleWidth - ClipRect.w;
				const float PauseTime = 0.65f;
				const float TravelTime = std::max(1.4f, Overflow / std::max(18.0f * UiFontScale, 1.0f));
				const float Segment = TravelTime + PauseTime;
				const float Cycle = Segment * 2.0f;
				const float T = fmodf((float)(time_get() / (double)time_freq()), Cycle);
				float Offset = 0.0f;
				if(T < Segment)
				{
					const float MoveT = std::clamp((T - PauseTime) / std::max(TravelTime, 0.001f), 0.0f, 1.0f);
					Offset = -Overflow * EaseInOutCubic(MoveT);
				}
				else
				{
					const float BackT = T - Segment;
					const float MoveT = std::clamp((BackT - PauseTime) / std::max(TravelTime, 0.001f), 0.0f, 1.0f);
					Offset = -Overflow * (1.0f - EaseInOutCubic(MoveT));
				}
				m_pImpl->m_TitleText.Draw(TextRender(), ClipRect.x + Offset, ClipRect.y + (ClipRect.h - UiTitleFont) * 0.5f, UiTitleFont, Title.c_str());
				Ui()->ClipDisable();
			}
			else
			{
				Ui()->DoLabel(&UiTitleRect, Title.c_str(), UiTitleFont, TEXTALIGN_MC, Props);
			}
		}
	}
	if(LyricsEnabled && ShowLyricsTimer)
	{
		const CUIRect UiBelowTimer = HudToUiRect(BelowTimerHud, UiScreen, Width, Height);
		const float BelowFontUi = LyricsBelowTimerFont(Scale, TextScale) * UiFontScale;
		const float HeightT = std::clamp(LyricsTimerFooterH / std::max(0.001f, LyricsBelowTimerBlockHeight(Scale, TextScale)), 0.0f, 1.0f);
		ColorRGBA BelowColor = ColorRGBA(1.0f, 1.0f, 1.0f, 0.92f * HeightT);
		if(ShowBelowGameTimer && GameTimer.m_Warning)
			BelowColor = ColorRGBA(1.0f, 0.25f, 0.25f, (GameTimer.m_Blink ? 0.5f : 1.0f) * HeightT);
		TextRender()->TextColor(BelowColor);
		const float BelowWidth = MusicPlayerTextWidth(TextRender(), BelowFontUi, BelowTimerText.c_str());
		m_pImpl->m_TimerText.Draw(
			TextRender(),
			UiBelowTimer.x + (UiBelowTimer.w - BelowWidth) * 0.5f,
			UiBelowTimer.y + (UiBelowTimer.h - BelowFontUi) * 0.5f,
			BelowFontUi,
			BelowTimerText.c_str());
	}
	if(ShowArtist)
	{
		SLabelProperties ArtistProps = Props;
		ArtistProps.m_MaxWidth = UiArtistRect.w;
		TextRender()->TextColor(MixColor(Palette.m_Light, ColorRGBA(0.78f, 0.81f, 0.86f, 1.0f), 0.35f).WithAlpha(0.94f * TextT));
		Ui()->DoLabel(&UiArtistRect, Artist.c_str(), ArtistFont * UiFontScale, TEXTALIGN_MC, ArtistProps);
	}
	if(ShowPausedArt)
	{
		const CUIRect UiArtRect = HudToUiRect(ArtRect, UiScreen, Width, Height);
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.92f * ModuleAlpha));
		Ui()->DoLabel(&UiArtRect, FontIcon::PAUSE, UiArtRect.h * 0.42f, TEXTALIGN_MC);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	}
	if(ShowProgress)
	{
		const float UiProgressFont = ProgressFont * UiFontScale;
		TextRender()->TextColor(ColorRGBA(0.70f, 0.73f, 0.78f, 0.95f * ControlsRenderT));
		CUIRect LeftTime = HudToUiRect({ProgressRow.x, ProgressRow.y, ProgressTimeW - 0.6f * Scale, ProgressRow.h}, UiScreen, Width, Height);
		CUIRect RightTime = HudToUiRect({ProgressRow.x + ProgressRow.w - ProgressTimeW + 0.6f * Scale, ProgressRow.y, ProgressTimeW - 0.6f * Scale, ProgressRow.h}, UiScreen, Width, Height);
		Ui()->DoLabel(&LeftTime, FormatMusicPositionMs((int64_t)PositionMs).c_str(), UiProgressFont, TEXTALIGN_ML);
		Ui()->DoLabel(&RightTime, FormatMusicPositionMs(Snapshot.m_DurationMs).c_str(), UiProgressFont, TEXTALIGN_MR);
	}
	if(ShowControls)
	{
		auto RenderButtonIcon = [&](const CUIRect &Rect, const char *pIcon, bool Enabled, bool Hovered, bool Filled) {
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			ColorRGBA IconColor = Enabled ? MixColor(ColorRGBA(0.90f, 0.92f, 0.96f, 1.0f), ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f), Hovered ? 0.65f : 0.0f) : ColorRGBA(0.46f, 0.49f, 0.54f, 1.0f);
			if(Filled)
				IconColor = ColorRGBA(0.04f, 0.04f, 0.05f, 1.0f);
			IconColor.a = Enabled ? ControlsRenderT * (Hovered || Filled ? 1.0f : 0.88f) : ControlsRenderT * 0.72f;
			TextRender()->TextColor(IconColor);
			const float IconScale = Filled ? 0.46f : (Hovered ? 0.82f : 0.76f);
			Ui()->DoLabel(&Rect, pIcon, Rect.h * IconScale, TEXTALIGN_MC);
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		};
		RenderButtonIcon(UiPrevRect, FontIcon::BACKWARD_STEP, Snapshot.m_CanPrev, PrevHovered, false);
		RenderButtonIcon(UiPlayRect, Snapshot.m_PlaybackState == EMusicPlaybackState::PLAYING ? FontIcon::PAUSE : FontIcon::PLAY, Snapshot.m_CanPlayPause, PlayHovered, true);
		RenderButtonIcon(UiNextRect, FontIcon::FORWARD_STEP, Snapshot.m_CanNext, NextHovered, false);
	}

	MapHudScreen(Width, Height);
	TextRender()->TextColor(TextRender()->DefaultTextColor());
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
}

void CMusicPlayer::RenderMusicPlayerCard(bool ForcePreview)
{
	const bool SampleData = ForcePreview && !(m_RectPreview && m_pImpl->m_Snapshot.m_Valid);
	const SNowPlayingSnapshot PreviewSnapshot = SampleData ? MusicPlayerPreviewSnapshot() : SNowPlayingSnapshot();
	const SNowPlayingSnapshot &Snapshot = SampleData ? PreviewSnapshot : m_pImpl->m_Snapshot;
	if(!Snapshot.m_Valid)
		return;

	const float Height = HudLayout::CANVAS_HEIGHT;
	const float Width = Height * Graphics()->ScreenAspect();
	MapHudScreen(Width, Height);
	const float ModuleAlpha = HudLayout::AlphaFactor(HudLayout::MODULE_MUSIC_PLAYER);
	const float Delta = std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f);
	const CUIRect Card = MusicPlayerCardRect(Width, Height);
	const float Scale = Card.h / 24.0f;
	const float Pad = 3.0f * Scale;
	const CUIRect UiScreen = *Ui()->Screen();
	const float UiFontScale = UiScreen.h / std::max(Height, 1.0f);

	Graphics()->DrawRect(Card.x, Card.y, Card.w, Card.h, ColorRGBA(0.09f, 0.09f, 0.11f, 0.88f * ModuleAlpha), IGraphics::CORNER_ALL, 4.0f * Scale);

	const CUIRect ArtRect = {Card.x + Pad, Card.y + Pad, Card.h - Pad * 2.0f, Card.h - Pad * 2.0f};
	const float ArtRounding = 2.5f * Scale;
	const SMusicPlayerPalette Palette = SampleData ?
						    BuildPaletteFromAccent(g_Config.m_ScMusicPlayerColorMode == 0 ? color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ScMusicPlayerStaticColor)) : DefaultPreviewAccentForColorMode(g_Config.m_ScMusicPlayerColorMode)) :
						    m_pImpl->m_Palette;
	IGraphics::CTextureHandle ArtTexture;
	if(!(m_RectPreview && SampleData) &&
		!m_pImpl->m_vArtFrames.empty() &&
		MediaDecoder::GetCurrentFrameTexture(m_pImpl->m_vArtFrames, m_pImpl->m_ArtAnimated, m_pImpl->m_ArtAnimationStart, ArtTexture) &&
		ArtTexture.IsValid())
	{
		DrawRoundedTexture(Graphics(), ArtTexture, ArtRect, ArtRounding, m_pImpl->m_ArtWidth, m_pImpl->m_ArtHeight, MusicArtCropProfile(Snapshot.m_ServiceId));
	}
	else
	{
		Graphics()->DrawRect(ArtRect.x, ArtRect.y, ArtRect.w, ArtRect.h, MixColor(Palette.m_Mid, Palette.m_Dark, 0.42f).WithAlpha(0.5f * ModuleAlpha), IGraphics::CORNER_ALL, ArtRounding);
		m_pImpl->EnsureLogoTexture(Graphics());
		DrawRoundedFallbackArt(Graphics(), m_pImpl->m_LogoTexture, ArtRect, Palette, 0.0f, Scale, ArtRounding);
	}

	const int NumBars = MusicPlayerVisualizerColumns();
	const float PositionMs = SampleData ? (float)Snapshot.m_PositionMs : m_pImpl->VisualPositionMs(Delta);
	m_pImpl->SubmitVisualizerLevels(Snapshot, (int64_t)PositionMs, NumBars);
	const bool UseCoverColor = IsCoverVisualizerColorMode() && (m_pImpl->m_HasCoverTint || m_pImpl->m_HasCoverBarTint);
	const std::array<ColorRGBA, COVER_BAR_TINT_CELLS> &aBarColors = m_pImpl->UpdateVisualizerBarColors(NumBars, Delta, UseCoverColor);
	auto BarColor = [&](int Index) {
		return ResolveVisualizerBarColor(UseCoverColor, IsStaticVisualizerColorMode(), m_pImpl->m_HasCoverBarTint, m_pImpl->m_HasCoverTint, aBarColors, Index, 1.0f);
	};

	const float VisualW = 13.0f * Scale;
	const float VisualH = 8.0f * Scale;
	const CUIRect VisualRect = {Card.x + Card.w - Pad - 1.0f * Scale - VisualW, Card.y + Pad + 1.0f * Scale, VisualW, VisualH};
	const std::array<float, CImpl::VISUALIZER_BARS> aLevels = m_pImpl->VisualizerLevels();
	std::array<ColorRGBA, CImpl::VISUALIZER_BARS> aColors;
	for(int i = 0; i < NumBars; i++)
		aColors[i] = BarColor(i);
	SMusicVisualizerFrame Frame;
	Frame.m_Rect = VisualRect;
	Frame.m_pLevels = aLevels.data();
	Frame.m_pColors = aColors.data();
	Frame.m_NumBars = NumBars;
	Frame.m_LineColor = BarColor(NumBars / 2);
	Frame.m_Alpha = ModuleAlpha;
	Frame.m_Scale = Scale;
	Frame.m_PixelWidth = Width / std::max(1.0f, (float)Graphics()->WindowWidth()) * PreviewPixelFactor(Height);
	Frame.m_Delta = Delta;
	Frame.m_pBandPhase = m_pImpl->m_aWavePhase;
	Frame.m_pBandAverage = m_pImpl->m_aWaveAverage;
	Frame.m_pBandEnergy = m_pImpl->m_aWaveEnergy;
	Frame.m_pBarHeight = m_pImpl->m_aBarHeight;
	Frame.m_pBarAverage = m_pImpl->m_aBarAverage;
	DrawVisualizer(Graphics(), Frame);

	const float TextX = ArtRect.x + ArtRect.w + 3.0f * Scale;
	const float ProgressH = 1.3f * Scale;
	const CUIRect ProgressRect = {TextX, Card.y + Card.h - Pad - 1.5f * Scale - ProgressH, Card.x + Card.w - Pad - 1.0f * Scale - TextX, ProgressH};
	const float Progress = Snapshot.m_DurationMs > 0 ? std::clamp(PositionMs / (float)Snapshot.m_DurationMs, 0.0f, 1.0f) : 0.0f;
	Graphics()->DrawRect(ProgressRect.x, ProgressRect.y, ProgressRect.w, ProgressRect.h, ColorRGBA(1.0f, 1.0f, 1.0f, 0.14f * ModuleAlpha), IGraphics::CORNER_ALL, ProgressH * 0.5f);
	if(Progress > 0.0f)
		Graphics()->DrawRect(ProgressRect.x, ProgressRect.y, std::max(ProgressH, ProgressRect.w * Progress), ProgressRect.h, BarColor(0).WithAlpha(ModuleAlpha), IGraphics::CORNER_ALL, ProgressH * 0.5f);

	const float TitleFont = 5.0f * Scale;
	const float ArtistFont = 3.5f * Scale;
	const CUIRect TitleRect = {TextX, Card.y + Pad + 0.6f * Scale, VisualRect.x - 2.0f * Scale - TextX, TitleFont + 1.0f * Scale};
	const CUIRect ArtistRect = {TextX, TitleRect.y + TitleRect.h + 0.6f * Scale, TitleRect.w, ArtistFont + 1.0f * Scale};
	const CUIRect UiTitleRect = HudToUiRect(TitleRect, UiScreen, Width, Height);
	const CUIRect UiArtistRect = HudToUiRect(ArtistRect, UiScreen, Width, Height);
	const std::string Title = MusicPlayerPrimaryText(Snapshot);
	const std::string Artist = Snapshot.m_Artist.empty() ? Localize("Unknown artist") : Snapshot.m_Artist;

	MapUiScreen(Height);
	SLabelProperties Props;
	Props.m_EllipsisAtEnd = true;
	Props.m_MaxWidth = UiTitleRect.w;
	TextRender()->SetSelectedFace("Inter 24pt SemiBold");
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.98f * ModuleAlpha));
	Ui()->DoLabel(&UiTitleRect, Title.c_str(), TitleFont * UiFontScale, TEXTALIGN_ML, Props);
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	Props.m_MaxWidth = UiArtistRect.w;
	TextRender()->TextColor(ColorRGBA(0.72f, 0.74f, 0.78f, 0.9f * ModuleAlpha));
	Ui()->DoLabel(&UiArtistRect, Artist.c_str(), ArtistFont * UiFontScale, TEXTALIGN_ML, Props);

	MapHudScreen(Width, Height);
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CMusicPlayer::MapHudScreen(float Width, float Height)
{
	if(!m_RectPreview)
	{
		Graphics()->MapScreenToSize(Width, Height);
		return;
	}
	const CUIRect *pUiScreen = Ui()->Screen();
	const float Scale = m_RectPreviewScale;
	Graphics()->MapScreen(CScreenRect(-m_RectPreviewOffset / Scale, (vec2(pUiScreen->w, pUiScreen->h) - m_RectPreviewOffset) / Scale));
}

// the labels are laid out in UI units of the full-screen HUD, which are HUD units times UiScreen.h / Height
void CMusicPlayer::MapUiScreen(float Height)
{
	if(!m_RectPreview)
	{
		Ui()->MapScreen();
		return;
	}
	const CUIRect *pUiScreen = Ui()->Screen();
	const float Factor = (pUiScreen->h / std::max(Height, 1.0f)) / m_RectPreviewScale;
	Graphics()->MapScreen(CScreenRect(-m_RectPreviewOffset * Factor, (vec2(pUiScreen->w, pUiScreen->h) - m_RectPreviewOffset) * Factor));
}

// how many full-screen HUD pixels one screen pixel of the preview covers
float CMusicPlayer::PreviewPixelFactor(float Height) const
{
	if(!m_RectPreview)
		return 1.0f;
	return (Ui()->Screen()->h / std::max(Height, 1.0f)) / m_RectPreviewScale;
}

// a rect laid out in UI units of the full-screen HUD, where it shows in the UI screen
CUIRect CMusicPlayer::PreviewClipRect(const CUIRect &UiRect, float Height) const
{
	if(!m_RectPreview)
		return UiRect;
	const float Factor = m_RectPreviewScale / (Ui()->Screen()->h / std::max(Height, 1.0f));
	return {m_RectPreviewOffset.x + UiRect.x * Factor, m_RectPreviewOffset.y + UiRect.y * Factor, UiRect.w * Factor, UiRect.h * Factor};
}

void CMusicPlayer::UiClipEnable(const CUIRect &UiRect, float Height)
{
	const CUIRect Clip = PreviewClipRect(UiRect, Height);
	Ui()->ClipEnable(&Clip);
}

void CMusicPlayer::RenderSettingsPreview(const CUIRect &Rect)
{
	if(!m_pImpl || Rect.w <= 0.0f || Rect.h <= 0.0f)
		return;
	const CUIRect HudRect = GetHudEditorRect(true);
	if(HudRect.w <= 0.0f || HudRect.h <= 0.0f)
		return;

	// twice its size on the HUD, smaller when the rect is too small for that
	const CUIRect *pUiScreen = Ui()->Screen();
	const float HudToUi = pUiScreen->h / HudLayout::CANVAS_HEIGHT;
	const float Pad = 6.0f;
	float Scale = HudToUi * 2.0f;
	Scale = std::min(Scale, (Rect.h - Pad * 2.0f) / HudRect.h);
	Scale = std::min(Scale, (Rect.w - Pad * 2.0f) / (HudRect.w * 1.2f)); // room for a longer title
	Scale = std::max(Scale, 0.1f);

	// on whole screen pixels, so the pill edges stay as crisp as on the HUD
	const vec2 PixelSize(pUiScreen->w / std::max(1.0f, (float)Graphics()->WindowWidth()), pUiScreen->h / std::max(1.0f, (float)Graphics()->WindowHeight()));
	vec2 Offset(Rect.x + Rect.w * 0.5f - (HudRect.x + HudRect.w * 0.5f) * Scale, Rect.y + Rect.h * 0.5f - (HudRect.y + HudRect.h * 0.5f) * Scale);
	Offset.x = std::round(Offset.x / PixelSize.x) * PixelSize.x;
	Offset.y = std::round(Offset.y / PixelSize.y) * PixelSize.y;

	m_RectPreview = true;
	m_RectPreviewOffset = Offset;
	m_RectPreviewScale = Scale;
	Ui()->ClipEnable(&Rect);
	RenderMusicPlayer(true);
	Ui()->ClipDisable();
	m_RectPreview = false;

	Ui()->MapScreen();
	TextRender()->TextColor(TextRender()->DefaultTextColor());
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
}

float MusicPlayerLegacyHudAnchorOffsetCanvasX(ITextRender *pTextRender, int LayoutScale, float HudWidth, float TextScale, bool *pOutReady)
{
	if(pOutReady)
		*pOutReady = false;
	if(!pTextRender)
		return 0.0f;

	const float Width = std::max(HudWidth, 1.0f);
	const float Scale = std::clamp(LayoutScale / 100.0f, 0.25f, 3.0f);
	const float WidthScale = Width / std::max(HudLayout::CANVAS_WIDTH, 0.001f);
	const float TitleFont = 6.0f * Scale * TextScale;
	const float PositionTextSlotWidth = ComputeStableMiniPositionTextSlotWidth(pTextRender, TitleFont, Scale, WidthScale);
	if(PositionTextSlotWidth < TitleFont * 2.0f)
		return 0.0f;

	const int NumBars = MusicPlayerVisualizerColumns();
	const float BarGaps = (float)std::max(0, NumBars - 1);
	const float MiniVisualW = (0.82f * 2.0f + NumBars * 1.65f + BarGaps * 0.88f) * Scale * WidthScale;
	const float CompactH = std::max(9.0f * Scale, TitleFont + 3.0f * Scale);
	const float ArtSize = std::max(0.0f, CompactH - 1.7f * Scale);
	const float CompactW = std::min(Width, std::max(18.0f * Scale * WidthScale,
		(2.35f * 2.0f + 1.25f + 1.35f) * Scale * WidthScale + PositionTextSlotWidth + MiniVisualW + ArtSize));
	const float ExpandedArtSize = std::min(25.0f * Scale - 1.6f * Scale, 15.4f * Scale);
	const float ExpandedVisualW = (0.15f * 2.0f + NumBars * 1.55f + BarGaps * 1.10f + 1.6f) * Scale * WidthScale;
	const float ExpandedTextLeftInset = (1.7f + 1.25f) * Scale * WidthScale + ExpandedArtSize;
	const float ExpandedTextRightInset = 3.1f * Scale * WidthScale + ExpandedVisualW;
	float AnchorExpandedW = std::max(104.0f * Scale * WidthScale, PositionTextSlotWidth + 2.0f * std::max(ExpandedTextLeftInset, ExpandedTextRightInset));
	AnchorExpandedW = std::min(Width, std::max(CompactW, AnchorExpandedW));

	if(pOutReady)
		*pOutReady = true;
	return 0.5f * (AnchorExpandedW - CompactW) * (HudLayout::CANVAS_WIDTH / Width);
}

void MusicPlayerDrawSmoothRoundedRect(IGraphics *pGraphics, const CUIRect &Rect, float Radius, ColorRGBA Color, float PixelSize)
{
	DrawSmoothRoundedRect(pGraphics, Rect, Radius, Color, PixelSize);
}
