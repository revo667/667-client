#ifndef GAME_CLIENT_COMPONENTS_SIXCLIENT_MUSIC_PLAYER_LYRICS_H
#define GAME_CLIENT_COMPONENTS_SIXCLIENT_MUSIC_PLAYER_LYRICS_H

#include <base/color.h>

#include <engine/textrender.h>

#include <game/client/ui_rect.h>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class IHttpRequest;
class CUi;
class IHttp;
struct _json_value;

float MusicPlayerTextWidth(ITextRender *pTextRender, float FontSize, const char *pText);
// Widths depend on the font; drop them on reset, resize and when the lyrics layout is rebuilt
void MusicPlayerClearTextWidthCache();

class CMusicPlayerLyrics
{
public:
	enum class EDisplayState
	{
		Idle,
		Loading,
		Ready,
		NotFound,
		Offline,
	};

	struct SLine
	{
		int64_t m_StartMs = 0;
		std::string m_Text;
	};

	struct SLineWindow
	{
		bool m_HasLines = false;
		std::string m_Previous;
		std::string m_Current;
		std::string m_Next;
		float m_Progress = 0.0f;
	};

	void Reset();
	void ClearActiveTrack();
	void ClearLayoutState();
	void Disable();
	void Update(IHttp *pHttp, const char *pTitle, const char *pArtist, const char *pAlbum, int64_t DurationMs, int64_t SnapshotPositionMs, bool Playing);
	void AbortRequest();

	EDisplayState State() const { return m_DisplayState; }
	bool IsActive() const { return !m_ActiveKey.empty() || m_pRequest != nullptr; }
	bool HasSyncedLines() const { return !m_vLines.empty(); }
	int64_t CurrentPositionMs() const;
	SLineWindow LineWindow() const;

	static float LyricsTextSlotWidth(float Scale, float WidthScale);
	static bool ParseSyncedLyrics(const char *pSyncedLyrics, std::vector<SLine> &vOut);

	void TickDisplay(float Delta);
	float PreferredTextSlotWidth(ITextRender *pTextRender, float FontSize, float MaxWidth, float Scale, float WidthScale) const;

	// pClipRect is where the line may show on screen when that is not Area, as in the settings preview
	void Render(ITextRender *pTextRender, CUi *pUi, const CUIRect &Area, float FontSize, float Delta, const CUIRect *pClipRect = nullptr);
	// Text containers are tied to the glyph atlas; drop them on resize and shutdown
	void ResetTextCache();

private:
	static constexpr int LINE_NONE = -99;
	static constexpr int FALLBACK_NO_CONNECTION = -22;
	static constexpr int FALLBACK_ELLIPSIS = -21;
	static constexpr int FALLBACK_NOT_FOUND = -20;
	static constexpr int FALLBACK_TITLE = -19;
	static constexpr int FALLBACK_BRAND = -18;
	static constexpr int64_t NOT_FOUND_HOLD_MS = 5000;
	static constexpr int64_t OFFLINE_HOLD_MS = 5000;
	static constexpr int64_t BACKWARDS_SEEK_THRESHOLD_MS = 800;
	static constexpr int64_t SEARCH_MAX_DURATION_DIFF_MS = 10000;
	static constexpr int MAX_RETRIES = 3;

	struct SCacheEntry
	{
		EDisplayState m_State = EDisplayState::NotFound;
		std::vector<SLine> m_vLines;
	};

	struct SCharMetric
	{
		int m_ByteOffset = 0;
		int m_ByteLength = 0;
		float m_PrefixWidth = 0.0f;
	};

	static std::string BuildCacheKey(const char *pTitle, const char *pArtist, int64_t DurationMs);
	static bool CacheKeyMatches(const std::string &Key, const char *pTitle, const char *pArtist);
	static bool ParseLrcTimestamp(const char *pText, int64_t &OutMs, const char **ppEnd);
	static void MergeConsecutiveIdenticalLines(std::vector<SLine> &vLines);
	static bool IsCountdownIndex(int Index) { return Index >= -3 && Index <= -1; }
	static bool IsFallbackIndex(int Index)
	{
		return Index == FALLBACK_NO_CONNECTION || Index == FALLBACK_ELLIPSIS || Index == FALLBACK_NOT_FOUND || Index == FALLBACK_TITLE || Index == FALLBACK_BRAND;
	}
	static bool IsMutedFallback(int Index)
	{
		return Index == FALLBACK_NO_CONNECTION || Index == FALLBACK_ELLIPSIS || Index == FALLBACK_NOT_FOUND;
	}
	static int CountdownDigit(int Index) { return -Index; }
	const char *FallbackText(int Index) const;
	int ResolveDisplayLineIndex() const;
	void ApplyCacheEntry(const SCacheEntry &Entry);
	void StartRequest(IHttp *pHttp, const char *pTitle, const char *pArtist, const char *pAlbum, int64_t DurationMs);
	// 0 = exact get, 1 = search by cleaned title + primary artist, 2 = free text search
	void StartSearchRequest(int Stage);
	void RunRequest(const char *pUrl);
	bool PickSearchResult(const _json_value *pRoot, std::vector<SLine> &vOut) const;
	void ProcessRequest();
	void SyncMediaClock(int64_t SnapshotPositionMs, int64_t DurationMs, bool Playing, bool ForceReset);
	void EnsureLayout(ITextRender *pTextRender, float FontSize, int LineIndex);
	int FindLineIndex(int64_t PositionMs) const;
	float LineProgress(int LineIndex, int64_t PositionMs) const;
	float CountdownProgress(int CountdownIndex, int64_t RemainingMs) const;
	void BuildColorSplits(float ProgressChars, float Alpha, std::vector<STextColorSplit> &vOut) const;
	float PlayheadXInLine(float ProgressChars) const;
	float ComputeTextStartX(float AreaLeft, float AreaWidth, float CenterX, float PlayheadX) const;

	std::string m_ActiveKey;
	std::string m_RequestKey;
	std::string m_TrackTitle;
	EDisplayState m_DisplayState = EDisplayState::Idle;
	std::vector<SLine> m_vLines;
	std::shared_ptr<IHttpRequest> m_pRequest;
	IHttp *m_pHttp = nullptr;
	int m_RequestStage = 0;
	std::string m_RequestTitle;
	std::string m_RequestArtist;
	std::string m_RequestCleanTitle; // "(Official Video)", "(feat. X)", "- Remastered" and the like removed
	std::string m_RequestPrimaryArtist; // first artist only, from the title for "Artist - Title" videos
	int64_t m_RequestDurationMs = 0;
	int m_RetryCount = 0;
	int64_t m_RetryTick = 0;
	std::unordered_map<std::string, SCacheEntry> m_Cache;
	float m_NotFoundDisplayMs = 0.0f;
	float m_OfflineDisplayMs = 0.0f;
	float m_TitleMarqueeOffset = 0.0f;

	int64_t m_ClockPositionMs = 0;
	int64_t m_ClockTick = 0;
	bool m_ClockPlaying = false;
	int64_t m_ClockDurationMs = 0;

	int m_CurrentLineIndex = LINE_NONE;
	int m_OutgoingLineIndex = LINE_NONE;
	float m_LineTransitionT = 1.0f;

	std::string m_LayoutText;
	float m_LayoutFontSize = 0.0f;
	std::vector<SCharMetric> m_vCharMetrics;
	std::vector<STextColorSplit> m_vColorSplits;
	float m_BaseLineWidth = 0.0f;
	bool m_LayoutValid = false;

	// The current and the outgoing line, rebuilt only when their text or colors change
	struct SCachedLine
	{
		STextContainerIndex m_Container;
		std::string m_Text;
		float m_FontSize = 0.0f;
		ColorRGBA m_DefaultColor;
		std::vector<STextColorSplit> m_vColorSplits;
	};
	SCachedLine m_aCachedLines[2];
	ITextRender *m_pCacheTextRender = nullptr;
};

#endif
