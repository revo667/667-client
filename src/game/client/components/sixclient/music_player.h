#ifndef GAME_CLIENT_COMPONENTS_SIXCLIENT_MUSIC_PLAYER_H
#define GAME_CLIENT_COMPONENTS_SIXCLIENT_MUSIC_PLAYER_H

#include "music_player_lyrics.h"

#include <base/color.h>
#include <base/vmath.h>

#include <engine/graphics.h>

#include <game/client/component.h>
#include <game/client/ui_rect.h>

#include <cstdint>
#include <memory>
#include <string>

class CSpotifyConnect;
class ITextRender;

float MusicPlayerLegacyHudAnchorOffsetCanvasX(ITextRender *pTextRender, int LayoutScale, float HudWidth, float TextScale, bool *pOutReady);

class CMusicPlayer : public CComponent
{
public:
	struct SHudReservation
	{
		CUIRect m_Rect{};
		CUIRect m_PillRect{}; // the pill alone, without the timer pill under it
		bool m_Visible = false;
		bool m_Active = false;
		float m_PushAmount = 0.0f;
	};

	struct SDockInfo
	{
		bool m_Valid = false;
		std::string m_Title;
		std::string m_Artist;
		std::string m_Album;
		int64_t m_PositionMs = 0;
		int64_t m_DurationMs = 0;
		bool m_Playing = false;
		bool m_CanPrev = false;
		bool m_CanPlayPause = false;
		bool m_CanNext = false;
		bool m_HasArt = false;
		IGraphics::CTextureHandle m_ArtTexture;
		ColorRGBA m_Accent = ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f);
		ColorRGBA m_PaletteMid = ColorRGBA(0.15f, 0.16f, 0.18f, 1.0f);
		ColorRGBA m_PaletteDark = ColorRGBA(0.07f, 0.08f, 0.09f, 1.0f);
		bool m_HudVisible = false;
		CUIRect m_HudRect{};
		CUIRect m_HudPillRect{};
		CMusicPlayerLyrics::EDisplayState m_LyricsState = CMusicPlayerLyrics::EDisplayState::Idle;
		CMusicPlayerLyrics::SLineWindow m_Lyrics;
	};

	struct SSpotifyTrack
	{
		bool m_Valid = false;
		bool m_Playing = false;
		bool m_Buffering = false;
		bool m_FromConnect = false;
		std::string m_Title;
		std::string m_Artist;
		std::string m_Album;
		std::string m_Uri;
		int64_t m_PositionMs = 0;
		int64_t m_DurationMs = 0;
	};

	CMusicPlayer();
	~CMusicPlayer() override;

	int Sizeof() const override { return sizeof(*this); }

	void OnReset() override;
	void OnUpdate() override;
	void OnRender() override;
	void OnShutdown() override;
	void OnWindowResize() override;

	SHudReservation HudReservation() const;
	vec2 GetHudPushOffsetForRect(const CUIRect &Rect, float CanvasWidth, float CanvasHeight, float Padding = 0.0f) const;
	CUIRect GetHudEditorRect(bool ForcePreview = false) const;
	bool GetDockInfo(SDockInfo &Out) const;
	void DockPrevious();
	void DockPlayPause();
	bool DrawCoverArt(const CUIRect &Rect, float Rounding); // the current cover, cropped and rounded like on the HUD
	void DockNext();
	bool GetSpotifyTrack(SSpotifyTrack &Out) const;
	void PlaySpotifyTrack(const char *pUri, int64_t PositionMs);
	void SeekSpotifyTo(int64_t PositionMs);
	void SetSpotifyPlaying(bool Playing);
	bool SpotifyConnectReady() const;
	CSpotifyConnect &SpotifyConnect() { return *m_pSpotifyConnect; }
	void RenderHudEditor(bool ForcePreview);
	// 667client: the HUD player with the current settings, drawn into a settings rect; it shows the song
	// that is playing, else a sample one
	void RenderSettingsPreview(const CUIRect &Rect);

private:
	class CImpl;
	std::unique_ptr<CImpl> m_pImpl;
	std::unique_ptr<CSpotifyConnect> m_pSpotifyConnect;
	bool m_SpotifyHelperChecked = false;
	std::string m_SpotifyHelperPath;

	// 667client: while a settings preview draws, HUD point P lands at m_RectPreviewOffset + P * m_RectPreviewScale in UI units
	bool m_RectPreview = false;
	vec2 m_RectPreviewOffset = vec2(0.0f, 0.0f);
	float m_RectPreviewScale = 1.0f;
	void MapHudScreen(float Width, float Height);
	void MapUiScreen(float Height);
	float PreviewPixelFactor(float Height) const;
	CUIRect PreviewClipRect(const CUIRect &UiRect, float Height) const;
	void UiClipEnable(const CUIRect &UiRect, float Height);

	void RenderMusicPlayer(bool ForcePreview);
	void RenderMusicPlayerCard(bool ForcePreview);
	void EnsureImpl();
	void UpdateSpotifyConnect();
	void UpdateLayout();
};

// rounded rect with an anti-aliased edge (the pill style); the music dock grows out of the pill with it
void MusicPlayerDrawSmoothRoundedRect(IGraphics *pGraphics, const CUIRect &Rect, float Radius, ColorRGBA Color, float PixelSize);

#endif
