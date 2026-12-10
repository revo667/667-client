#include "music_player_lyrics.h"

#include <base/dbg.h>
#include <base/math.h>
#include <base/str.h>
#include <base/time.h>

#include <engine/http.h>
#include <engine/shared/json.h>
#include <engine/textrender.h>

#include <game/client/components/sixclient/version.h>
#include <game/client/sc_ui_animations.h>
#include <game/client/ui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <utility>

namespace
{
	static constexpr float LYRICS_SLOT_WIDTH = 70.0f;
	static constexpr float LYRICS_LINE_SLIDE_MS = 260.0f;
	static constexpr float LYRICS_TITLE_MARQUEE_GAP_FACTOR = 2.5f;
	static constexpr ColorRGBA LYRICS_PASSED_COLOR(1.0f, 1.0f, 1.0f, 1.0f);
	static constexpr ColorRGBA LYRICS_UPCOMING_COLOR(0.45f, 0.45f, 0.48f, 1.0f);
	static constexpr size_t LYRICS_CACHE_MAX = 64;

	static const char *JsonStringOrEmpty(const json_value *pValue)
	{
		if(pValue == nullptr || pValue == &json_value_none || pValue->type != json_string)
			return "";
		const char *pStr = json_string_get(pValue);
		return pStr != nullptr ? pStr : "";
	}

	static double JsonNumberOrZero(const json_value *pValue)
	{
		if(pValue == nullptr || pValue == &json_value_none)
			return 0.0;
		if(pValue->type == json_integer)
			return (double)pValue->u.integer;
		if(pValue->type == json_double)
			return pValue->u.dbl;
		return 0.0;
	}

	static std::string LyricsAsciiLower(std::string Text)
	{
		for(char &Char : Text)
			Char = (char)std::tolower((unsigned char)Char);
		return Text;
	}

	static void LyricsTrim(std::string &Text)
	{
		const char *pWhitespace = " \t-_|:~";
		const size_t First = Text.find_first_not_of(pWhitespace);
		if(First == std::string::npos)
		{
			Text.clear();
			return;
		}
		Text = Text.substr(First, Text.find_last_not_of(pWhitespace) - First + 1);
	}

	// Comparison form: lower case (unicode), letters and digits only, single spaces.
	static std::string LyricsFold(const std::string &Text)
	{
		std::string Out;
		Out.reserve(Text.size());
		const char *p = Text.c_str();
		bool PendingSpace = false;
		while(*p)
		{
			const int Code = str_utf8_decode(&p);
			if(Code <= 0)
				break;
			const bool Ascii = Code < 128;
			const bool Keep = !Ascii || std::isalnum(Code);
			if(!Keep)
			{
				PendingSpace = !Out.empty();
				continue;
			}
			if(PendingSpace)
				Out += ' ';
			PendingSpace = false;
			int Lower = str_utf8_tolower_codepoint(Code);
			if(Lower == 0x131) // dotless i, so "Kışı" and "KIŞI" fold alike
				Lower = 'i';
			char aBuf[8];
			const int Len = str_utf8_encode(aBuf, Lower);
			Out.append(aBuf, Len);
		}
		return Out;
	}

	static bool LyricsContainsAny(const std::string &LowerText, std::initializer_list<const char *> Needles)
	{
		for(const char *pNeedle : Needles)
			if(LowerText.find(pNeedle) != std::string::npos)
				return true;
		return false;
	}

	// The song name without video/version tags: "Song (feat. X) [Official Video]" -> "Song",
	// "Song - Remastered 2011" -> "Song".
	static std::string LyricsCleanTitle(std::string Title)
	{
		for(const auto &[Open, Close] : {std::pair<char, char>('(', ')'), std::pair<char, char>('[', ']')})
		{
			size_t Start = 0;
			while((Start = Title.find(Open, Start)) != std::string::npos)
			{
				const size_t End = Title.find(Close, Start + 1);
				if(End == std::string::npos)
					break;
				const std::string Inner = LyricsAsciiLower(Title.substr(Start + 1, End - Start - 1));
				if(LyricsContainsAny(Inner, {"feat", "ft.", "with ", "official", "video", "audio", "lyric", "visuali", "remaster", "version", "explicit", "clean", "prod", " hd", "4k", "mv", "live at", "from "}) || Inner == "hd")
					Title.erase(Start, End - Start + 1);
				else
					Start = End + 1;
			}
		}
		for(const char *pSeparator : {" - ", " – ", " — "})
		{
			const size_t Dash = Title.rfind(pSeparator);
			if(Dash == std::string::npos)
				continue;
			const std::string Suffix = LyricsAsciiLower(Title.substr(Dash));
			if(LyricsContainsAny(Suffix, {"remaster", "version", "edit", "mono", "stereo", "from ", "bonus", "deluxe", "anniversary", "single"}))
				Title.erase(Dash);
		}
		for(const char *pFeat : {" feat. ", " feat ", " ft. ", " Feat. ", " Ft. ", " FEAT. "})
		{
			const size_t Feat = Title.find(pFeat);
			if(Feat != std::string::npos)
				Title.erase(Feat);
		}
		LyricsTrim(Title);
		return Title;
	}

	static std::string LyricsPrimaryArtist(std::string Artist)
	{
		for(const char *pSuffix : {" - Topic", "VEVO", " Official"})
		{
			const size_t Len = str_length(pSuffix);
			if(Artist.size() > Len && Artist.compare(Artist.size() - Len, Len, pSuffix) == 0)
				Artist.erase(Artist.size() - Len);
		}
		for(const char *pSeparator : {", ", "; ", ";", " & ", " feat. ", " feat ", " ft. ", " x ", " X ", " / "})
		{
			const size_t Pos = Artist.find(pSeparator);
			if(Pos != std::string::npos && Pos > 0)
				Artist.erase(Pos);
		}
		LyricsTrim(Artist);
		return Artist;
	}

	// Browsers report YouTube videos as title "Artist - Song", artist = channel name.
	static void LyricsSplitArtistFromTitle(std::string &Title, std::string &Artist)
	{
		for(const char *pSeparator : {" - ", " – ", " — "})
		{
			const size_t Dash = Title.find(pSeparator);
			if(Dash == std::string::npos || Dash == 0)
				continue;
			const std::string Left = Title.substr(0, Dash);
			std::string Right = Title.substr(Dash + str_length(pSeparator));
			LyricsTrim(Right);
			if(Right.empty())
				return;
			// compared without spaces: channel names drop them ("TheWeekndVEVO" vs "The Weeknd")
			auto Compact = [](std::string Text) {
				Text.erase(std::remove(Text.begin(), Text.end(), ' '), Text.end());
				return Text;
			};
			const std::string LeftFold = Compact(LyricsFold(Left));
			const std::string ArtistFold = Compact(LyricsFold(LyricsPrimaryArtist(Artist)));
			const bool ArtistUnknown = ArtistFold.empty();
			const bool SameArtist = !ArtistFold.empty() && (LeftFold.find(ArtistFold) != std::string::npos || ArtistFold.find(LeftFold) != std::string::npos);
			if(ArtistUnknown || SameArtist)
			{
				Artist = LyricsPrimaryArtist(Left);
				Title = LyricsCleanTitle(Right);
			}
			return;
		}
	}
} // namespace

namespace
{
	struct STextWidthEntry
	{
		std::string m_Text;
		float m_FontSize;
		float m_Width;
	};
	std::vector<STextWidthEntry> s_vTextWidthCache;
} // namespace

void MusicPlayerClearTextWidthCache()
{
	s_vTextWidthCache.clear();
}

float MusicPlayerTextWidth(ITextRender *pTextRender, float FontSize, const char *pText)
{
	if(pTextRender == nullptr)
		return FontSize * 5.0f;

	for(const STextWidthEntry &Entry : s_vTextWidthCache)
	{
		if(Entry.m_FontSize == FontSize && Entry.m_Text == pText)
			return Entry.m_Width;
	}
	if(s_vTextWidthCache.size() >= 48)
		s_vTextWidthCache.clear();
	const float Width = pTextRender->TextWidth(FontSize, pText, -1, -1.0f);
	s_vTextWidthCache.push_back({pText, FontSize, Width});
	return Width;
}

float CMusicPlayerLyrics::LyricsTextSlotWidth(float Scale, float WidthScale)
{
	return LYRICS_SLOT_WIDTH * Scale * WidthScale;
}

void CMusicPlayerLyrics::TickDisplay(float Delta)
{
	if(m_DisplayState == EDisplayState::NotFound)
		m_NotFoundDisplayMs += std::max(0.0f, Delta) * 1000.0f;
	else if(m_DisplayState == EDisplayState::Offline)
		m_OfflineDisplayMs += std::max(0.0f, Delta) * 1000.0f;
}

int CMusicPlayerLyrics::ResolveDisplayLineIndex() const
{
	if(m_DisplayState == EDisplayState::Idle)
		return FALLBACK_BRAND;
	if(m_DisplayState == EDisplayState::Loading)
		return m_TrackTitle.empty() ? FALLBACK_ELLIPSIS : FALLBACK_TITLE;
	if(m_DisplayState == EDisplayState::NotFound)
		return (m_NotFoundDisplayMs < (float)NOT_FOUND_HOLD_MS) ? FALLBACK_NOT_FOUND : FALLBACK_TITLE;
	if(m_DisplayState == EDisplayState::Offline)
	{
		if(m_OfflineDisplayMs < (float)OFFLINE_HOLD_MS)
			return FALLBACK_NO_CONNECTION;
		if(!m_TrackTitle.empty())
			return FALLBACK_TITLE;
		return FALLBACK_BRAND;
	}

	if(m_DisplayState != EDisplayState::Ready)
		return LINE_NONE;

	const int64_t PositionMs = CurrentPositionMs();
	int LineIndex = FindLineIndex(PositionMs);
	if(LineIndex < 0 && !m_vLines.empty())
	{
		const int64_t CountdownRemainingMs = m_vLines.front().m_StartMs - PositionMs;
		if(CountdownRemainingMs > 2000)
			return -3;
		if(CountdownRemainingMs > 1000)
			return -2;
		if(CountdownRemainingMs > 0)
			return -1;
		return 0;
	}
	return LineIndex;
}

float CMusicPlayerLyrics::PreferredTextSlotWidth(ITextRender *pTextRender, float FontSize, float MaxWidth, float Scale, float WidthScale) const
{
	const float ClampedMax = std::max(0.0f, MaxWidth);
	if(ClampedMax <= 0.0f)
		return 0.0f;

	const int LineIndex = ResolveDisplayLineIndex();
	const bool ShowBrand = LineIndex == FALLBACK_BRAND;
	const bool ShowTitle = LineIndex == FALLBACK_TITLE;
	if(!ShowBrand && !ShowTitle)
		return ClampedMax;

	const char *pText = ShowBrand ? FallbackText(FALLBACK_BRAND) : FallbackText(FALLBACK_TITLE);
	if(pTextRender == nullptr || pText == nullptr || pText[0] == '\0')
		return ClampedMax;

	const float Pad = 1.2f * Scale * WidthScale;
	const float TextW = MusicPlayerTextWidth(pTextRender, FontSize, pText);
	return std::clamp(TextW + Pad * 2.0f, 0.0f, ClampedMax);
}

void CMusicPlayerLyrics::Reset()
{
	AbortRequest();
	m_ActiveKey.clear();
	m_RequestKey.clear();
	m_DisplayState = EDisplayState::Idle;
	m_vLines.clear();
	ClearActiveTrack();
}

void CMusicPlayerLyrics::ClearActiveTrack()
{
	m_CurrentLineIndex = LINE_NONE;
	m_OutgoingLineIndex = LINE_NONE;
	m_LineTransitionT = 1.0f;
	m_LayoutValid = false;
	m_LayoutText.clear();
	m_vCharMetrics.clear();
	m_BaseLineWidth = 0.0f;
	m_NotFoundDisplayMs = 0.0f;
	m_OfflineDisplayMs = 0.0f;
	m_TitleMarqueeOffset = 0.0f;
	m_ClockPositionMs = 0;
	m_ClockTick = 0;
	m_ClockPlaying = false;
	m_ClockDurationMs = 0;
}

void CMusicPlayerLyrics::ClearLayoutState()
{
	m_CurrentLineIndex = LINE_NONE;
	m_OutgoingLineIndex = LINE_NONE;
	m_LineTransitionT = 1.0f;
	m_LayoutValid = false;
	m_LayoutText.clear();
	m_vCharMetrics.clear();
	m_BaseLineWidth = 0.0f;
	MusicPlayerClearTextWidthCache();
}

void CMusicPlayerLyrics::Disable()
{
	if(!IsActive() && m_DisplayState == EDisplayState::Idle)
		return;
	AbortRequest();
	m_ActiveKey.clear();
	m_DisplayState = EDisplayState::Idle;
	m_vLines.clear();
	ClearActiveTrack();
}

void CMusicPlayerLyrics::AbortRequest()
{
	if(m_pRequest)
	{
		m_pRequest->Abort();
		m_pRequest.reset();
	}
	m_RequestKey.clear();
}

std::string CMusicPlayerLyrics::BuildCacheKey(const char *pTitle, const char *pArtist, int64_t DurationMs)
{
	(void)DurationMs;
	std::string Key;
	Key.reserve(128);
	Key += "v3|";
	Key += pArtist ? pArtist : "";
	Key += '|';
	Key += pTitle ? pTitle : "";
	return Key;
}

bool CMusicPlayerLyrics::CacheKeyMatches(const std::string &Key, const char *pTitle, const char *pArtist)
{
	// Same layout as BuildCacheKey, compared in place so the per-frame update needs no new string
	const size_t ArtistLen = str_length(pArtist);
	const size_t TitleLen = str_length(pTitle);
	return Key.size() == 4 + ArtistLen + TitleLen && Key.compare(0, 3, "v3|") == 0 && Key.compare(3, ArtistLen, pArtist) == 0 &&
	       Key[3 + ArtistLen] == '|' && Key.compare(4 + ArtistLen, TitleLen, pTitle) == 0;
}

bool CMusicPlayerLyrics::ParseLrcTimestamp(const char *pText, int64_t &OutMs, const char **ppEnd)
{
	if(pText == nullptr || pText[0] != '[')
		return false;

	int Minutes = 0;
	int Seconds = 0;
	int Fraction = 0;
	int FractionDigits = 0;
	const char *p = pText + 1;
	if(!std::isdigit((unsigned char)*p))
		return false;

	while(std::isdigit((unsigned char)*p))
	{
		Minutes = Minutes * 10 + (*p - '0');
		++p;
	}
	if(*p != ':')
		return false;
	++p;
	if(!std::isdigit((unsigned char)*p))
		return false;
	while(std::isdigit((unsigned char)*p))
	{
		Seconds = Seconds * 10 + (*p - '0');
		++p;
	}
	if(*p == '.' || *p == ',')
	{
		++p;
		while(std::isdigit((unsigned char)*p) && FractionDigits < 3)
		{
			Fraction = Fraction * 10 + (*p - '0');
			++FractionDigits;
			++p;
		}
		while(std::isdigit((unsigned char)*p))
			++p;
	}
	if(*p != ']')
		return false;
	++p;

	while(FractionDigits > 0 && FractionDigits < 3)
	{
		Fraction *= 10;
		++FractionDigits;
	}

	OutMs = (int64_t)Minutes * 60000 + (int64_t)Seconds * 1000 + Fraction;
	if(ppEnd)
		*ppEnd = p;
	return true;
}

bool CMusicPlayerLyrics::ParseSyncedLyrics(const char *pSyncedLyrics, std::vector<SLine> &vOut)
{
	vOut.clear();
	if(pSyncedLyrics == nullptr || pSyncedLyrics[0] == '\0')
		return false;

	const char *p = pSyncedLyrics;
	std::vector<int64_t> vTimestamps;
	while(*p)
	{
		while(*p == '\r' || *p == '\n')
			++p;
		if(*p == '\0')
			break;

		const char *pLineStart = p;
		while(*p && *p != '\n' && *p != '\r')
			++p;
		const char *pLineEnd = p;

		vTimestamps.clear();
		const char *pCursor = pLineStart;
		while(pCursor < pLineEnd)
		{
			int64_t TimestampMs = 0;
			const char *pAfter = nullptr;
			if(!ParseLrcTimestamp(pCursor, TimestampMs, &pAfter) || pAfter == nullptr || pAfter > pLineEnd)
				break;
			vTimestamps.push_back(TimestampMs);
			pCursor = pAfter;
		}

		while(pCursor < pLineEnd && (*pCursor == ' ' || *pCursor == '\t'))
			++pCursor;

		if(vTimestamps.empty())
			continue;

		std::string Text(pCursor, pLineEnd);
		while(!Text.empty() && (Text.back() == ' ' || Text.back() == '\t'))
			Text.pop_back();

		if(Text.empty())
			continue;

		for(int64_t TimestampMs : vTimestamps)
		{
			SLine Line;
			Line.m_StartMs = TimestampMs;
			Line.m_Text = Text;
			vOut.push_back(std::move(Line));
		}
	}

	if(vOut.empty())
		return false;

	std::stable_sort(vOut.begin(), vOut.end(), [](const SLine &A, const SLine &B) {
		return A.m_StartMs < B.m_StartMs;
	});
	MergeConsecutiveIdenticalLines(vOut);
	return !vOut.empty();
}

void CMusicPlayerLyrics::MergeConsecutiveIdenticalLines(std::vector<SLine> &vLines)
{
	if(vLines.size() < 2)
		return;

	static constexpr int64_t NearDuplicateMs = 150;

	std::vector<SLine> vMerged;
	vMerged.reserve(vLines.size());
	for(SLine &Line : vLines)
	{
		if(!vMerged.empty() &&
			vMerged.back().m_Text == Line.m_Text &&
			Line.m_StartMs - vMerged.back().m_StartMs <= NearDuplicateMs)
		{
			continue;
		}
		vMerged.push_back(std::move(Line));
	}
	vLines = std::move(vMerged);
}

void CMusicPlayerLyrics::ApplyCacheEntry(const SCacheEntry &Entry)
{
	m_DisplayState = Entry.m_State;
	m_vLines = Entry.m_vLines;
	ClearLayoutState();
	if(Entry.m_State == EDisplayState::NotFound)
		m_NotFoundDisplayMs = 0.0f;
}

void CMusicPlayerLyrics::StartRequest(IHttp *pHttp, const char *pTitle, const char *pArtist, const char *pAlbum, int64_t DurationMs)
{
	if(pHttp == nullptr)
	{
		m_DisplayState = EDisplayState::Offline;
		return;
	}

	AbortRequest();
	m_pHttp = pHttp;
	m_RequestStage = 0;
	m_RequestTitle = pTitle ? pTitle : "";
	m_RequestArtist = pArtist ? pArtist : "";
	m_RequestDurationMs = DurationMs;
	m_RequestCleanTitle = LyricsCleanTitle(m_RequestTitle);
	m_RequestPrimaryArtist = LyricsPrimaryArtist(m_RequestArtist);
	LyricsSplitArtistFromTitle(m_RequestCleanTitle, m_RequestPrimaryArtist);
	if(m_RequestCleanTitle.empty())
		m_RequestCleanTitle = m_RequestTitle;
	if(m_RequestArtist.empty())
	{
		// no artist from the player: only the title split can find something
		StartSearchRequest(1);
		return;
	}

	char aEscapedTitle[512];
	char aEscapedArtist[512];
	char aEscapedAlbum[512];
	EscapeUrl(aEscapedTitle, m_RequestTitle.c_str());
	EscapeUrl(aEscapedArtist, m_RequestArtist.c_str());
	EscapeUrl(aEscapedAlbum, pAlbum ? pAlbum : "");

	const int DurationSec = (int)((std::max<int64_t>(0, DurationMs) + 500) / 1000);
	char aUrl[2048];
	if(DurationSec >= 1 && DurationSec <= 3600)
	{
		str_format(aUrl, sizeof(aUrl),
			"https://lrclib.net/api/get?track_name=%s&artist_name=%s&album_name=%s&duration=%d",
			aEscapedTitle, aEscapedArtist, aEscapedAlbum, DurationSec);
	}
	else
	{
		str_format(aUrl, sizeof(aUrl),
			"https://lrclib.net/api/get?track_name=%s&artist_name=%s&album_name=%s",
			aEscapedTitle, aEscapedArtist, aEscapedAlbum);
	}
	RunRequest(aUrl);
}

void CMusicPlayerLyrics::StartSearchRequest(int Stage)
{
	char aUrl[2048];
	if(Stage == 1)
	{
		char aEscapedTitle[512];
		char aEscapedArtist[512];
		EscapeUrl(aEscapedTitle, m_RequestCleanTitle.c_str());
		EscapeUrl(aEscapedArtist, m_RequestPrimaryArtist.c_str());
		if(m_RequestPrimaryArtist.empty())
			str_format(aUrl, sizeof(aUrl), "https://lrclib.net/api/search?track_name=%s", aEscapedTitle);
		else
			str_format(aUrl, sizeof(aUrl), "https://lrclib.net/api/search?track_name=%s&artist_name=%s", aEscapedTitle, aEscapedArtist);
	}
	else
	{
		char aQuery[1024];
		str_format(aQuery, sizeof(aQuery), "%s %s", m_RequestPrimaryArtist.c_str(), m_RequestCleanTitle.c_str());
		char aEscapedQuery[1536];
		EscapeUrl(aEscapedQuery, aQuery);
		str_format(aUrl, sizeof(aUrl), "https://lrclib.net/api/search?q=%s", aEscapedQuery);
	}
	m_RequestStage = Stage;
	RunRequest(aUrl);
}

void CMusicPlayerLyrics::RunRequest(const char *pUrl)
{
	m_pRequest = HttpGet(pUrl);
	m_pRequest->Timeout(CTimeout{10000, 0, 500, 10});
	m_pRequest->LogProgress(HTTPLOG::FAILURE);
	m_pRequest->FailOnErrorStatus(false);
	m_pRequest->HeaderString("Lrclib-Client", "667Client/" SIXCLIENT_VERSION " (https://github.com/revo667/667-client)");
	m_RequestKey = m_ActiveKey;
	m_DisplayState = EDisplayState::Loading;
	m_pHttp->Run(m_pRequest);
}

bool CMusicPlayerLyrics::PickSearchResult(const json_value *pRoot, std::vector<SLine> &vOut) const
{
	if(pRoot == nullptr || pRoot == &json_value_none || pRoot->type != json_array)
		return false;

	// a result counts when its cleaned title folds to ours and its artist contains our primary artist;
	// among those the closest duration wins, an exact title breaking ties
	const std::string WantTitle = LyricsFold(m_RequestCleanTitle);
	const std::string WantArtist = LyricsFold(m_RequestPrimaryArtist);
	int64_t BestScore = -1;
	const char *pBest = nullptr;
	for(int i = 0; i < json_array_length(pRoot); i++)
	{
		const json_value *pItem = json_array_get(pRoot, i);
		if(pItem == nullptr || pItem->type != json_object)
			continue;
		const char *pSynced = JsonStringOrEmpty(json_object_get(pItem, "syncedLyrics"));
		if(pSynced[0] == '\0')
			continue;
		const char *pTrackName = JsonStringOrEmpty(json_object_get(pItem, "trackName"));
		std::string ItemTitle = LyricsCleanTitle(pTrackName);
		std::string ItemArtist = JsonStringOrEmpty(json_object_get(pItem, "artistName"));
		LyricsSplitArtistFromTitle(ItemTitle, ItemArtist);
		if(LyricsFold(ItemTitle) != WantTitle)
			continue;
		if(!WantArtist.empty() && LyricsFold(ItemArtist).find(WantArtist) == std::string::npos)
			continue;
		const int64_t DurationMs = (int64_t)(JsonNumberOrZero(json_object_get(pItem, "duration")) * 1000.0);
		const int64_t Diff = m_RequestDurationMs > 0 ? std::abs(DurationMs - m_RequestDurationMs) : 0;
		if(Diff > SEARCH_MAX_DURATION_DIFF_MS)
			continue;
		const int64_t Score = Diff * 2 + (str_utf8_comp_nocase(pTrackName, m_RequestTitle.c_str()) == 0 ? 0 : 1);
		if(BestScore < 0 || Score < BestScore)
		{
			BestScore = Score;
			pBest = pSynced;
		}
	}
	return pBest != nullptr && ParseSyncedLyrics(pBest, vOut);
}

void CMusicPlayerLyrics::ProcessRequest()
{
	if(!m_pRequest || !m_pRequest->Done())
		return;

	std::shared_ptr<IHttpRequest> pFinished = m_pRequest;
	m_pRequest.reset();
	const std::string FinishedKey = m_RequestKey;
	m_RequestKey.clear();
	const bool ApplyToActive = !FinishedKey.empty() && FinishedKey == m_ActiveKey;

	auto FailOffline = [&]() {
		if(!ApplyToActive)
			return;
		m_DisplayState = EDisplayState::Offline;
		m_vLines.clear();
		ClearActiveTrack();
		if(m_RetryCount < MAX_RETRIES)
		{
			m_RetryTick = time_get() + time_freq() * (5 << m_RetryCount);
			m_RetryCount++;
		}
	};

	if(pFinished->State() != EHttpState::DONE || pFinished->StatusCode() == 0)
	{
		FailOffline();
		return;
	}

	const int StatusCode = pFinished->StatusCode();
	if(StatusCode != 404 && (StatusCode < 200 || StatusCode >= 300))
	{
		FailOffline();
		return;
	}

	SCacheEntry Entry;
	Entry.m_State = EDisplayState::NotFound;
	if(StatusCode != 404)
	{
		json_value *pRoot = pFinished->ResultJson();
		if(m_RequestStage > 0)
		{
			if(PickSearchResult(pRoot, Entry.m_vLines))
				Entry.m_State = EDisplayState::Ready;
		}
		else if(pRoot != nullptr && pRoot != &json_value_none && pRoot->type == json_object)
		{
			const char *pSynced = JsonStringOrEmpty(json_object_get(pRoot, "syncedLyrics"));
			if(ParseSyncedLyrics(pSynced, Entry.m_vLines))
				Entry.m_State = EDisplayState::Ready;
		}
		if(pRoot)
			json_value_free(pRoot);
	}

	if(Entry.m_State == EDisplayState::NotFound && m_RequestStage < 2 && ApplyToActive && m_pHttp != nullptr)
	{
		StartSearchRequest(m_RequestStage + 1);
		return;
	}

	if(!FinishedKey.empty())
	{
		if(m_Cache.size() >= LYRICS_CACHE_MAX)
			m_Cache.clear();
		m_Cache[FinishedKey] = Entry;
	}
	if(ApplyToActive)
		ApplyCacheEntry(Entry);
}

int64_t CMusicPlayerLyrics::CurrentPositionMs() const
{
	int64_t Position = std::max<int64_t>(0, m_ClockPositionMs);
	if(m_ClockPlaying && m_ClockTick > 0)
		Position += ((time_get() - m_ClockTick) * 1000) / time_freq();
	if(m_ClockDurationMs > 0)
		Position = std::min(Position, m_ClockDurationMs);
	return Position;
}

void CMusicPlayerLyrics::SyncMediaClock(int64_t SnapshotPositionMs, int64_t DurationMs, bool Playing, bool ForceReset)
{
	SnapshotPositionMs = std::max<int64_t>(0, SnapshotPositionMs);
	m_ClockDurationMs = std::max<int64_t>(0, DurationMs);
	const int64_t Now = time_get();

	if(!ForceReset && m_ClockTick != 0 && SnapshotPositionMs + BACKWARDS_SEEK_THRESHOLD_MS < CurrentPositionMs())
		ClearLayoutState();

	if(ForceReset || m_ClockTick == 0 || !Playing)
	{
		m_ClockPositionMs = SnapshotPositionMs;
		m_ClockTick = Now;
		m_ClockPlaying = Playing;
		return;
	}

	m_ClockPositionMs = SnapshotPositionMs;
	m_ClockTick = Now;
	m_ClockPlaying = true;
	if(m_ClockDurationMs > 0)
		m_ClockPositionMs = std::min(m_ClockPositionMs, m_ClockDurationMs);
}

void CMusicPlayerLyrics::Update(IHttp *pHttp, const char *pTitle, const char *pArtist, const char *pAlbum, int64_t DurationMs, int64_t SnapshotPositionMs, bool Playing)
{
	ProcessRequest();

	if(pTitle != nullptr && pTitle[0] != '\0' && str_comp(m_TrackTitle.c_str(), pTitle) != 0)
		m_TrackTitle = pTitle;

	const bool HasArtist = pArtist && pArtist[0] != '\0';
	const bool HasIdentity = pTitle && pTitle[0] != '\0' && (HasArtist || str_find(pTitle, " - ") != nullptr);
	if(!HasIdentity)
	{
		if(!m_ActiveKey.empty())
		{
			m_ActiveKey.clear();
			m_DisplayState = EDisplayState::Idle;
			m_vLines.clear();
			m_TrackTitle.clear();
			ClearActiveTrack();
		}
		return;
	}

	if(!CacheKeyMatches(m_ActiveKey, pTitle, pArtist))
	{
		const std::string Key = BuildCacheKey(pTitle, pArtist, DurationMs);
		if(m_pRequest && m_RequestKey == Key)
		{
			m_ActiveKey = Key;
			if(m_DisplayState == EDisplayState::Idle)
				m_DisplayState = EDisplayState::Loading;
			SyncMediaClock(SnapshotPositionMs, DurationMs, Playing, true);
			return;
		}

		AbortRequest();
		m_ActiveKey = Key;
		m_vLines.clear();
		ClearActiveTrack();
		m_RetryCount = 0;
		m_RetryTick = 0;
		SyncMediaClock(SnapshotPositionMs, DurationMs, Playing, true);

		const auto It = m_Cache.find(Key);
		if(It != m_Cache.end())
		{
			ApplyCacheEntry(It->second);
			return;
		}

		m_DisplayState = EDisplayState::Loading;
		StartRequest(pHttp, pTitle, pArtist, pAlbum, DurationMs);
		return;
	}

	if(m_DisplayState == EDisplayState::Offline && m_RetryTick != 0 && !m_pRequest && time_get() >= m_RetryTick)
	{
		m_RetryTick = 0;
		StartRequest(pHttp, pTitle, pArtist, pAlbum, DurationMs);
	}

	SyncMediaClock(SnapshotPositionMs, DurationMs, Playing, false);
}

CMusicPlayerLyrics::SLineWindow CMusicPlayerLyrics::LineWindow() const
{
	SLineWindow Window;
	if(m_vLines.empty())
		return Window;

	Window.m_HasLines = true;
	const int64_t Position = CurrentPositionMs();
	const int Index = FindLineIndex(Position);
	if(Index < 0)
	{
		Window.m_Next = m_vLines.front().m_Text;
		return Window;
	}

	Window.m_Current = m_vLines[Index].m_Text;
	Window.m_Progress = LineProgress(Index, Position);
	if(Index > 0)
		Window.m_Previous = m_vLines[Index - 1].m_Text;
	if(Index + 1 < (int)m_vLines.size())
		Window.m_Next = m_vLines[Index + 1].m_Text;
	return Window;
}

int CMusicPlayerLyrics::FindLineIndex(int64_t PositionMs) const
{
	if(m_vLines.empty())
		return -1;
	if(PositionMs < m_vLines.front().m_StartMs)
		return -1;

	int Lo = 0;
	int Hi = (int)m_vLines.size() - 1;
	int Best = 0;
	while(Lo <= Hi)
	{
		const int Mid = Lo + (Hi - Lo) / 2;
		if(m_vLines[Mid].m_StartMs <= PositionMs)
		{
			Best = Mid;
			Lo = Mid + 1;
		}
		else
		{
			Hi = Mid - 1;
		}
	}
	return Best;
}

float CMusicPlayerLyrics::LineProgress(int LineIndex, int64_t PositionMs) const
{
	if(LineIndex < 0 || LineIndex >= (int)m_vLines.size())
		return 0.0f;

	const int64_t StartMs = m_vLines[LineIndex].m_StartMs;
	int64_t EndMs = StartMs + 4000;
	if(LineIndex + 1 < (int)m_vLines.size())
		EndMs = std::max(StartMs + 1, m_vLines[LineIndex + 1].m_StartMs);

	if(PositionMs <= StartMs)
		return 0.0f;
	if(PositionMs >= EndMs)
		return 1.0f;
	return (float)(PositionMs - StartMs) / (float)(EndMs - StartMs);
}

float CMusicPlayerLyrics::CountdownProgress(int CountdownIndex, int64_t RemainingMs) const
{
	if(CountdownIndex == -3)
	{
		if(RemainingMs >= 3000)
			return 0.0f;
		return std::clamp((3000.0f - (float)RemainingMs) / 1000.0f, 0.0f, 1.0f);
	}
	if(CountdownIndex == -2)
		return std::clamp((2000.0f - (float)RemainingMs) / 1000.0f, 0.0f, 1.0f);
	if(CountdownIndex == -1)
		return std::clamp((1000.0f - (float)RemainingMs) / 1000.0f, 0.0f, 1.0f);
	return 0.0f;
}

const char *CMusicPlayerLyrics::FallbackText(int Index) const
{
	if(Index == FALLBACK_NO_CONNECTION)
		return "No connection";
	if(Index == FALLBACK_ELLIPSIS)
		return "…";
	if(Index == FALLBACK_NOT_FOUND)
		return "Lyrics not found";
	if(Index == FALLBACK_BRAND)
		return "Cecen Client";
	if(Index == FALLBACK_TITLE)
		return m_TrackTitle.empty() ? "Unknown title" : m_TrackTitle.c_str();
	return "";
}

void CMusicPlayerLyrics::EnsureLayout(ITextRender *pTextRender, float FontSize, int LineIndex)
{
	if(pTextRender == nullptr)
	{
		m_LayoutValid = false;
		return;
	}

	std::string Text;
	if(IsCountdownIndex(LineIndex))
	{
		char aDigit[4];
		str_format(aDigit, sizeof(aDigit), "%d", CountdownDigit(LineIndex));
		Text = aDigit;
	}
	else if(IsFallbackIndex(LineIndex))
	{
		Text = FallbackText(LineIndex);
	}
	else if(LineIndex >= 0 && LineIndex < (int)m_vLines.size())
	{
		Text = m_vLines[LineIndex].m_Text;
	}
	else
	{
		m_LayoutValid = false;
		return;
	}

	if(Text.empty())
	{
		m_LayoutValid = false;
		return;
	}

	if(m_LayoutValid && m_LayoutText == Text && std::fabs(m_LayoutFontSize - FontSize) < 0.01f)
		return;

	m_LayoutText = Text;
	m_LayoutFontSize = FontSize;
	m_vCharMetrics.clear();
	m_BaseLineWidth = pTextRender->TextWidth(FontSize, Text.c_str(), -1, -1.0f);

	const char *p = Text.c_str();
	while(*p)
	{
		const char *pPrev = p;
		const int Code = str_utf8_decode(&p);
		if(Code == 0)
			break;

		SCharMetric Metric;
		Metric.m_ByteOffset = (int)(pPrev - Text.c_str());
		Metric.m_ByteLength = (int)(p - pPrev);
		Metric.m_PrefixWidth = pTextRender->TextWidth(FontSize, Text.c_str(), Metric.m_ByteOffset, -1.0f);
		m_vCharMetrics.push_back(Metric);
	}

	m_LayoutValid = !m_vCharMetrics.empty();
}

void CMusicPlayerLyrics::BuildColorSplits(float ProgressChars, float Alpha, std::vector<STextColorSplit> &vOut) const
{
	vOut.clear();
	if(m_vCharMetrics.empty())
		return;

	const int CharCount = (int)m_vCharMetrics.size();
	const float Clamped = std::clamp(ProgressChars, 0.0f, (float)CharCount);
	const int FullyPassed = (int)Clamped;
	const float Frac = std::round((Clamped - (float)FullyPassed) * 8.0f) / 8.0f;

	auto WithA = [Alpha](ColorRGBA Color) {
		return Color.WithAlpha(Color.a * Alpha);
	};

	if(FullyPassed <= 0 && Frac <= 0.001f)
	{
		vOut.emplace_back(0, -1, WithA(LYRICS_UPCOMING_COLOR));
		return;
	}

	if(FullyPassed >= CharCount)
	{
		vOut.emplace_back(0, -1, WithA(LYRICS_PASSED_COLOR));
		return;
	}

	const int PassedEndByte = m_vCharMetrics[FullyPassed].m_ByteOffset;
	if(PassedEndByte > 0)
		vOut.emplace_back(0, PassedEndByte, WithA(LYRICS_PASSED_COLOR));

	const SCharMetric &Current = m_vCharMetrics[FullyPassed];
	if(Frac > 0.001f && Frac < 0.999f)
	{
		const ColorRGBA Blend(
			LYRICS_PASSED_COLOR.r + (LYRICS_UPCOMING_COLOR.r - LYRICS_PASSED_COLOR.r) * (1.0f - Frac),
			LYRICS_PASSED_COLOR.g + (LYRICS_UPCOMING_COLOR.g - LYRICS_PASSED_COLOR.g) * (1.0f - Frac),
			LYRICS_PASSED_COLOR.b + (LYRICS_UPCOMING_COLOR.b - LYRICS_PASSED_COLOR.b) * (1.0f - Frac),
			1.0f);
		vOut.emplace_back(Current.m_ByteOffset, Current.m_ByteLength, WithA(Blend));
		const int Next = FullyPassed + 1;
		if(Next < CharCount)
			vOut.emplace_back(m_vCharMetrics[Next].m_ByteOffset, -1, WithA(LYRICS_UPCOMING_COLOR));
	}
	else if(Frac >= 0.999f)
	{
		vOut.emplace_back(Current.m_ByteOffset, Current.m_ByteLength, WithA(LYRICS_PASSED_COLOR));
		const int Next = FullyPassed + 1;
		if(Next < CharCount)
			vOut.emplace_back(m_vCharMetrics[Next].m_ByteOffset, -1, WithA(LYRICS_UPCOMING_COLOR));
	}
	else
	{
		vOut.emplace_back(Current.m_ByteOffset, -1, WithA(LYRICS_UPCOMING_COLOR));
	}
}

float CMusicPlayerLyrics::PlayheadXInLine(float ProgressChars) const
{
	if(m_vCharMetrics.empty())
		return 0.0f;

	const int CharCount = (int)m_vCharMetrics.size();
	const float Clamped = std::clamp(ProgressChars, 0.0f, (float)CharCount);
	const int Index = std::min((int)Clamped, CharCount - 1);
	const float Frac = Clamped - (float)Index;

	const float Prefix = m_vCharMetrics[Index].m_PrefixWidth;
	float CharWidth = 0.0f;
	if(Index + 1 < CharCount)
		CharWidth = m_vCharMetrics[Index + 1].m_PrefixWidth - Prefix;
	else
		CharWidth = std::max(0.0f, m_BaseLineWidth - Prefix);

	return Prefix + CharWidth * std::clamp(Frac, 0.0f, 1.0f);
}

float CMusicPlayerLyrics::ComputeTextStartX(float AreaLeft, float AreaWidth, float CenterX, float PlayheadX) const
{
	const float IdealStartX = CenterX - PlayheadX;

	if(m_BaseLineWidth <= AreaWidth)
	{
		const float MinStartX = AreaLeft + AreaWidth - m_BaseLineWidth;
		const float MaxStartX = AreaLeft;
		if(MinStartX >= MaxStartX)
			return AreaLeft + (AreaWidth - m_BaseLineWidth) * 0.5f;
		return std::clamp(IdealStartX, MinStartX, MaxStartX);
	}

	const float MaxStartX = CenterX;
	const float MinStartX = AreaLeft + AreaWidth - m_BaseLineWidth;
	return std::clamp(IdealStartX, MinStartX, MaxStartX);
}

void CMusicPlayerLyrics::ResetTextCache()
{
	for(SCachedLine &Line : m_aCachedLines)
	{
		if(m_pCacheTextRender)
			m_pCacheTextRender->DeleteTextContainer(Line.m_Container);
		Line = SCachedLine();
	}
}

static bool SameColorSplits(const std::vector<STextColorSplit> &vA, const std::vector<STextColorSplit> &vB)
{
	if(vA.size() != vB.size())
		return false;
	for(size_t i = 0; i < vA.size(); i++)
		if(vA[i].m_CharIndex != vB[i].m_CharIndex || vA[i].m_Length != vB[i].m_Length || vA[i].m_Color != vB[i].m_Color)
			return false;
	return true;
}

void CMusicPlayerLyrics::Render(ITextRender *pTextRender, CUi *pUi, const CUIRect &Area, float FontSize, float Delta, const CUIRect *pClipRect)
{
	if(pTextRender == nullptr || pUi == nullptr || Area.w <= 0.0f || Area.h <= 0.0f)
		return;
	m_pCacheTextRender = pTextRender;
	if(m_vColorSplits.capacity() < 3)
		m_vColorSplits.reserve(3);

	const int64_t PositionMs = CurrentPositionMs();
	int LineIndex = ResolveDisplayLineIndex();
	int64_t CountdownRemainingMs = 0;
	if(IsCountdownIndex(LineIndex) && !m_vLines.empty())
		CountdownRemainingMs = m_vLines.front().m_StartMs - PositionMs;

	if(LineIndex != m_CurrentLineIndex)
	{
		const bool SequentialForward =
			m_CurrentLineIndex != LINE_NONE &&
			LineIndex == m_CurrentLineIndex + 1;
		const bool MessageToResult =
			(m_CurrentLineIndex == FALLBACK_NOT_FOUND || m_CurrentLineIndex == FALLBACK_NO_CONNECTION) &&
			(LineIndex == FALLBACK_TITLE || LineIndex == FALLBACK_BRAND);
		if(SequentialForward || MessageToResult)
		{
			m_OutgoingLineIndex = m_CurrentLineIndex;
			m_LineTransitionT = 0.0f;
		}
		else
		{
			m_OutgoingLineIndex = LINE_NONE;
			m_LineTransitionT = 1.0f;
		}
		m_CurrentLineIndex = LineIndex;
		m_LayoutValid = false;
	}

	if(m_LineTransitionT < 1.0f)
	{
		m_LineTransitionT = std::clamp(m_LineTransitionT + Delta * 1000.0f / LYRICS_LINE_SLIDE_MS, 0.0f, 1.0f);
		if(m_LineTransitionT >= 1.0f)
			m_OutgoingLineIndex = LINE_NONE;
	}

	if(m_CurrentLineIndex == LINE_NONE)
		return;

	EnsureLayout(pTextRender, FontSize, m_CurrentLineIndex);
	if(!m_LayoutValid || m_vCharMetrics.empty())
		return;

	const bool FallbackMode = IsFallbackIndex(m_CurrentLineIndex);
	const bool TitleMarquee = m_CurrentLineIndex == FALLBACK_TITLE && m_LineTransitionT >= 1.0f && m_BaseLineWidth > Area.w + 0.5f;
	if(TitleMarquee)
	{
		const float Gap = FontSize * LYRICS_TITLE_MARQUEE_GAP_FACTOR;
		const float LoopW = m_BaseLineWidth + Gap;
		const float Speed = std::max(22.0f, FontSize * 2.8f);
		m_TitleMarqueeOffset += Delta * Speed;
		if(m_TitleMarqueeOffset >= LoopW)
			m_TitleMarqueeOffset = fmodf(m_TitleMarqueeOffset, LoopW);
	}
	else if(m_CurrentLineIndex != FALLBACK_TITLE)
	{
		m_TitleMarqueeOffset = 0.0f;
	}

	const float Progress = IsCountdownIndex(m_CurrentLineIndex) ?
				       CountdownProgress(m_CurrentLineIndex, CountdownRemainingMs) :
				       (FallbackMode ? 0.0f : LineProgress(m_CurrentLineIndex, PositionMs));
	const float ProgressChars = Progress * (float)m_vCharMetrics.size();
	const float CenterX = Area.x + Area.w * 0.5f;
	float TextStartX;
	if(TitleMarquee)
	{
		TextStartX = Area.x - m_TitleMarqueeOffset;
	}
	else if(IsCountdownIndex(m_CurrentLineIndex) || FallbackMode)
	{
		TextStartX = CenterX - m_BaseLineWidth * 0.5f;
	}
	else
	{
		const float PlayheadX = PlayheadXInLine(ProgressChars);
		TextStartX = ComputeTextStartX(Area.x, Area.w, CenterX, PlayheadX);
	}

	const float SlideT = SCUiAnimations::EaseOutCubic(m_LineTransitionT);
	const float BaseY = Area.y + (Area.h - FontSize) * 0.5f;
	const float IncomingY = BaseY + (1.0f - SlideT) * Area.h;
	const float OutgoingY = BaseY - SlideT * Area.h;

	auto DrawDisplay = [&](SCachedLine &Cache, int DrawIndex, float X, float Y, float ProgressCharsForColor, float Alpha, int ColorMode) {
		if(DrawIndex == LINE_NONE || Alpha <= 0.001f)
			return;
		if(!IsCountdownIndex(DrawIndex) && !IsFallbackIndex(DrawIndex) && (DrawIndex < 0 || DrawIndex >= (int)m_vLines.size()))
			return;

		const char *pText = nullptr;
		char aDigit[4];
		float TextW = 0.0f;
		if(IsCountdownIndex(DrawIndex))
		{
			if(DrawIndex == m_CurrentLineIndex)
			{
				pText = m_LayoutText.c_str();
				TextW = m_BaseLineWidth;
			}
			else
			{
				str_format(aDigit, sizeof(aDigit), "%d", CountdownDigit(DrawIndex));
				pText = aDigit;
				TextW = MusicPlayerTextWidth(pTextRender, FontSize, aDigit);
			}
		}
		else if(IsFallbackIndex(DrawIndex))
		{
			pText = (DrawIndex == m_CurrentLineIndex) ? m_LayoutText.c_str() : FallbackText(DrawIndex);
			TextW = (DrawIndex == m_CurrentLineIndex) ? m_BaseLineWidth : MusicPlayerTextWidth(pTextRender, FontSize, pText);
		}
		else
		{
			pText = m_vLines[DrawIndex].m_Text.c_str();
			TextW = m_BaseLineWidth;
		}

		CUIRect Clip = pClipRect ? *pClipRect : Area;
		pUi->ClipEnable(&Clip);

		m_vColorSplits.clear();
		if(ColorMode == 1)
			m_vColorSplits.emplace_back(0, -1, LYRICS_UPCOMING_COLOR.WithAlpha(Alpha));
		else if(ColorMode == 2)
			m_vColorSplits.emplace_back(0, -1, LYRICS_PASSED_COLOR.WithAlpha(Alpha));
		else if(IsCountdownIndex(DrawIndex) && DrawIndex == m_CurrentLineIndex)
			BuildColorSplits(ProgressCharsForColor, Alpha, m_vColorSplits);
		else if(IsCountdownIndex(DrawIndex) || IsFallbackIndex(DrawIndex))
			m_vColorSplits.emplace_back(0, -1, LYRICS_PASSED_COLOR.WithAlpha(Alpha));
		else
			BuildColorSplits(ProgressCharsForColor, Alpha, m_vColorSplits);

		const ColorRGBA DefaultColor = LYRICS_UPCOMING_COLOR.WithAlpha(Alpha);
		pTextRender->TextColor(DefaultColor);
		if(!Cache.m_Container.Valid() || Cache.m_FontSize != FontSize || Cache.m_DefaultColor != DefaultColor ||
			str_comp(Cache.m_Text.c_str(), pText) != 0 || !SameColorSplits(Cache.m_vColorSplits, m_vColorSplits))
		{
			pTextRender->DeleteTextContainer(Cache.m_Container);
			Cache.m_Text = pText;
			Cache.m_FontSize = FontSize;
			Cache.m_DefaultColor = DefaultColor;
			Cache.m_vColorSplits = m_vColorSplits;
			CTextCursor Cursor;
			Cursor.m_FontSize = FontSize;
			Cursor.m_vColorSplits = m_vColorSplits;
			pTextRender->CreateTextContainer(Cache.m_Container, &Cursor, pText);
		}
		auto DrawOnce = [&](float DrawX) {
			if(Cache.m_Container.Valid())
				pTextRender->RenderTextContainer(Cache.m_Container, pTextRender->DefaultTextColor(), pTextRender->DefaultTextOutlineColor(), DrawX, Y);
		};

		const bool MarqueeCopy = DrawIndex == m_CurrentLineIndex && TitleMarquee;
		DrawOnce(X);
		if(MarqueeCopy)
			DrawOnce(X + TextW + FontSize * LYRICS_TITLE_MARQUEE_GAP_FACTOR);

		pUi->ClipDisable();
	};

	if(m_OutgoingLineIndex != LINE_NONE && m_LineTransitionT < 1.0f)
	{
		float OutWidth;
		if(IsCountdownIndex(m_OutgoingLineIndex))
		{
			char aDigit[4];
			str_format(aDigit, sizeof(aDigit), "%d", CountdownDigit(m_OutgoingLineIndex));
			OutWidth = MusicPlayerTextWidth(pTextRender, FontSize, aDigit);
		}
		else if(IsFallbackIndex(m_OutgoingLineIndex))
		{
			OutWidth = MusicPlayerTextWidth(pTextRender, FontSize, FallbackText(m_OutgoingLineIndex));
		}
		else
		{
			OutWidth = MusicPlayerTextWidth(pTextRender, FontSize, m_vLines[m_OutgoingLineIndex].m_Text.c_str());
		}
		const float OutX = CenterX - OutWidth * 0.5f;
		const int OutColorMode = IsMutedFallback(m_OutgoingLineIndex) ? 1 : 2;
		DrawDisplay(m_aCachedLines[1], m_OutgoingLineIndex, OutX, OutgoingY, 0.0f, 1.0f - SlideT, OutColorMode);
	}

	const float ActiveAlpha = m_OutgoingLineIndex != LINE_NONE ? SlideT : 1.0f;
	int ActiveColorMode = 0;
	if(IsMutedFallback(m_CurrentLineIndex))
		ActiveColorMode = 1;
	else if(m_CurrentLineIndex == FALLBACK_TITLE || m_CurrentLineIndex == FALLBACK_BRAND)
		ActiveColorMode = 2;
	DrawDisplay(m_aCachedLines[0], m_CurrentLineIndex, TextStartX, IncomingY, ProgressChars, ActiveAlpha, ActiveColorMode);
}
