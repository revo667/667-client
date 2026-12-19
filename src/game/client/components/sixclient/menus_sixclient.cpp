#include <base/io.h>
#include <base/math.h>
#include <base/str.h>
#include <base/time.h>

#include <engine/client.h>
#include <engine/font_icons.h>
#include <engine/graphics.h>
#include <engine/keys.h>
#include <engine/shared/config.h>
#include <engine/storage.h>
#include <engine/textrender.h>
#include <engine/updater.h>

#include <generated/client_data.h>
#include <generated/protocol.h>

#include <game/client/animstate.h>
#include <game/client/components/hud_layout.h>
#include <game/client/components/menus.h>
#include <game/client/components/sixclient/camera_extras.h>
#include <game/client/components/sixclient/config_presets.h>
#include <game/client/components/sixclient/cursor_trail.h>
#include <game/client/components/sixclient/fast_actions.h>
#include <game/client/components/sixclient/media_decoder.h>
#include <game/client/components/sixclient/menu_media_background.h>
#include <game/client/components/sixclient/settings_columns.h>
#include <game/client/components/sixclient/settings_search.h>
#include <game/client/components/sixclient/sixclient.h>
#include <game/client/components/sixclient/ui_theme/panel.h>
#include <game/client/components/sixclient/ui_theme/style.h>
#include <game/client/gameclient.h>
#include <game/client/lineinput.h>
#include <game/client/sc_ui_animations.h>
#include <game/client/ui.h>
#include <game/client/ui_listbox.h>
#include <game/client/ui_scrollregion.h>
#include <game/localization.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// 667client: Legacy mode. Turns off the client's own features that are on by default and that the
// player never changed (a default value is not in their config), so only what they set themselves
// stays. Only top-level features are listed: no updater, beta reports, timers, safety filters or the
// sub-options of features that are off anyway. It is applied when the switch is pressed, never at
// config load, so a feature the player turns back on later stays on.
namespace
{
	struct SLegacyFeature
	{
		const char *m_pName;
		int *m_pValue;
		int m_Default;
	};

#define SC_LEGACY_FEATURE(Var, Name) \
	{ \
		Name, &g_Config.m_##Var, DefaultConfig::Var}
	const SLegacyFeature gs_aLegacyFeatures[] = {
		SC_LEGACY_FEATURE(ScUiStyle, "sc_ui_style"),
		SC_LEGACY_FEATURE(ScEscMenuStyle, "sc_esc_menu_style"),
		SC_LEGACY_FEATURE(ScSettingsStyle, "sc_settings_style"),
		SC_LEGACY_FEATURE(ScUiSurfaceStyle, "sc_ui_surface_style"),
		SC_LEGACY_FEATURE(ScUiSurfaceOpacity, "sc_ui_surface_opacity"),
		SC_LEGACY_FEATURE(ScUiLiquidGlass, "sc_ui_liquid_glass"),
		SC_LEGACY_FEATURE(ScUiPillButtons, "sc_ui_pill_buttons"),
		SC_LEGACY_FEATURE(ScModernVoteMenu, "sc_modern_vote_menu"),
		SC_LEGACY_FEATURE(ScChatMessageActions, "sc_chat_message_actions"),
		SC_LEGACY_FEATURE(ScNotifySavesOnMap, "sc_notify_saves_on_map"),
		SC_LEGACY_FEATURE(ScShowSpectatorNames, "sc_show_spectator_names"),
		SC_LEGACY_FEATURE(ScClientIndicator, "sc_client_indicator"),
		SC_LEGACY_FEATURE(ScClientIndicatorShare, "sc_client_indicator_share"),
		SC_LEGACY_FEATURE(ScSpotifyIndicator, "sc_spotify_indicator"),
		SC_LEGACY_FEATURE(ScSpotifyNameplate, "sc_spotify_nameplate"),
		SC_LEGACY_FEATURE(ScSpotifyShare, "sc_spotify_share"),
		SC_LEGACY_FEATURE(ScSpotifyConnect, "sc_spotify_connect"),
		SC_LEGACY_FEATURE(ScDmEnabled, "sc_dm_enabled"),
		SC_LEGACY_FEATURE(ScDiscordRPC, "sc_discord_rpc"),
		SC_LEGACY_FEATURE(ScFreeviewNumpad, "sc_freeview_numpad"),
		SC_LEGACY_FEATURE(ScKogFriendPoints, "sc_kog_friend_points"),
		SC_LEGACY_FEATURE(ScFastActions, "sc_fast_actions"),
		SC_LEGACY_FEATURE(ScAssetsMarket, "sc_assets_market"),
		SC_LEGACY_FEATURE(ScBetterPreview, "sc_better_preview"),
		SC_LEGACY_FEATURE(ScMenuClickSound, "sc_menu_click_sound"),
		SC_LEGACY_FEATURE(ScMenuHoverSound, "sc_menu_hover_sound"),
		SC_LEGACY_FEATURE(ScMenuRainBackground, "sc_menu_rain_background"),
		SC_LEGACY_FEATURE(ScStartMenuFox, "sc_start_menu_fox"),
		SC_LEGACY_FEATURE(ScStartMenuIntro, "sc_start_menu_intro"),
		SC_LEGACY_FEATURE(ScStartMenuTextLogo, "sc_start_menu_text_logo"),
		SC_LEGACY_FEATURE(ScStartMenuMonoImages, "sc_start_menu_mono_images"),
		SC_LEGACY_FEATURE(ScShowFinishedMapOnEgo, "sc_show_finished_map_on_ego"),
		SC_LEGACY_FEATURE(ScServerMapPreview, "sc_server_map_preview"),
		SC_LEGACY_FEATURE(ScChatMediaPreview, "sc_chat_media_preview"),
		SC_LEGACY_FEATURE(ScAnimations, "sc_animations"),
		SC_LEGACY_FEATURE(ScModuleUiRevealAnimation, "sc_module_ui_reveal_animation"),
		SC_LEGACY_FEATURE(ScChatAnimation, "sc_chat_animation"),
		SC_LEGACY_FEATURE(ScChatOpenAnimation, "sc_chat_open_animation"),
		SC_LEGACY_FEATURE(ScChatTypingAnimation, "sc_chat_typing_animation"),
		SC_LEGACY_FEATURE(ScKillfeedAnimation, "sc_killfeed_animation"),
		SC_LEGACY_FEATURE(ScMainMenuAnimation, "sc_main_menu_animation"),
		SC_LEGACY_FEATURE(ScRunReport, "sc_run_report"),
		SC_LEGACY_FEATURE(ScRunFeedback, "sc_run_feedback"),
		SC_LEGACY_FEATURE(ScRunStatsSave, "sc_run_stats_save"),
		SC_LEGACY_FEATURE(ScMusicDock, "sc_music_dock"),
		SC_LEGACY_FEATURE(ScMusicPlayer, "sc_music_player"),
		SC_LEGACY_FEATURE(ScTeamScoreboard, "sc_team_scoreboard"),
		SC_LEGACY_FEATURE(ScFastPracticeHud, "sc_fast_practice_hud"),
		SC_LEGACY_FEATURE(TcShowFrozenHud, "tc_frozen_tees_hud"),
		SC_LEGACY_FEATURE(TcWarList, "tc_warlist"),
	};
#undef SC_LEGACY_FEATURE

	// what Legacy mode switched off, as console lines, so turning it off restores exactly that
	constexpr const char *LEGACY_MODE_BACKUP_FILE = "667Client/legacy_mode_backup.cfg";

	void SetLegacyMode(IConsole *pConsole, IStorage *pStorage, bool Enable)
	{
		if(Enable == (g_Config.m_ScLegacyMode != 0))
			return;
		if(Enable)
		{
			std::string Backup;
			char aLine[128];
			for(const SLegacyFeature &Feature : gs_aLegacyFeatures)
			{
				if(Feature.m_Default == 0 || *Feature.m_pValue != Feature.m_Default)
					continue; // changed by the player: theirs, keep it
				str_format(aLine, sizeof(aLine), "%s %d\n", Feature.m_pName, Feature.m_Default);
				Backup += aLine;
				str_format(aLine, sizeof(aLine), "%s 0", Feature.m_pName);
				pConsole->ExecuteLine(aLine, IConsole::CLIENT_ID_UNSPECIFIED); // through the console so the features' change hooks run
			}
			if(IOHANDLE File = pStorage->OpenFile(LEGACY_MODE_BACKUP_FILE, IOFLAG_WRITE, IStorage::TYPE_SAVE))
			{
				io_write(File, Backup.data(), Backup.size());
				io_close(File);
			}
		}
		else if(pStorage->FileExists(LEGACY_MODE_BACKUP_FILE, IStorage::TYPE_SAVE))
		{
			pConsole->ExecuteFile(LEGACY_MODE_BACKUP_FILE, IConsole::CLIENT_ID_UNSPECIFIED, false, IStorage::TYPE_SAVE);
			pStorage->RemoveFile(LEGACY_MODE_BACKUP_FILE, IStorage::TYPE_SAVE);
		}
		g_Config.m_ScLegacyMode = Enable ? 1 : 0;
	}
} // namespace

enum
{
	SIXCLIENT_TAB_VISUALS = 0,
	SIXCLIENT_TAB_GAMEPLAY,
	SIXCLIENT_TAB_OTHERS,
	SIXCLIENT_TAB_COSMETICS,
	SIXCLIENT_TAB_SENSITIVITY,
	SIXCLIENT_TAB_ASSETS,
	SIXCLIENT_TAB_CONFIGS,
	SIXCLIENT_TAB_INFO,
	SIXCLIENT_TAB_ASSETS_MARKET,
	SIXCLIENT_TAB_UI,
	SIXCLIENT_TAB_INPUTS,
	SIXCLIENT_TAB_PERFORMANCE,
	SIXCLIENT_TAB_BADGES,
	SIXCLIENT_TAB_USER_CUSTOMIZATION,
	// the TClient pages, which live here since TClient has no settings page of its own
	SIXCLIENT_TAB_TC_VISUAL,
	SIXCLIENT_TAB_TC_LATENCY,
	SIXCLIENT_TAB_TC_AUTOMATION,
	SIXCLIENT_TAB_TC_BINDWHEEL,
	SIXCLIENT_TAB_TC_CHATBINDS,
	SIXCLIENT_TAB_TC_WARLIST,
	SIXCLIENT_TAB_TC_STATUSBAR,
	SIXCLIENT_TAB_TC_INFO,
	NUM_SIXCLIENT_TABS,
};

static int s_CurSixClientTab = SIXCLIENT_TAB_VISUALS;

class CSixClientColumnSplit
{
	std::vector<float> m_vHeights;
	std::vector<bool> m_vLeft;
	int64_t m_LastRender = 0;
	bool m_NeedSplit = true;

	float Cost(float Gap) const
	{
		float Left = 0.0f;
		float Right = 0.0f;
		for(size_t i = 0; i < m_vHeights.size(); i++)
			(m_vLeft[i] ? Left : Right) += m_vHeights[i] + Gap;
		return std::max(Left, Right);
	}

public:
	void Begin(int NumBlocks, int DefaultSplit, float Gap, int RightFirst = -1)
	{
		const int64_t Now = time_get();
		if(Now - m_LastRender > time_freq() / 4)
			m_NeedSplit = true;
		m_LastRender = Now;
		if((int)m_vHeights.size() != NumBlocks)
		{
			m_vHeights.assign(NumBlocks, -1.0f);
			m_vLeft.assign(NumBlocks, false);
			for(int i = 0; i < NumBlocks; i++)
				m_vLeft[i] = i < DefaultSplit;
			m_NeedSplit = true;
		}
		if(!m_NeedSplit || std::any_of(m_vHeights.begin(), m_vHeights.end(), [](float Height) { return Height < 0.0f; }))
			return;
		std::vector<bool> vBest = m_vLeft;
		float BestCost = -1.0f;
		const auto Try = [&]() {
			const float TryCost = Cost(Gap);
			if(BestCost < 0.0f || TryCost < BestCost)
			{
				BestCost = TryCost;
				vBest = m_vLeft;
			}
		};
		if(RightFirst < 0)
		{
			for(int Split = 1; Split < NumBlocks; Split++)
			{
				for(int i = 0; i < NumBlocks; i++)
					m_vLeft[i] = i < Split;
				Try();
			}
		}
		else
		{
			for(int Spill = 0; Spill < NumBlocks - RightFirst; Spill++)
			{
				for(int i = 0; i < NumBlocks; i++)
					m_vLeft[i] = i < RightFirst || i >= NumBlocks - Spill;
				Try();
			}
		}
		m_vLeft = vBest;
		m_NeedSplit = false;
	}
	bool IsLeft(int Index) const { return SixClientSettingsColumns::SingleColumn() || m_vLeft[Index]; }
	void Record(int Index, float Height) { m_vHeights[Index] = Height; }
};
static bool s_ShowSixClientFun = false;

void CMenus::SetSixClientSettingsTab(int Tab)
{
	if(Tab < SIXCLIENT_TAB_VISUALS || Tab >= NUM_SIXCLIENT_TABS)
		Tab = SIXCLIENT_TAB_VISUALS;
	// anti latency moved into Inputs and the TClient info page is gone
	if(Tab == SIXCLIENT_TAB_TC_LATENCY)
		Tab = SIXCLIENT_TAB_INPUTS;
	else if(Tab == SIXCLIENT_TAB_TC_INFO)
		Tab = SIXCLIENT_TAB_INFO;
	s_CurSixClientTab = Tab;
}

int CMenus::GetSixClientSettingsTab() const
{
	return s_CurSixClientTab;
}

void CMenus::OpenSixClientFun()
{
	s_CurSixClientTab = SIXCLIENT_TAB_INFO;
	s_ShowSixClientFun = true;
}

void CMenus::CloseSixClientFun()
{
	s_ShowSixClientFun = false;
}

static unsigned ScUiThemeParseHex(const char *pValue)
{
	if(pValue[0] == '$')
		++pValue;
	return (unsigned)str_toulong_base(pValue, 16);
}

static bool ScUiThemeParseKvInt(const char *pToken, const char *pKey, int *pOut)
{
	const int KeyLen = str_length(pKey);
	if(str_comp_nocase_num(pToken, pKey, KeyLen) != 0 || pToken[KeyLen] != '=')
		return false;
	*pOut = str_toint(pToken + KeyLen + 1);
	return true;
}

static bool ScUiThemeParseKvColor(const char *pToken, const char *pKey, unsigned *pOut)
{
	const int KeyLen = str_length(pKey);
	if(str_comp_nocase_num(pToken, pKey, KeyLen) != 0 || pToken[KeyLen] != '=')
		return false;
	*pOut = ScUiThemeParseHex(pToken + KeyLen + 1);
	return true;
}

static bool ScUiThemeParseElemLine(const char *pLine, int *pEnable, unsigned *pColor, int *pGradient, unsigned *pGradientColor, int *pAccent, unsigned *pAccentColor, int *pOpacity)
{
	char aTok[128];
	const char *pCursor = pLine;
	bool First = true;
	while((pCursor = str_next_token(pCursor, " \t", aTok, sizeof(aTok))))
	{
		if(First)
		{
			First = false;
			continue;
		}
		ScUiThemeParseKvInt(aTok, "enable", pEnable) ||
			ScUiThemeParseKvColor(aTok, "color", pColor) ||
			ScUiThemeParseKvInt(aTok, "gradient", pGradient) ||
			ScUiThemeParseKvColor(aTok, "gradient_color", pGradientColor) ||
			ScUiThemeParseKvInt(aTok, "accent", pAccent) ||
			ScUiThemeParseKvColor(aTok, "accent_color", pAccentColor) ||
			(pOpacity && ScUiThemeParseKvInt(aTok, "opacity", pOpacity));
	}
	return true;
}

static bool ScUiThemeImportFromText(const char *pText)
{
	if(!pText || !str_startswith(pText, "SC_UI_THEME_EXPORT"))
		return false;

	const char *p = pText;
	while(*p)
	{
		char aLine[512];
		int i = 0;
		while(*p && *p != '\n' && *p != '\r' && i < (int)sizeof(aLine) - 1)
			aLine[i++] = *p++;
		aLine[i] = '\0';
		while(*p == '\n' || *p == '\r')
			++p;
		if(aLine[0] == '\0' || str_startswith(aLine, "SC_UI_THEME_EXPORT"))
			continue;

		if(str_startswith(aLine, "animate_speed="))
		{
			g_Config.m_ScCustomUiGradientAnimateSpeed = std::clamp(str_toint(aLine + 14), 0, 100);
			continue;
		}
		if(str_startswith(aLine, "background="))
		{
			g_Config.m_ScCustomUiBackground = str_toint(aLine + 11) != 0 ? 1 : 0;
			continue;
		}
		if(str_startswith(aLine, "ui_color="))
		{
			g_Config.m_UiColor = ScUiThemeParseHex(aLine + 9);
			continue;
		}

		auto ApplyElem = [&](const char *pName, int *pEnable, unsigned *pColor, int *pGradient, unsigned *pGradientColor, int *pAccent, unsigned *pAccentColor, int *pOpacity = nullptr) {
			if(str_startswith(aLine, pName) && (aLine[str_length(pName)] == ' ' || aLine[str_length(pName)] == '\t'))
				ScUiThemeParseElemLine(aLine, pEnable, pColor, pGradient, pGradientColor, pAccent, pAccentColor, pOpacity);
		};
		ApplyElem("text", &g_Config.m_ScCustomUiText, &g_Config.m_ScCustomUiTextColor, &g_Config.m_ScCustomUiTextGradient, &g_Config.m_ScCustomUiTextGradientColor, &g_Config.m_ScCustomUiTextUseAccent, &g_Config.m_ScCustomUiTextAccentColor);
		ApplyElem("checkbox", &g_Config.m_ScCustomUiCheckbox, &g_Config.m_ScCustomUiCheckboxColor, &g_Config.m_ScCustomUiCheckboxGradient, &g_Config.m_ScCustomUiCheckboxGradientColor, &g_Config.m_ScCustomUiCheckboxUseAccent, &g_Config.m_ScCustomUiCheckboxAccentColor);
		ApplyElem("scrollbar", &g_Config.m_ScCustomUiScrollbar, &g_Config.m_ScCustomUiScrollbarColor, &g_Config.m_ScCustomUiScrollbarGradient, &g_Config.m_ScCustomUiScrollbarGradientColor, &g_Config.m_ScCustomUiScrollbarUseAccent, &g_Config.m_ScCustomUiScrollbarAccentColor);
		ApplyElem("button", &g_Config.m_ScCustomUiButton, &g_Config.m_ScCustomUiButtonColor, &g_Config.m_ScCustomUiButtonGradient, &g_Config.m_ScCustomUiButtonGradientColor, &g_Config.m_ScCustomUiButtonUseAccent, &g_Config.m_ScCustomUiButtonAccentColor);
		ApplyElem("droplist", &g_Config.m_ScCustomUiDropdown, &g_Config.m_ScCustomUiDropdownColor, &g_Config.m_ScCustomUiDropdownGradient, &g_Config.m_ScCustomUiDropdownGradientColor, &g_Config.m_ScCustomUiDropdownUseAccent, &g_Config.m_ScCustomUiDropdownAccentColor);
		ApplyElem("input", &g_Config.m_ScCustomUiEditBox, &g_Config.m_ScCustomUiEditBoxColor, &g_Config.m_ScCustomUiEditBoxGradient, &g_Config.m_ScCustomUiEditBoxGradientColor, &g_Config.m_ScCustomUiEditBoxUseAccent, &g_Config.m_ScCustomUiEditBoxAccentColor);
		ApplyElem("block", &g_Config.m_ScCustomUiBlock, &g_Config.m_ScCustomUiBlockColor, &g_Config.m_ScCustomUiBlockGradient, &g_Config.m_ScCustomUiBlockGradientColor, &g_Config.m_ScCustomUiBlockUseAccent, &g_Config.m_ScCustomUiBlockAccentColor, &g_Config.m_ScCustomUiBlockOpacity);
		ApplyElem("panel", &g_Config.m_ScCustomUiMainPanel, &g_Config.m_ScCustomUiMainPanelColor, &g_Config.m_ScCustomUiMainPanelGradient, &g_Config.m_ScCustomUiMainPanelGradientColor, &g_Config.m_ScCustomUiMainPanelUseAccent, &g_Config.m_ScCustomUiMainPanelAccentColor, &g_Config.m_ScCustomUiMainPanelOpacity);
		ApplyElem("nav", &g_Config.m_ScCustomUiNavTab, &g_Config.m_ScCustomUiNavTabColor, &g_Config.m_ScCustomUiNavTabGradient, &g_Config.m_ScCustomUiNavTabGradientColor, &g_Config.m_ScCustomUiNavTabUseAccent, &g_Config.m_ScCustomUiNavTabAccentColor, &g_Config.m_ScCustomUiNavTabOpacity);
		ApplyElem("badge", &g_Config.m_ScCustomUiBadge, &g_Config.m_ScCustomUiBadgeColor, &g_Config.m_ScCustomUiBadgeGradient, &g_Config.m_ScCustomUiBadgeGradientColor, &g_Config.m_ScCustomUiBadgeUseAccent, &g_Config.m_ScCustomUiBadgeAccentColor);
		ApplyElem("binds", &g_Config.m_ScCustomUiBind, &g_Config.m_ScCustomUiBindColor, &g_Config.m_ScCustomUiBindGradient, &g_Config.m_ScCustomUiBindGradientColor, &g_Config.m_ScCustomUiBindUseAccent, &g_Config.m_ScCustomUiBindAccentColor);
	}
	g_Config.m_ScCustomUiBlockOpacity = std::clamp(g_Config.m_ScCustomUiBlockOpacity, 0, 100);
	g_Config.m_ScCustomUiMainPanelOpacity = std::clamp(g_Config.m_ScCustomUiMainPanelOpacity, 0, 100);
	g_Config.m_ScCustomUiNavTabOpacity = std::clamp(g_Config.m_ScCustomUiNavTabOpacity, 0, 100);
	return true;
}

// Puts every UI Themes color back to what a fresh install has.
static void ScUiThemeResetDefaults()
{
	g_Config.m_ScUiThemeElement = 0;
	g_Config.m_ScCustomUiBackground = 0;
	g_Config.m_ScCustomUiText = 0;
	g_Config.m_ScCustomUiTextColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiTextGradient = 0;
	g_Config.m_ScCustomUiTextGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiTextUseAccent = 0;
	g_Config.m_ScCustomUiTextAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiCheckbox = 0;
	g_Config.m_ScCustomUiCheckboxColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiCheckboxGradient = 0;
	g_Config.m_ScCustomUiCheckboxGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiCheckboxUseAccent = 0;
	g_Config.m_ScCustomUiCheckboxAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiScrollbar = 0;
	g_Config.m_ScCustomUiScrollbarColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiScrollbarGradient = 0;
	g_Config.m_ScCustomUiScrollbarGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiScrollbarUseAccent = 0;
	g_Config.m_ScCustomUiScrollbarAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiButton = 0;
	g_Config.m_ScCustomUiButtonColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiButtonGradient = 0;
	g_Config.m_ScCustomUiButtonGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiButtonUseAccent = 0;
	g_Config.m_ScCustomUiButtonAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiDropdown = 0;
	g_Config.m_ScCustomUiDropdownColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiDropdownGradient = 0;
	g_Config.m_ScCustomUiDropdownGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiDropdownUseAccent = 0;
	g_Config.m_ScCustomUiDropdownAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiEditBox = 0;
	g_Config.m_ScCustomUiEditBoxColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiEditBoxGradient = 0;
	g_Config.m_ScCustomUiEditBoxGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiEditBoxUseAccent = 0;
	g_Config.m_ScCustomUiEditBoxAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiBlock = 0;
	g_Config.m_ScCustomUiBlockColor = 0xFF000000U;
	g_Config.m_ScCustomUiBlockGradient = 0;
	g_Config.m_ScCustomUiBlockGradientColor = 0xFF000000U;
	g_Config.m_ScCustomUiBlockUseAccent = 0;
	g_Config.m_ScCustomUiBlockAccentColor = 0xFF000000U;
	g_Config.m_ScCustomUiBlockOpacity = 25;
	g_Config.m_ScCustomUiMainPanel = 0;
	g_Config.m_ScCustomUiMainPanelColor = 0xFF000000U;
	g_Config.m_ScCustomUiMainPanelGradient = 0;
	g_Config.m_ScCustomUiMainPanelGradientColor = 0xFF000000U;
	g_Config.m_ScCustomUiMainPanelUseAccent = 0;
	g_Config.m_ScCustomUiMainPanelAccentColor = 0xFF000000U;
	g_Config.m_ScCustomUiMainPanelOpacity = 50;
	g_Config.m_ScCustomUiNavTab = 0;
	g_Config.m_ScCustomUiNavTabColor = 0xFF000000U;
	g_Config.m_ScCustomUiNavTabGradient = 0;
	g_Config.m_ScCustomUiNavTabGradientColor = 0xFF000000U;
	g_Config.m_ScCustomUiNavTabUseAccent = 0;
	g_Config.m_ScCustomUiNavTabAccentColor = 0xFF000000U;
	g_Config.m_ScCustomUiNavTabOpacity = 50;
	g_Config.m_ScCustomUiBadge = 0;
	g_Config.m_ScCustomUiBadgeColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiBadgeGradient = 0;
	g_Config.m_ScCustomUiBadgeGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiBadgeUseAccent = 0;
	g_Config.m_ScCustomUiBadgeAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiBind = 0;
	g_Config.m_ScCustomUiBindColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiBindGradient = 0;
	g_Config.m_ScCustomUiBindGradientColor = 0xFFA0A0A0U;
	g_Config.m_ScCustomUiBindUseAccent = 0;
	g_Config.m_ScCustomUiBindAccentColor = 0xFFFFFFFFU;
	g_Config.m_ScCustomUiGradientAnimateSpeed = 35;
	g_Config.m_UiColor = 0xE4A046AFU;
}

// Ready-made UI themes shown as cards at the top of the UI Themes block. Each one fills the per-element colors below.
struct SScUiThemePreset
{
	const char *m_pName;
	unsigned m_Bg; // 0xRRGGBB
	unsigned m_Accent;
	unsigned m_Accent2;
	bool m_Default; // the stock red look: UI Themes off, every color reset
};

static const SScUiThemePreset gs_aScUiThemePresets[] = {
	{"Default", 0x1E1214, 0xED333B, 0xB81D2A, true},
	{"Sakura", 0x2A1626, 0xF49AC1, 0xE07BB8},
	{"Dark", 0x131318, 0xA99CFF, 0x7C6CF2},
	{"Ocean", 0x0D1C2E, 0x3FA2F5, 0x4FE0E0},
	{"Matcha", 0x152114, 0x8FD45A, 0xC8E66A},
	{"Neon", 0x120A1C, 0xFF4FD8, 0x3EF0FF},
};

static ColorRGBA ScUiThemeRgb(unsigned Rgb, float Alpha = 1.0f)
{
	return ColorRGBA(((Rgb >> 16) & 0xFF) / 255.0f, ((Rgb >> 8) & 0xFF) / 255.0f, (Rgb & 0xFF) / 255.0f, Alpha);
}

static ColorRGBA ScUiThemeMix(ColorRGBA A, ColorRGBA B, float T)
{
	return ColorRGBA(A.r + (B.r - A.r) * T, A.g + (B.g - A.g) * T, A.b + (B.b - A.b) * T, A.a + (B.a - A.a) * T);
}

static unsigned ScUiThemePack(ColorRGBA Color)
{
	return color_cast<ColorHSLA>(Color).Pack(true);
}

struct SScUiThemePresetColors
{
	unsigned m_Bg;
	unsigned m_Block;
	unsigned m_Soft;
	unsigned m_Accent;
	unsigned m_Accent2;
	unsigned m_UiColor;
};

static SScUiThemePresetColors ScUiThemePresetColors(const SScUiThemePreset &Preset)
{
	const ColorRGBA Bg = ScUiThemeRgb(Preset.m_Bg);
	const ColorRGBA Accent = ScUiThemeRgb(Preset.m_Accent);
	SScUiThemePresetColors Colors;
	Colors.m_Bg = ScUiThemePack(Bg);
	Colors.m_Block = ScUiThemePack(ScUiThemeMix(Bg, Accent, 0.12f));
	Colors.m_Soft = ScUiThemePack(ScUiThemeMix(Accent, ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f), 0.55f));
	Colors.m_Accent = ScUiThemePack(Accent);
	Colors.m_Accent2 = ScUiThemePack(ScUiThemeRgb(Preset.m_Accent2));
	Colors.m_UiColor = ScUiThemePack(ScUiThemeRgb(Preset.m_Bg, 0xAF / 255.0f));
	return Colors;
}

static void ScUiThemeApplyPreset(const SScUiThemePreset &Preset)
{
	if(Preset.m_Default)
	{
		ScUiThemeResetDefaults();
		g_Config.m_ScUiThemes = 0;
		return;
	}
	const SScUiThemePresetColors C = ScUiThemePresetColors(Preset);
	auto SetElem = [](int *pEnable, unsigned *pColor, int *pGradient, unsigned *pGradientColor, int *pAccent, unsigned *pAccentColor, unsigned Color, unsigned GradientColor, bool Gradient, unsigned AccentColor, bool Accent) {
		*pEnable = 1;
		*pColor = Color;
		*pGradient = Gradient ? 1 : 0;
		*pGradientColor = GradientColor;
		*pAccent = Accent ? 1 : 0;
		*pAccentColor = AccentColor;
	};

	g_Config.m_ScUiThemes = 1;
	g_Config.m_ScCustomUiText = 0;
	SetElem(&g_Config.m_ScCustomUiCheckbox, &g_Config.m_ScCustomUiCheckboxColor, &g_Config.m_ScCustomUiCheckboxGradient, &g_Config.m_ScCustomUiCheckboxGradientColor, &g_Config.m_ScCustomUiCheckboxUseAccent, &g_Config.m_ScCustomUiCheckboxAccentColor, C.m_Accent, C.m_Accent2, false, C.m_Accent, false);
	SetElem(&g_Config.m_ScCustomUiScrollbar, &g_Config.m_ScCustomUiScrollbarColor, &g_Config.m_ScCustomUiScrollbarGradient, &g_Config.m_ScCustomUiScrollbarGradientColor, &g_Config.m_ScCustomUiScrollbarUseAccent, &g_Config.m_ScCustomUiScrollbarAccentColor, C.m_Accent, C.m_Accent2, true, C.m_Accent, false);
	SetElem(&g_Config.m_ScCustomUiButton, &g_Config.m_ScCustomUiButtonColor, &g_Config.m_ScCustomUiButtonGradient, &g_Config.m_ScCustomUiButtonGradientColor, &g_Config.m_ScCustomUiButtonUseAccent, &g_Config.m_ScCustomUiButtonAccentColor, C.m_Soft, C.m_Accent2, false, C.m_Accent, true);
	SetElem(&g_Config.m_ScCustomUiDropdown, &g_Config.m_ScCustomUiDropdownColor, &g_Config.m_ScCustomUiDropdownGradient, &g_Config.m_ScCustomUiDropdownGradientColor, &g_Config.m_ScCustomUiDropdownUseAccent, &g_Config.m_ScCustomUiDropdownAccentColor, C.m_Soft, C.m_Accent2, false, C.m_Accent, true);
	SetElem(&g_Config.m_ScCustomUiEditBox, &g_Config.m_ScCustomUiEditBoxColor, &g_Config.m_ScCustomUiEditBoxGradient, &g_Config.m_ScCustomUiEditBoxGradientColor, &g_Config.m_ScCustomUiEditBoxUseAccent, &g_Config.m_ScCustomUiEditBoxAccentColor, C.m_Soft, C.m_Accent2, false, C.m_Accent, true);
	SetElem(&g_Config.m_ScCustomUiBlock, &g_Config.m_ScCustomUiBlockColor, &g_Config.m_ScCustomUiBlockGradient, &g_Config.m_ScCustomUiBlockGradientColor, &g_Config.m_ScCustomUiBlockUseAccent, &g_Config.m_ScCustomUiBlockAccentColor, C.m_Block, C.m_Bg, false, C.m_Block, false);
	SetElem(&g_Config.m_ScCustomUiMainPanel, &g_Config.m_ScCustomUiMainPanelColor, &g_Config.m_ScCustomUiMainPanelGradient, &g_Config.m_ScCustomUiMainPanelGradientColor, &g_Config.m_ScCustomUiMainPanelUseAccent, &g_Config.m_ScCustomUiMainPanelAccentColor, C.m_Bg, C.m_Block, false, C.m_Bg, false);
	SetElem(&g_Config.m_ScCustomUiNavTab, &g_Config.m_ScCustomUiNavTabColor, &g_Config.m_ScCustomUiNavTabGradient, &g_Config.m_ScCustomUiNavTabGradientColor, &g_Config.m_ScCustomUiNavTabUseAccent, &g_Config.m_ScCustomUiNavTabAccentColor, C.m_Bg, C.m_Block, false, C.m_Accent, true);
	SetElem(&g_Config.m_ScCustomUiBadge, &g_Config.m_ScCustomUiBadgeColor, &g_Config.m_ScCustomUiBadgeGradient, &g_Config.m_ScCustomUiBadgeGradientColor, &g_Config.m_ScCustomUiBadgeUseAccent, &g_Config.m_ScCustomUiBadgeAccentColor, C.m_Accent, C.m_Accent2, true, C.m_Accent, false);
	SetElem(&g_Config.m_ScCustomUiBind, &g_Config.m_ScCustomUiBindColor, &g_Config.m_ScCustomUiBindGradient, &g_Config.m_ScCustomUiBindGradientColor, &g_Config.m_ScCustomUiBindUseAccent, &g_Config.m_ScCustomUiBindAccentColor, C.m_Soft, C.m_Accent2, false, C.m_Accent, true);
	g_Config.m_ScCustomUiBlockOpacity = 35;
	g_Config.m_ScCustomUiMainPanelOpacity = 60;
	g_Config.m_ScCustomUiNavTabOpacity = 50;
	g_Config.m_UiColor = C.m_UiColor;
}

// A card counts as selected while UI Themes is on and the colors it sets are still in place.
static bool ScUiThemeIsPresetActive(const SScUiThemePreset &Preset)
{
	if(Preset.m_Default)
		return !g_Config.m_ScUiThemes;
	if(!g_Config.m_ScUiThemes)
		return false;
	const SScUiThemePresetColors C = ScUiThemePresetColors(Preset);
	return g_Config.m_ScCustomUiCheckbox && g_Config.m_ScCustomUiCheckboxColor == C.m_Accent &&
	       g_Config.m_ScCustomUiButton && g_Config.m_ScCustomUiButtonColor == C.m_Soft &&
	       g_Config.m_ScCustomUiMainPanel && g_Config.m_ScCustomUiMainPanelColor == C.m_Bg &&
	       g_Config.m_ScCustomUiNavTab && g_Config.m_ScCustomUiNavTabAccentColor == C.m_Accent &&
	       g_Config.m_ScCustomUiScrollbar && g_Config.m_ScCustomUiScrollbarGradientColor == C.m_Accent2;
}

void CMenus::RenderSettingsSixClientChatBlock(CUIRect &Column)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;
	const float ColorPickerLineSize = 22.0f;
	const float ColorPickerSpacing = 3.5f;

	const bool ModernExpanded = g_Config.m_ScChatModernStyle != 0;
	const float ModernExpandedTargetHeight = MarginSmall + LineSize + MarginSmall + LineSize + 7.0f * (ColorPickerSpacing + ColorPickerLineSize);
	const float ModernExpandedHeight = SC_MODULE_REVEAL(ModernExpanded, ModernExpandedTargetHeight, Client()->RenderFrameTime());
	const float BlockHeight = LineSize + MarginSmall + SETTINGS_PREVIEW_HEIGHT + MarginSmall + LineSize + 7.0f * (MarginSmall + LineSize) + ModernExpandedHeight;

	CUIRect Block;
	Column.HSplitTop(BeginSettingsBlock("settings_chat", BlockHeight), &Block, &Column);
	CUIRect BlockBg = Block;
	BlockBg.w += BlockPadding;
	BlockBg.h += BlockPadding;
	BlockBg.x -= BlockPadding * 0.5f;
	BlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&BlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScChatModernStyle, &BlockBg);

	CUIRect Content, Label, Button;
	Block.HSplitTop(LineSize, &Label, &Block);
	CUIRect TitleLabel, ResetButton;
	Label.VSplitRight(LineSize + 8.0f, &TitleLabel, &ResetButton);
	static CButtonContainer s_ChatResetButton;
	const bool ResetClicked = Ui()->DoButton_FontIcon(&s_ChatResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &ResetButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_ChatResetButton, &ResetButton, ScLocalize("Reset to defaults"));
	if(ResetClicked)
	{
		g_Config.m_ScSilentTyping = DefaultConfig::ScSilentTyping;
		g_Config.m_ScChatModernStyle = DefaultConfig::ScChatModernStyle;
		g_Config.m_ScChatModernSize = DefaultConfig::ScChatModernSize;
		g_Config.m_ScChatModernTextColor = DefaultConfig::ScChatModernTextColor;
		g_Config.m_ScChatModernNameColor = DefaultConfig::ScChatModernNameColor;
		g_Config.m_ScChatModernBgColor = DefaultConfig::ScChatModernBgColor;
		g_Config.m_ScChatModernBarColor = DefaultConfig::ScChatModernBarColor;
		g_Config.m_ScChatModernServerColor = DefaultConfig::ScChatModernServerColor;
		g_Config.m_ScChatModernMentionColor = DefaultConfig::ScChatModernMentionColor;
		g_Config.m_ScChatModernHeartColor = DefaultConfig::ScChatModernHeartColor;
		g_Config.m_ScChatAnimation = DefaultConfig::ScChatAnimation;
		g_Config.m_ScChatAnimationMs = DefaultConfig::ScChatAnimationMs;
		g_Config.m_ScChatOpenAnimation = DefaultConfig::ScChatOpenAnimation;
		g_Config.m_ScChatOpenAnimationMs = DefaultConfig::ScChatOpenAnimationMs;
		g_Config.m_ScChatTypingAnimation = DefaultConfig::ScChatTypingAnimation;
		g_Config.m_ScChatTypingAnimationMs = DefaultConfig::ScChatTypingAnimationMs;
	}
	TitleLabel.VSplitRight(MarginSmall, &TitleLabel, nullptr);
	DoSettingsBlockTitle(&TitleLabel, ScLocalize("Chat"), HeadlineFontSize);
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	DoSettingsBlockPreview(&Block, SETTINGS_PREVIEW_CHAT);

	Block.HSplitTop(LineSize, &Content, &Block);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSilentTyping, ScLocalize("Silent typing"), &g_Config.m_ScSilentTyping, &Content, LineSize);

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Content, &Block);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatAnimation, ScLocalize("Chat message animations"), &g_Config.m_ScChatAnimation, &Content, LineSize);
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Button, &Block);
	Ui()->DoScrollbarOption(&g_Config.m_ScChatAnimationMs, &g_Config.m_ScChatAnimationMs, &Button, ScLocalize("Chat message (ms)"), 1, 500);

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Content, &Block);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatOpenAnimation, ScLocalize("Chat open animation"), &g_Config.m_ScChatOpenAnimation, &Content, LineSize);
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Button, &Block);
	Ui()->DoScrollbarOption(&g_Config.m_ScChatOpenAnimationMs, &g_Config.m_ScChatOpenAnimationMs, &Button, ScLocalize("Chat open (ms)"), 1, 500);

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Content, &Block);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatTypingAnimation, ScLocalize("Chat typing animation"), &g_Config.m_ScChatTypingAnimation, &Content, LineSize);
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Button, &Block);
	Ui()->DoScrollbarOption(&g_Config.m_ScChatTypingAnimationMs, &g_Config.m_ScChatTypingAnimationMs, &Button, ScLocalize("Chat typing (ms)"), 1, 500);

	{
		Block.HSplitTop(MarginSmall, nullptr, &Block);
		CUIRect ChatStyleRow, ChatStyleLabel, OldChatButton, ModernChatButton;
		Block.HSplitTop(LineSize, &ChatStyleRow, &Block);
		ChatStyleRow.VSplitLeft(150.0f, &ChatStyleLabel, &ChatStyleRow);
		Ui()->DoLabel(&ChatStyleLabel, ScLocalize("Chat style"), 14.0f, TEXTALIGN_ML);
		ChatStyleRow.VSplitMid(&OldChatButton, &ModernChatButton, 2.0f);
		static CButtonContainer s_OldChatButton;
		static CButtonContainer s_ModernChatButton;
		if(DoButton_Menu(&s_OldChatButton, ScLocalize("Old chat"), g_Config.m_ScChatModernStyle == 0, &OldChatButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
			g_Config.m_ScChatModernStyle = 0;
		if(DoButton_Menu(&s_ModernChatButton, ScLocalize("Modern chat"), g_Config.m_ScChatModernStyle == 1, &ModernChatButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
			g_Config.m_ScChatModernStyle = 1;
		Ui()->DoToolTip(&s_ModernChatButton, &ModernChatButton, ScLocalize("Every chat line gets its own rounded background with a colored bar on the left: green for server messages, white for players"));
	}

	if(ModernExpandedHeight <= 0.5f)
		return;

	CUIRect Visible = Block;
	Visible.h = ModernExpandedHeight;
	Ui()->ClipEnable(&Visible);

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Button, &Block);
	Ui()->DoScrollbarOption(&g_Config.m_ScChatModernSize, &g_Config.m_ScChatModernSize, &Button, ScLocalize("Modern chat size"), 50, 200, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Label, &Block);
	Ui()->DoLabel(&Label, ScLocalize("Modern chat colors"), 14.0f, TEXTALIGN_ML);

	static CButtonContainer s_ModernTextColorButton;
	DoLine_ColorPicker(&s_ModernTextColorButton, ColorPickerLineSize, 13.0f, ColorPickerSpacing, &Block, ScLocalize("Message text"), &g_Config.m_ScChatModernTextColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatModernTextColor)), false);
	static CButtonContainer s_ModernNameColorButton;
	DoLine_ColorPicker(&s_ModernNameColorButton, ColorPickerLineSize, 13.0f, ColorPickerSpacing, &Block, ScLocalize("Player names"), &g_Config.m_ScChatModernNameColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatModernNameColor)), false);
	static CButtonContainer s_ModernBgColorButton;
	DoLine_ColorPicker(&s_ModernBgColorButton, ColorPickerLineSize, 13.0f, ColorPickerSpacing, &Block, ScLocalize("Background"), &g_Config.m_ScChatModernBgColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatModernBgColor, true)), false, nullptr, true);
	static CButtonContainer s_ModernBarColorButton;
	DoLine_ColorPicker(&s_ModernBarColorButton, ColorPickerLineSize, 13.0f, ColorPickerSpacing, &Block, ScLocalize("Left bar"), &g_Config.m_ScChatModernBarColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatModernBarColor)), false);
	static CButtonContainer s_ModernServerColorButton;
	DoLine_ColorPicker(&s_ModernServerColorButton, ColorPickerLineSize, 13.0f, ColorPickerSpacing, &Block, ScLocalize("Server messages"), &g_Config.m_ScChatModernServerColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatModernServerColor)), false);
	static CButtonContainer s_ModernMentionColorButton;
	DoLine_ColorPicker(&s_ModernMentionColorButton, ColorPickerLineSize, 13.0f, ColorPickerSpacing, &Block, ScLocalize("Mentions"), &g_Config.m_ScChatModernMentionColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatModernMentionColor)), false);
	static CButtonContainer s_ModernHeartColorButton;
	DoLine_ColorPicker(&s_ModernHeartColorButton, ColorPickerLineSize, 13.0f, ColorPickerSpacing, &Block, ScLocalize("Friend heart"), &g_Config.m_ScChatModernHeartColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatModernHeartColor)), false);

	Ui()->ClipDisable();
}

void CMenus::RenderSettingsSixClientChatMediaBlock(CUIRect &Column)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;

	const bool Expanded = g_Config.m_ScChatMediaPreview != 0;
	const float DomainsHeight = g_Config.m_ScChatMediaContentFilter ? 2.0f * (MarginSmall + LineSize) : 0.0f;
	const float ExpandedTargetHeight = 5.0f * (MarginSmall + LineSize) + DomainsHeight;
	const float ExpandedHeight = SC_MODULE_REVEAL(Expanded, ExpandedTargetHeight, Client()->RenderFrameTime());
	const float HeaderHeight = LineSize + MarginSmall + SETTINGS_PREVIEW_HEIGHT + MarginSmall + LineSize;
	const float BlockHeight = HeaderHeight + ExpandedHeight;

	CUIRect Block;
	Column.HSplitTop(BeginSettingsBlock("settings_chat_media", BlockHeight), &Block, &Column);
	CUIRect BlockBg = Block;
	BlockBg.w += BlockPadding;
	BlockBg.h += BlockPadding;
	BlockBg.x -= BlockPadding * 0.5f;
	BlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&BlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScChatMediaPreview, &BlockBg);

	CUIRect Content, Label, Button;
	Block.HSplitTop(LineSize, &Label, &Block);
	DoSettingsBlockTitle(&Label, ScLocalize("Chat Media"), HeadlineFontSize);
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	DoSettingsBlockPreview(&Block, SETTINGS_PREVIEW_CHAT_MEDIA);

	CChat &Chat = GameClient()->m_Chat;
	Block.HSplitTop(LineSize, &Content, &Block);
	if(DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatMediaPreview, ScLocalize("Render media previews from chat links"), &g_Config.m_ScChatMediaPreview, &Content, LineSize))
		Chat.RebuildChat();

	if(ExpandedHeight <= 0.5f)
		return;

	CUIRect Visible = Block;
	Visible.h = ExpandedHeight;
	Ui()->ClipEnable(&Visible);

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Content, &Block);
	if(DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatMediaPhotos, ScLocalize("Show photos in chat media"), &g_Config.m_ScChatMediaPhotos, &Content, LineSize))
		Chat.RebuildChat();

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Content, &Block);
	if(DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatMediaGifs, ScLocalize("Show GIFs in chat media"), &g_Config.m_ScChatMediaGifs, &Content, LineSize))
		Chat.RebuildChat();

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Content, &Block);
	if(DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatMediaContentFilter, ScLocalize("Content filtering"), &g_Config.m_ScChatMediaContentFilter, &Content, LineSize))
		Chat.RebuildChat();

	if(g_Config.m_ScChatMediaContentFilter)
	{
		Block.HSplitTop(MarginSmall, nullptr, &Block);
		Block.HSplitTop(LineSize, &Label, &Block);
		Ui()->DoLabel(&Label, ScLocalize("Allowed media domains"), 12.0f, TEXTALIGN_ML);
		Block.HSplitTop(MarginSmall, nullptr, &Block);
		Block.HSplitTop(LineSize, &Button, &Block);
		static CLineInput DomainsInput(g_Config.m_ScChatMediaAllowedDomains, sizeof(g_Config.m_ScChatMediaAllowedDomains));
		DomainsInput.SetEmptyText("tenor.com; imgur.com; giphy.com; gifs.teeworlds.xyz");
		if(Ui()->DoClearableEditBox(&DomainsInput, &Button, 14.0f))
			Chat.RebuildChat();
	}

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Button, &Block);
	if(Ui()->DoScrollbarOption(&g_Config.m_ScChatMediaPreviewMaxWidth, &g_Config.m_ScChatMediaPreviewMaxWidth, &Button, ScLocalize("Media preview width"), 120, 400))
		Chat.RebuildChat();

	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Label, &Block);
	static CButtonContainer HideMediaBindReader, HideMediaBindClear;
	DoLine_KeyReader(Label, HideMediaBindReader, HideMediaBindClear, ScLocalize("Hide media bind"), "toggle_chat_media_hidden");
	Ui()->ClipDisable();
}

static void SetSixClientTabFlag(int32_t &Flags, int Tab, bool Hidden)
{
	if(Hidden)
		Flags |= (1 << Tab);
	else
		Flags &= ~(1 << Tab);
}

static bool IsSixClientTabFlagSet(int32_t Flags, int Tab)
{
	return (Flags & (1 << Tab)) != 0;
}
// 667client: the content of one Cecen Client tab
void CMenus::RenderSettingsSixClientTab(int Tab, CUIRect MainView)
{
	if(Tab == SIXCLIENT_TAB_VISUALS)
		RenderSettingsSixClientVisuals(MainView);
	else if(Tab == SIXCLIENT_TAB_UI)
		RenderSettingsSixClientUi(MainView);
	else if(Tab == SIXCLIENT_TAB_GAMEPLAY)
		RenderSettingsSixClientGameplay(MainView);
	else if(Tab == SIXCLIENT_TAB_OTHERS)
		RenderSettingsSixClientOthers(MainView);
	else if(Tab == SIXCLIENT_TAB_COSMETICS)
		RenderSettingsSixClientCosmetics(MainView);
	else if(Tab == SIXCLIENT_TAB_SENSITIVITY)
		RenderSettingsSixClientSensitivity(MainView);
	else if(Tab == SIXCLIENT_TAB_ASSETS)
		RenderSettingsSixClientAssetsEditor(MainView);
	else if(Tab == SIXCLIENT_TAB_ASSETS_MARKET)
		RenderSettingsSixClientAssetsMarket(MainView);
	else if(Tab == SIXCLIENT_TAB_CONFIGS)
		RenderSettingsSixClientConfigPresets(MainView);
	else if(Tab == SIXCLIENT_TAB_INFO)
		RenderSettingsSixClientInfo(MainView);
	else if(Tab == SIXCLIENT_TAB_INPUTS)
		RenderSettingsSixClientInputs(MainView);
	else if(Tab == SIXCLIENT_TAB_PERFORMANCE)
		RenderSettingsSixClientPerformance(MainView);
	else if(Tab == SIXCLIENT_TAB_BADGES)
		RenderSettingsSixClientBadges(MainView);
	else if(Tab == SIXCLIENT_TAB_USER_CUSTOMIZATION)
		RenderSettingsSixClientUserCustomization(MainView);
	else if(Tab == SIXCLIENT_TAB_TC_VISUAL)
		RenderSettingsTClientSection(0, TCLIENT_PART_VISUAL, MainView);
	else if(Tab == SIXCLIENT_TAB_TC_AUTOMATION)
		RenderSettingsTClientSection(0, TCLIENT_PART_AUTOMATION, MainView);
	else if(Tab == SIXCLIENT_TAB_TC_BINDWHEEL)
		RenderSettingsTClientSection(1, TCLIENT_PART_ALL, MainView);
	else if(Tab == SIXCLIENT_TAB_TC_WARLIST)
		RenderSettingsTClientSection(2, TCLIENT_PART_ALL, MainView);
	else if(Tab == SIXCLIENT_TAB_TC_CHATBINDS)
		RenderSettingsTClientSection(3, TCLIENT_PART_ALL, MainView);
	else if(Tab == SIXCLIENT_TAB_TC_STATUSBAR)
		RenderSettingsTClientSection(4, TCLIENT_PART_ALL, MainView);
}

// 667client: TClient has no settings page anymore, its pages are Cecen Client sections; a saved
// page or a link that still points there lands on the matching section
void CMenus::RedirectTClientSettingsPage()
{
	if(g_Config.m_UiSettingsPage != SETTINGS_TCLIENT)
		return;
	static const int s_aTabs[] = {SIXCLIENT_TAB_TC_VISUAL, SIXCLIENT_TAB_TC_BINDWHEEL, SIXCLIENT_TAB_TC_WARLIST, SIXCLIENT_TAB_TC_CHATBINDS, SIXCLIENT_TAB_TC_STATUSBAR, SIXCLIENT_TAB_INFO};
	const int TClientTab = std::clamp(GetTClientSettingsTab(), 0, (int)std::size(s_aTabs) - 1);
	g_Config.m_UiSettingsPage = SETTINGS_SIXCLIENT;
	SetSixClientSettingsTab(s_aTabs[TClientTab]);
	CloseSixClientFun();
}

void CMenus::RenderSettingsSixClient(CUIRect MainView)
{
	const float TopExtend = m_SettingsSidebarTabs ? 0.0f : 20.0f;
	MainView.y -= TopExtend;
	MainView.h += TopExtend;
	static CButtonContainer s_aPageTabs[NUM_SIXCLIENT_TABS] = {};

	if(!m_SettingsSidebarTabs)
		MainView.HSplitTop(8.0f, nullptr, &MainView);

	auto IsTabHidden = [&](int Tab) {
		return Tab != SIXCLIENT_TAB_INFO && Tab != SIXCLIENT_TAB_UI && IsSixClientTabFlagSet(g_Config.m_ScSixClientSettingsTabs, Tab);
	};

	const char *apTabNames[NUM_SIXCLIENT_TABS] = {
		ScLocalize("Visuals"),
		ScLocalize("Gameplay"),
		ScLocalize("Others"),
		ScLocalize("Cosmetics"),
		ScLocalize("Sensitivity"),
		ScLocalize("Assets Editor"),
		ScLocalize("Configs"),
		ScLocalize("Info"),
		ScLocalize("Assets Market"),
		ScLocalize("UI"),
		ScLocalize("Inputs"),
		ScLocalize("Performance"),
		ScLocalize("Badges"),
		ScLocalize("User Customization"),
		ScLocalize("Visual & HUD"),
		ScLocalize("Anti Latency"),
		ScLocalize("Automation"),
		ScLocalize("Bind Wheel"),
		ScLocalize("Chat Binds"),
		ScLocalize("War List"),
		ScLocalize("Status Bar"),
		ScLocalize("TClient"),
	};
	const int aTabOrder[NUM_SIXCLIENT_TABS] = {
		SIXCLIENT_TAB_VISUALS,
		SIXCLIENT_TAB_UI,
		SIXCLIENT_TAB_COSMETICS,
		SIXCLIENT_TAB_TC_VISUAL,
		SIXCLIENT_TAB_TC_STATUSBAR,
		SIXCLIENT_TAB_GAMEPLAY,
		SIXCLIENT_TAB_INPUTS,
		SIXCLIENT_TAB_SENSITIVITY,
		SIXCLIENT_TAB_TC_BINDWHEEL,
		SIXCLIENT_TAB_TC_CHATBINDS,
		SIXCLIENT_TAB_PERFORMANCE,
		SIXCLIENT_TAB_TC_AUTOMATION,
		SIXCLIENT_TAB_BADGES,
		SIXCLIENT_TAB_USER_CUSTOMIZATION,
		SIXCLIENT_TAB_TC_WARLIST,
		SIXCLIENT_TAB_ASSETS,
		SIXCLIENT_TAB_ASSETS_MARKET,
		SIXCLIENT_TAB_OTHERS,
		SIXCLIENT_TAB_CONFIGS,
		SIXCLIENT_TAB_INFO,
	};

	CButtonContainer *apVisibleButtons[NUM_SIXCLIENT_TABS];
	const char *apVisibleNames[NUM_SIXCLIENT_TABS];
	int aVisibleValues[NUM_SIXCLIENT_TABS];
	int VisibleCount = 0;
	int FirstVisibleTab = -1;
	for(const int Tab : aTabOrder)
	{
		if(IsTabHidden(Tab))
			continue;
		if(FirstVisibleTab == -1)
			FirstVisibleTab = Tab;
		apVisibleButtons[VisibleCount] = &s_aPageTabs[Tab];
		apVisibleNames[VisibleCount] = apTabNames[Tab];
		aVisibleValues[VisibleCount] = Tab;
		++VisibleCount;
	}

	if(FirstVisibleTab == -1)
	{
		s_CurSixClientTab = SIXCLIENT_TAB_INFO;
		FirstVisibleTab = SIXCLIENT_TAB_INFO;
		VisibleCount = 1;
		apVisibleButtons[0] = &s_aPageTabs[SIXCLIENT_TAB_INFO];
		apVisibleNames[0] = apTabNames[SIXCLIENT_TAB_INFO];
		aVisibleValues[0] = SIXCLIENT_TAB_INFO;
	}

	if(s_CurSixClientTab < SIXCLIENT_TAB_VISUALS || s_CurSixClientTab >= NUM_SIXCLIENT_TABS || IsTabHidden(s_CurSixClientTab))
		s_CurSixClientTab = FirstVisibleTab;

	int SelectedVisibleIndex = 0;
	if(m_SettingsSidebarTabs)
	{
		for(int i = 0; i < VisibleCount; ++i)
			if(aVisibleValues[i] == s_CurSixClientTab)
				SelectedVisibleIndex = i;
	}
	else
	{
		// with the TClient pages there are too many tabs for one row, so they wrap to two
		const int NumRows = VisibleCount > 12 ? 2 : 1;
		const int PerRow = (VisibleCount + NumRows - 1) / NumRows;
		CUIRect TabBar, TabButton;
		for(int i = 0; i < VisibleCount; ++i)
		{
			const int Column = i % PerRow;
			const int InRow = std::min(PerRow, VisibleCount - (i / PerRow) * PerRow);
			if(Column == 0)
			{
				if(i > 0)
					MainView.HSplitTop(2.0f, nullptr, &MainView);
				MainView.HSplitTop(24.0f, &TabBar, &MainView);
			}
			TabBar.VSplitLeft(TabBar.w / (float)(InRow - Column), &TabButton, &TabBar);
			const int Corners = InRow == 1 ? IGraphics::CORNER_ALL : (Column == 0 ? IGraphics::CORNER_L : (Column == InRow - 1 ? IGraphics::CORNER_R : IGraphics::CORNER_NONE));
			if(DoButton_MenuTab(apVisibleButtons[i], apVisibleNames[i], s_CurSixClientTab == aVisibleValues[i], &TabButton, Corners, nullptr, nullptr, nullptr, nullptr, 4.0f))
			{
				s_CurSixClientTab = aVisibleValues[i];
				s_ShowSixClientFun = false;
			}
			if(aVisibleValues[i] == s_CurSixClientTab)
				SelectedVisibleIndex = i;
		}
		MainView.HSplitTop(10.0f, nullptr, &MainView);
	}
	if(s_ShowSixClientFun)
	{
		RenderSettingsSixClientFun(MainView);
		return;
	}

	auto RenderTabContent = [&](int Tab, CUIRect Content) { RenderSettingsSixClientTab(Tab, Content); };

	const SCUiAnimations::STabSwitch TabSwitch = SCUiAnimations::AnimateTabSwitch(SelectedVisibleIndex, VisibleCount, Client()->RenderFrameTime(), 0);
	const int FromTab = aVisibleValues[TabSwitch.m_FromIndex];
	const int ToTab = aVisibleValues[TabSwitch.m_ToIndex];
	if(TabSwitch.m_Progress >= 1.0f || FromTab == ToTab)
	{
		RenderTabContent(ToTab, MainView);
		return;
	}

	float FromOffset = 0.0f;
	float ToOffset = 0.0f;
	SCUiAnimations::TabSwitchContentOffsets(TabSwitch.m_Progress, TabSwitch.m_FromIndex, TabSwitch.m_ToIndex, MainView.w, FromOffset, ToOffset);

	CUIRect FromView = MainView;
	CUIRect ToView = MainView;
	FromView.x += FromOffset;
	ToView.x += ToOffset;

	Ui()->ClipEnable(&MainView);
	RenderTabContent(FromTab, FromView);
	RenderTabContent(ToTab, ToView);
	Ui()->ClipDisable();
}

void CMenus::RenderSettingsSixClientVisuals(CUIRect MainView)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;
	if(!m_SettingsSidebarTabs)
	{
		CUIRect HudButtonRow;
		MainView.HSplitTop(24.0f, &HudButtonRow, &MainView);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		static CButtonContainer s_HudEditorButton;
		const bool CanOpen = Client()->State() == IClient::STATE_ONLINE || Client()->State() == IClient::STATE_DEMOPLAYBACK;
		if(DoButton_MenuTab(&s_HudEditorButton, ScLocalize("HUD editor"), 0, &HudButtonRow, IGraphics::CORNER_ALL, nullptr, nullptr, nullptr, nullptr, 4.0f) && CanOpen)
		{
			SetActive(false);
			GameClient()->m_HudEditor.Activate();
		}
		Ui()->DoToolTip(&s_HudEditorButton, &HudButtonRow, CanOpen ? ScLocalize("Open in HUD editor") : ScLocalize("Join a game first"));
		Ui()->Tooltips()->SetFadeTime(&s_HudEditorButton, 0.0f);
	}

	static CScrollRegion s_VisualsScrollRegion;
	CScrollRegionParams VisualsScrollParams;
	VisualsScrollParams.m_ScrollUnit = 60.0f;
	VisualsScrollParams.m_ScrollbarMargin = 5.0f;
	s_VisualsScrollRegion.Begin(&MainView, &VisualsScrollParams);
	MainView.VSplitRight(5.0f, &MainView, nullptr);
	MainView.VSplitLeft(5.0f, nullptr, &MainView);
	const float VisualsScrollContentX = MainView.x;
	const float VisualsScrollContentW = MainView.w;

	CUIRect Content, Label, Button, LeftView, RightView, Column;

	SixClientSettingsColumns::Split(MainView, &LeftView, &RightView, MarginBetweenViews);
	LeftView.VSplitLeft(MarginSmall, nullptr, &LeftView);
	RightView.VSplitRight(MarginSmall, &RightView, nullptr);

	Column = LeftView;
	Column.HSplitTop(10.0f, nullptr, &Column);
	CUIRect RightColumn = RightView;
	RightColumn.HSplitTop(10.0f, nullptr, &RightColumn);
	const float LeftColumnStartY = Column.y;
	const float RightColumnStartY = RightColumn.y;

	static CSixClientColumnSplit s_VisualsColumns;
	s_VisualsColumns.Begin(7, 4, MarginBetweenViews);
	int VisualsBlockIndex = 0;
	const auto NextVisualsColumn = [&]() -> CUIRect & {
		EndSettingsBlock();
		const bool Left = s_VisualsColumns.IsLeft(VisualsBlockIndex++);
		CUIRect &Target = Left ? Column : RightColumn;
		if(Target.y > (Left ? LeftColumnStartY : RightColumnStartY))
			Target.HSplitTop(MarginBetweenViews, nullptr, &Target);
		return Target;
	};
	const auto NextVisualsBlock = [&](float Height) {
		CUIRect &Target = NextVisualsColumn();
		const float Shown = BeginSettingsBlock(&s_VisualsColumns, Height);
		CUIRect Block;
		Target.HSplitTop(Shown, &Block, &Target);
		s_VisualsColumns.Record(VisualsBlockIndex - 1, Shown);
		return Block;
	};

	const float VisualsQoLBlockHeight =
		LineSize + MarginSmall +
		4.0f * LineSize +
		3.0f * LineSize;
	CUIRect VisualsQoLBlock = NextVisualsBlock(VisualsQoLBlockHeight);

	CUIRect VisualsQoLBlockBg = VisualsQoLBlock;
	VisualsQoLBlockBg.w += BlockPadding;
	VisualsQoLBlockBg.h += BlockPadding;
	VisualsQoLBlockBg.x -= BlockPadding * 0.5f;
	VisualsQoLBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&VisualsQoLBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScServerMapPreview, &VisualsQoLBlockBg);

	VisualsQoLBlock.HSplitTop(LineSize, &Label, &VisualsQoLBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Visuals QoL"), HeadlineFontSize);
	VisualsQoLBlock.HSplitTop(MarginSmall, nullptr, &VisualsQoLBlock);

	{
		CUIRect MapPreviewRow;
		VisualsQoLBlock.HSplitTop(LineSize, &MapPreviewRow, &VisualsQoLBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScServerMapPreview, ScLocalize("Map preview in server list"), &g_Config.m_ScServerMapPreview, &MapPreviewRow, LineSize);
	}

	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScShowCorrectCheckpoint, ScLocalize("Show current checkpoint in hud"), &g_Config.m_ScShowCorrectCheckpoint, &VisualsQoLBlock, LineSize);
	{
		CUIRect SpectatorNamesRow;
		VisualsQoLBlock.HSplitTop(LineSize, &SpectatorNamesRow, &VisualsQoLBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScShowSpectatorNames, ScLocalize("Show spectator nicknames"), &g_Config.m_ScShowSpectatorNames, &SpectatorNamesRow, LineSize);
	}
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScShowVotePercentage, ScLocalize("Show vote percentage"), &g_Config.m_ScShowVotePercentage, &VisualsQoLBlock, LineSize);
	VisualsQoLBlock.HSplitTop(LineSize, &Button, &VisualsQoLBlock);
	Ui()->DoScrollbarOption(&g_Config.m_ScWheelScale, &g_Config.m_ScWheelScale, &Button, ScLocalize("Bind/Emote wheel scale"), 50, 100, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");
	VisualsQoLBlock.HSplitTop(LineSize, &Button, &VisualsQoLBlock);
	Ui()->DoScrollbarOption(&g_Config.m_ScScoreboardScale, &g_Config.m_ScScoreboardScale, &Button, ScLocalize("Scoreboard scale"), 50, 100, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");
	VisualsQoLBlock.HSplitTop(LineSize, &Button, &VisualsQoLBlock);
	Ui()->DoScrollbarOption(&g_Config.m_UiScale, &g_Config.m_UiScale, &Button, ScLocalize("UI scale"), 50, 110, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");

	const bool CornerIndicatorEnabled = g_Config.m_ScCornerIndicator != 0;
	const bool CornerIndicatorBlocked = GameClient()->m_AspectRatio.IsBlockedByFng();
	const bool CornerIndicatorShowSizes = CornerIndicatorEnabled && g_Config.m_ScCornerIndicatorProximity == 0;
	const bool CornerIndicatorShowCustomColors = CornerIndicatorEnabled && g_Config.m_ScCornerIndicatorCustomColors != 0;
	const float CornerIndicatorColorPickerLineSize = 22.0f;
	const float CornerIndicatorColorPickerSpacing = 3.5f;
	const float CornerIndicatorExpandedTargetHeight =
		7.0f * (MarginSmall + LineSize) +
		(CornerIndicatorShowSizes ? 3.0f * (MarginSmall + LineSize) : 0.0f) +
		(CornerIndicatorShowCustomColors ? 3.0f * (CornerIndicatorColorPickerSpacing + CornerIndicatorColorPickerLineSize) : 0.0f);
	const float CornerIndicatorExpandedHeight = SC_MODULE_REVEAL(CornerIndicatorEnabled, CornerIndicatorExpandedTargetHeight, Client()->RenderFrameTime());
	const float CornerIndicatorBlockedHintHeight = CornerIndicatorBlocked ? (MarginSmall + LineSize) : 0.0f;
	const float CornerIndicatorBlockHeight = LineSize + MarginSmall + LineSize + CornerIndicatorExpandedHeight + CornerIndicatorBlockedHintHeight;
	CUIRect CornerIndicatorBlock = NextVisualsBlock(CornerIndicatorBlockHeight);

	CUIRect CornerIndicatorBlockBg = CornerIndicatorBlock;
	CornerIndicatorBlockBg.w += BlockPadding;
	CornerIndicatorBlockBg.h += BlockPadding;
	CornerIndicatorBlockBg.x -= BlockPadding * 0.5f;
	CornerIndicatorBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&CornerIndicatorBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScCornerIndicator, &CornerIndicatorBlockBg);

	CUIRect CornerIndicatorView = CornerIndicatorBlock;
	CornerIndicatorView.HSplitTop(LineSize, &Label, &CornerIndicatorView);
	CUIRect CornerIndicatorTitleLabel, CornerIndicatorResetButton;
	Label.VSplitRight(LineSize + 8.0f, &CornerIndicatorTitleLabel, &CornerIndicatorResetButton);
	static CButtonContainer s_CornerIndicatorResetButton;
	const bool CornerIndicatorResetClicked = Ui()->DoButton_FontIcon(&s_CornerIndicatorResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &CornerIndicatorResetButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_CornerIndicatorResetButton, &CornerIndicatorResetButton, ScLocalize("Reset to defaults"));
	if(CornerIndicatorResetClicked)
	{
		g_Config.m_ScCornerIndicatorOnlyInTeam = DefaultConfig::ScCornerIndicatorOnlyInTeam;
		g_Config.m_ScCornerIndicatorShowAlive = DefaultConfig::ScCornerIndicatorShowAlive;
		g_Config.m_ScCornerIndicatorShowFrozen = DefaultConfig::ScCornerIndicatorShowFrozen;
		g_Config.m_ScCornerIndicatorIndicateLastTeammate = DefaultConfig::ScCornerIndicatorIndicateLastTeammate;
		g_Config.m_ScCornerIndicatorProximity = DefaultConfig::ScCornerIndicatorProximity;
		g_Config.m_ScCornerIndicatorProximityRange = DefaultConfig::ScCornerIndicatorProximityRange;
		g_Config.m_ScCornerIndicatorProximityMinSize = DefaultConfig::ScCornerIndicatorProximityMinSize;
		g_Config.m_ScCornerIndicatorNinjaFrozen = DefaultConfig::ScCornerIndicatorNinjaFrozen;
		g_Config.m_ScCornerIndicatorSizeAlive = DefaultConfig::ScCornerIndicatorSizeAlive;
		g_Config.m_ScCornerIndicatorSizeFrozen = DefaultConfig::ScCornerIndicatorSizeFrozen;
		g_Config.m_ScCornerIndicatorLastTeammateSize = DefaultConfig::ScCornerIndicatorLastTeammateSize;
		g_Config.m_ScCornerIndicatorCustomColors = DefaultConfig::ScCornerIndicatorCustomColors;
		g_Config.m_ScCornerIndicatorColorAlive = DefaultConfig::ScCornerIndicatorColorAlive;
		g_Config.m_ScCornerIndicatorColorFrozen = DefaultConfig::ScCornerIndicatorColorFrozen;
		g_Config.m_ScCornerIndicatorLastTeammateColor = DefaultConfig::ScCornerIndicatorLastTeammateColor;
	}
	DoSettingsBlockTitle(&CornerIndicatorTitleLabel, ScLocalize("Corner indicator"), HeadlineFontSize);
	CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);

	CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicator, ScLocalize("Enable corner indicator"), &g_Config.m_ScCornerIndicator, &Content, LineSize);

	if(CornerIndicatorExpandedHeight > 0.5f)
	{
		CUIRect Visible = CornerIndicatorView;
		Visible.h = CornerIndicatorExpandedHeight;
		Ui()->ClipEnable(&Visible);

		CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
		CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicatorOnlyInTeam, ScLocalize("Only in team"), &g_Config.m_ScCornerIndicatorOnlyInTeam, &Content, LineSize);

		CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
		CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicatorShowAlive, ScLocalize("Show alive teammates"), &g_Config.m_ScCornerIndicatorShowAlive, &Content, LineSize);

		CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
		CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicatorShowFrozen, ScLocalize("Show frozen teammates"), &g_Config.m_ScCornerIndicatorShowFrozen, &Content, LineSize);

		CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
		CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicatorIndicateLastTeammate, ScLocalize("Indicate last teammate"), &g_Config.m_ScCornerIndicatorIndicateLastTeammate, &Content, LineSize);

		CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
		CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicatorProximity, ScLocalize("Scale by distance"), &g_Config.m_ScCornerIndicatorProximity, &Content, LineSize);

		CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
		CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicatorNinjaFrozen, ScLocalize("Ninja skin when frozen"), &g_Config.m_ScCornerIndicatorNinjaFrozen, &Content, LineSize);

		if(CornerIndicatorShowSizes)
		{
			CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
			CornerIndicatorView.HSplitTop(LineSize, &Button, &CornerIndicatorView);
			Ui()->DoScrollbarOption(&g_Config.m_ScCornerIndicatorSizeAlive, &g_Config.m_ScCornerIndicatorSizeAlive, &Button, ScLocalize("Alive size"), 12, 128);

			CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
			CornerIndicatorView.HSplitTop(LineSize, &Button, &CornerIndicatorView);
			Ui()->DoScrollbarOption(&g_Config.m_ScCornerIndicatorSizeFrozen, &g_Config.m_ScCornerIndicatorSizeFrozen, &Button, ScLocalize("Frozen size"), 12, 128);

			CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
			CornerIndicatorView.HSplitTop(LineSize, &Button, &CornerIndicatorView);
			Ui()->DoScrollbarOption(&g_Config.m_ScCornerIndicatorLastTeammateSize, &g_Config.m_ScCornerIndicatorLastTeammateSize, &Button, ScLocalize("Last teammate size"), 12, 128);
		}

		CornerIndicatorView.HSplitTop(MarginSmall, nullptr, &CornerIndicatorView);
		CornerIndicatorView.HSplitTop(LineSize, &Content, &CornerIndicatorView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCornerIndicatorCustomColors, ScLocalize("Use custom colors"), &g_Config.m_ScCornerIndicatorCustomColors, &Content, LineSize);

		if(CornerIndicatorShowCustomColors)
		{
			static CButtonContainer s_CornerIndicatorColorAliveButton;
			static CButtonContainer s_CornerIndicatorColorFrozenButton;
			static CButtonContainer s_CornerIndicatorLastTeammateColorButton;
			DoLine_ColorPicker(&s_CornerIndicatorColorAliveButton, CornerIndicatorColorPickerLineSize, 13.0f, CornerIndicatorColorPickerSpacing, &CornerIndicatorView, ScLocalize("Alive color"), &g_Config.m_ScCornerIndicatorColorAlive, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScCornerIndicatorColorAlive, true)), false, nullptr, true);
			DoLine_ColorPicker(&s_CornerIndicatorColorFrozenButton, CornerIndicatorColorPickerLineSize, 13.0f, CornerIndicatorColorPickerSpacing, &CornerIndicatorView, ScLocalize("Frozen color"), &g_Config.m_ScCornerIndicatorColorFrozen, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScCornerIndicatorColorFrozen, true)), false, nullptr, true);
			DoLine_ColorPicker(&s_CornerIndicatorLastTeammateColorButton, CornerIndicatorColorPickerLineSize, 13.0f, CornerIndicatorColorPickerSpacing, &CornerIndicatorView, ScLocalize("Last teammate color"), &g_Config.m_ScCornerIndicatorLastTeammateColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScCornerIndicatorLastTeammateColor, true)), false, nullptr, true);
		}

		Ui()->ClipDisable();
	}

	if(CornerIndicatorBlocked)
	{
		CUIRect HintArea, HintRow;
		CUIRect BlockForHint = CornerIndicatorBlock;
		BlockForHint.HSplitBottom(CornerIndicatorBlockedHintHeight, nullptr, &HintArea);
		HintArea.HSplitTop(MarginSmall, nullptr, &HintRow);
		HintRow.h = LineSize;
		TextRender()->TextColor(1.0f, 0.4f, 0.4f, 1.0f);
		Ui()->DoLabel(&HintRow, ScLocalize("Looks like you're on a server where this feature is forbidden"), 14.0f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	{
		const bool TsEnabled = g_Config.m_ScTeamScoreboard != 0;
		const float TsExpandedTarget = 3.0f * (MarginSmall + LineSize);
		const float TsExpanded = SC_MODULE_REVEAL(TsEnabled, TsExpandedTarget, Client()->RenderFrameTime());
		const float TsBlockHeight = LineSize + MarginSmall + LineSize + TsExpanded;
		CUIRect TsBlock = NextVisualsBlock(TsBlockHeight);

		CUIRect TsBlockBg = TsBlock;
		TsBlockBg.w += BlockPadding;
		TsBlockBg.h += BlockPadding;
		TsBlockBg.x -= BlockPadding * 0.5f;
		TsBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&TsBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScTeamScoreboard, &TsBlockBg);

		CUIRect TsView = TsBlock;
		CUIRect TsLabel, TsContent, TsButton;
		TsView.HSplitTop(LineSize, &TsLabel, &TsView);
		DoSettingsBlockTitle(&TsLabel, ScLocalize("Team scoreboard"), HeadlineFontSize);
		TsView.HSplitTop(MarginSmall, nullptr, &TsView);
		TsView.HSplitTop(LineSize, &TsContent, &TsView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScTeamScoreboard, ScLocalize("Enable team scoreboard"), &g_Config.m_ScTeamScoreboard, &TsContent, LineSize);

		if(TsExpanded > 0.5f)
		{
			CUIRect TsVisible = TsView;
			TsVisible.h = TsExpanded;
			Ui()->ClipEnable(&TsVisible);

			TsView.HSplitTop(MarginSmall, nullptr, &TsView);
			TsView.HSplitTop(LineSize, &TsContent, &TsView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScTeamScoreboardOnlyInTeam, ScLocalize("Only in team"), &g_Config.m_ScTeamScoreboardOnlyInTeam, &TsContent, LineSize);

			TsView.HSplitTop(MarginSmall, nullptr, &TsView);
			TsView.HSplitTop(LineSize, &TsButton, &TsView);
			Ui()->DoScrollbarOption(&g_Config.m_ScTeamScoreboardSize, &g_Config.m_ScTeamScoreboardSize, &TsButton, ScLocalize("Scoreboard size"), 50, 300, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");

			TsView.HSplitTop(MarginSmall, nullptr, &TsView);
			TsView.HSplitTop(LineSize, &TsButton, &TsView);
			Ui()->DoScrollbarOption(&g_Config.m_ScTeamScoreboardY, &g_Config.m_ScTeamScoreboardY, &TsButton, ScLocalize("Vertical offset"), 0, 280);

			Ui()->ClipDisable();
		}
	}

	{
		CUIRect &Target = NextVisualsColumn();
		const float StartY = Target.y;
		RenderSettingsSixClientChatBlock(Target);
		s_VisualsColumns.Record(VisualsBlockIndex - 1, Target.y - StartY);
	}

	{
		CUIRect &Target = NextVisualsColumn();
		const float StartY = Target.y;
		RenderSettingsSixClientChatMediaBlock(Target);
		s_VisualsColumns.Record(VisualsBlockIndex - 1, Target.y - StartY);
	}

	const bool ChatBubblesExpanded = g_Config.m_ScChatBubbles != 0;
	const bool ChatBubblesShowCustomColors = ChatBubblesExpanded && g_Config.m_ScChatBubbleCustomColors != 0;
	const float ChatBubbleColorPickerLineSize = 22.0f;
	const float ChatBubbleColorPickerSpacing = 3.5f;
	const float ChatBubblesExpandedTargetHeight =
		9.0f * (MarginSmall + LineSize) +
		(ChatBubblesShowCustomColors ? 3.0f * (ChatBubbleColorPickerSpacing + ChatBubbleColorPickerLineSize) : 0.0f);
	const float ChatBubblesExpandedHeight = SC_MODULE_REVEAL(ChatBubblesExpanded, ChatBubblesExpandedTargetHeight, Client()->RenderFrameTime());
	const float ChatBubblesBlockHeight = LineSize + MarginSmall + LineSize + ChatBubblesExpandedHeight;

	CUIRect ChatBubblesBlock = NextVisualsBlock(ChatBubblesBlockHeight);

	CUIRect ChatBubblesBlockBg = ChatBubblesBlock;
	ChatBubblesBlockBg.w += BlockPadding;
	ChatBubblesBlockBg.h += BlockPadding;
	ChatBubblesBlockBg.x -= BlockPadding * 0.5f;
	ChatBubblesBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&ChatBubblesBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScChatBubbles, &ChatBubblesBlockBg);

	MainView = ChatBubblesBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	CUIRect ChatBubblesTitleLabel, ChatBubblesResetButton;
	Label.VSplitRight(LineSize + 8.0f, &ChatBubblesTitleLabel, &ChatBubblesResetButton);
	static CButtonContainer s_ChatBubblesResetButton;
	const bool ChatBubblesResetClicked = Ui()->DoButton_FontIcon(&s_ChatBubblesResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &ChatBubblesResetButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_ChatBubblesResetButton, &ChatBubblesResetButton, ScLocalize("Reset to defaults"));
	if(ChatBubblesResetClicked)
	{
		g_Config.m_ScChatBubblesSelf = DefaultConfig::ScChatBubblesSelf;
		g_Config.m_ScChatBubblesDemo = DefaultConfig::ScChatBubblesDemo;
		g_Config.m_ScChatBubbleSize = DefaultConfig::ScChatBubbleSize;
		g_Config.m_ScChatBubbleShowTime = DefaultConfig::ScChatBubbleShowTime;
		g_Config.m_ScChatBubbleFadeOut = DefaultConfig::ScChatBubbleFadeOut;
		g_Config.m_ScChatBubbleFadeIn = DefaultConfig::ScChatBubbleFadeIn;
		g_Config.m_ScChatBubbleAnimation = DefaultConfig::ScChatBubbleAnimation;
		g_Config.m_ScChatBubbleCustomColors = DefaultConfig::ScChatBubbleCustomColors;
		g_Config.m_ScChatBubbleBgColor = DefaultConfig::ScChatBubbleBgColor;
		g_Config.m_ScChatBubbleTextColor = DefaultConfig::ScChatBubbleTextColor;
		g_Config.m_ScChatBubbleOutlineColor = DefaultConfig::ScChatBubbleOutlineColor;
		g_Config.m_ScChatBubbleRounding = DefaultConfig::ScChatBubbleRounding;
	}
	ChatBubblesTitleLabel.VSplitRight(MarginSmall, &ChatBubblesTitleLabel, nullptr);
	DoSettingsBlockTitle(&ChatBubblesTitleLabel, ScLocalize("Chat Bubbles"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	MainView.HSplitTop(LineSize, &Content, &MainView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatBubbles, ScLocalize("Show chat bubbles above players"), &g_Config.m_ScChatBubbles, &Content, LineSize);

	if(ChatBubblesExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = ChatBubblesExpandedHeight;
		Ui()->ClipEnable(&Visible);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatBubblesSelf, ScLocalize("Show chat bubbles above you"), &g_Config.m_ScChatBubblesSelf, &Content, LineSize);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatBubblesDemo, ScLocalize("Show chat bubbles in demo"), &g_Config.m_ScChatBubblesDemo, &Content, LineSize);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScChatBubbleSize, &g_Config.m_ScChatBubbleSize, &Button, ScLocalize("Chat bubble size"), 20, 30);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScChatBubbleShowTime, &g_Config.m_ScChatBubbleShowTime, &Button, ScLocalize("Show for"), 100, 1000);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScChatBubbleFadeIn, &g_Config.m_ScChatBubbleFadeIn, &Button, ScLocalize("Fade in"), 15, 100);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScChatBubbleFadeOut, &g_Config.m_ScChatBubbleFadeOut, &Button, ScLocalize("Fade out"), 15, 100);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatBubbleAnimation, ScLocalize("Stack animation"), &g_Config.m_ScChatBubbleAnimation, &Content, LineSize);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScChatBubbleRounding, &g_Config.m_ScChatBubbleRounding, &Button, ScLocalize("Corner rounding"), 0, 30);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatBubbleCustomColors, ScLocalize("Custom colors"), &g_Config.m_ScChatBubbleCustomColors, &Content, LineSize);

		if(ChatBubblesShowCustomColors)
		{
			static CButtonContainer s_ChatBubbleBgColorButton;
			DoLine_ColorPicker(&s_ChatBubbleBgColorButton, ChatBubbleColorPickerLineSize, 13.0f, ChatBubbleColorPickerSpacing, &MainView, ScLocalize("Background"), &g_Config.m_ScChatBubbleBgColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatBubbleBgColor, true)), false, nullptr, true);

			static CButtonContainer s_ChatBubbleTextColorButton;
			DoLine_ColorPicker(&s_ChatBubbleTextColorButton, ChatBubbleColorPickerLineSize, 13.0f, ChatBubbleColorPickerSpacing, &MainView, ScLocalize("Text"), &g_Config.m_ScChatBubbleTextColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatBubbleTextColor, true)), false, nullptr, true);

			static CButtonContainer s_ChatBubbleOutlineColorButton;
			DoLine_ColorPicker(&s_ChatBubbleOutlineColorButton, ChatBubbleColorPickerLineSize, 13.0f, ChatBubbleColorPickerSpacing, &MainView, ScLocalize("Outline"), &g_Config.m_ScChatBubbleOutlineColor, color_cast<ColorRGBA>(ColorHSLA(DefaultConfig::ScChatBubbleOutlineColor, true)), false, nullptr, true);
		}

		Ui()->ClipDisable();
	}

	const bool AspectBlocked = GameClient()->m_AspectRatio.IsBlockedByFng();
	const int AspectMode = g_Config.m_ScCustomAspectRatioMode >= 0 ? g_Config.m_ScCustomAspectRatioMode : (g_Config.m_ScCustomAspectRatio > 0 ? 1 : 0);
	const bool AspectCustomMode = AspectMode == 2;
	const float AspectHeaderHeight = LineSize + MarginSmall + LineSize + MarginSmall + LineSize;
	const float AspectExpandedHeight = AspectCustomMode ? (MarginSmall + LineSize + MarginSmall + LineSize) : 0.0f;
	const float AspectBlockedHintHeight = AspectBlocked ? (MarginSmall + LineSize) : 0.0f;
	const float AspectBlockHeight = AspectHeaderHeight + AspectExpandedHeight + AspectBlockedHintHeight;

	CUIRect AspectBlock = NextVisualsBlock(AspectBlockHeight);

	CUIRect AspectBlockBg = AspectBlock;
	AspectBlockBg.w += BlockPadding;
	AspectBlockBg.h += BlockPadding;
	AspectBlockBg.x -= BlockPadding * 0.5f;
	AspectBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&AspectBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScCustomAspectRatioMode, &AspectBlockBg);

	MainView = AspectBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	DoSettingsBlockTitle(&Label, ScLocalize("Aspect Ratio"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	const auto SplitRowLabelControl = [&](CUIRect &InRow, CUIRect &OutLabel, CUIRect &OutControl) {
		const float LabelWidth = std::clamp(InRow.w * 0.40f, 90.0f, 170.0f);
		InRow.VSplitLeft(LabelWidth, &OutLabel, &OutControl);
	};

	const char *apAspectPresetNames[] = {
		ScLocalize("Off (default)"),
		"5:4",
		"4:3",
		"3:2",
		ScLocalize("Custom"),
	};
	static const int s_aAspectPresetValues[] = {0, 125, 133, 150};
	static CUi::SDropDownState s_AspectPresetState;
	static CScrollRegion s_AspectPresetScrollRegion;
	s_AspectPresetState.m_SelectionPopupContext.m_pScrollRegion = &s_AspectPresetScrollRegion;

	auto GetAspectPresetIndex = [&]() -> int {
		const int CustomPresetIndex = (int)std::size(apAspectPresetNames) - 1;
		if(AspectMode <= 0 || g_Config.m_ScCustomAspectRatio == 0)
			return 0;
		if(AspectMode == 2)
			return CustomPresetIndex;

		int BestIndex = 1;
		int BestDiff = absolute(g_Config.m_ScCustomAspectRatio - s_aAspectPresetValues[BestIndex]);
		for(size_t i = 1; i < std::size(s_aAspectPresetValues); ++i)
		{
			const int CurDiff = absolute(g_Config.m_ScCustomAspectRatio - s_aAspectPresetValues[i]);
			if(CurDiff < BestDiff)
			{
				BestDiff = CurDiff;
				BestIndex = (int)i;
			}
		}
		return BestIndex;
	};

	const int CurrentPreset = GetAspectPresetIndex();
	CUIRect PresetLabel, PresetDropDown;
	MainView.HSplitTop(LineSize, &Button, &MainView);
	SplitRowLabelControl(Button, PresetLabel, PresetDropDown);
	Ui()->DoLabel(&PresetLabel, ScLocalize("Preset"), 14.0f, TEXTALIGN_ML);
	const int NewPreset = Ui()->DoDropDown(&PresetDropDown, CurrentPreset, apAspectPresetNames, (int)std::size(apAspectPresetNames), s_AspectPresetState);
	const int CustomPresetIndex = (int)std::size(apAspectPresetNames) - 1;
	if(NewPreset != CurrentPreset)
	{
		if(NewPreset == 0)
		{
			g_Config.m_ScCustomAspectRatioMode = 0;
			g_Config.m_ScCustomAspectRatio = 0;
		}
		else if(NewPreset == CustomPresetIndex)
		{
			g_Config.m_ScCustomAspectRatioMode = 2;
			if(g_Config.m_ScCustomAspectRatio < 100)
				g_Config.m_ScCustomAspectRatio = 178;
			if(g_Config.m_ScCustomAspectRatioNum <= 0 || g_Config.m_ScCustomAspectRatioDen <= 0)
			{
				g_Config.m_ScCustomAspectRatioNum = 16;
				g_Config.m_ScCustomAspectRatioDen = 9;
				g_Config.m_ScCustomAspectRatio = 178;
			}
		}
		else
		{
			g_Config.m_ScCustomAspectRatioMode = 1;
			g_Config.m_ScCustomAspectRatio = s_aAspectPresetValues[NewPreset];
		}
		GameClient()->m_TClient.SetForcedAspect();
	}

	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	CUIRect ApplyLabel, ApplyDropDown;
	MainView.HSplitTop(LineSize, &Button, &MainView);
	SplitRowLabelControl(Button, ApplyLabel, ApplyDropDown);
	Ui()->DoLabel(&ApplyLabel, ScLocalize("Apply"), 14.0f, TEXTALIGN_ML);
	const char *apAspectApplyNames[3] = {
		ScLocalize("Game only"),
		ScLocalize("Full"),
		ScLocalize("Game no HUD"),
	};
	static CUi::SDropDownState s_AspectApplyState;
	static CScrollRegion s_AspectApplyScrollRegion;
	s_AspectApplyState.m_SelectionPopupContext.m_pScrollRegion = &s_AspectApplyScrollRegion;
	const int CurrentApplyMode = g_Config.m_ScCustomAspectRatioApplyMode;
	const int NewApplyMode = Ui()->DoDropDown(&ApplyDropDown, CurrentApplyMode, apAspectApplyNames, (int)std::size(apAspectApplyNames), s_AspectApplyState);
	if(NewApplyMode != CurrentApplyMode)
	{
		g_Config.m_ScCustomAspectRatioApplyMode = NewApplyMode;
		GameClient()->m_TClient.SetForcedAspect();
	}

	const int EffectiveAspectMode = g_Config.m_ScCustomAspectRatioMode >= 0 ? g_Config.m_ScCustomAspectRatioMode : (g_Config.m_ScCustomAspectRatio > 0 ? 1 : 0);
	static CLineInputNumber s_CustomAspectNumeratorInput;
	static CLineInputNumber s_CustomAspectDenominatorInput;
	static bool s_CustomAspectInitialized = false;
	static int s_LastSyncedNum = -1;
	static int s_LastSyncedDen = -1;
	if(EffectiveAspectMode == 2)
	{
		const int CfgNum = g_Config.m_ScCustomAspectRatioNum > 0 ? g_Config.m_ScCustomAspectRatioNum : 16;
		const int CfgDen = g_Config.m_ScCustomAspectRatioDen > 0 ? g_Config.m_ScCustomAspectRatioDen : 9;
		if(!s_CustomAspectNumeratorInput.IsActive() && !s_CustomAspectDenominatorInput.IsActive() &&
			(!s_CustomAspectInitialized || s_LastSyncedNum != CfgNum || s_LastSyncedDen != CfgDen))
		{
			s_CustomAspectNumeratorInput.SetInteger(CfgNum);
			s_CustomAspectDenominatorInput.SetInteger(CfgDen);
			s_LastSyncedNum = CfgNum;
			s_LastSyncedDen = CfgDen;
			s_CustomAspectInitialized = true;
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		CUIRect RatioLabel, RatioControls;
		MainView.HSplitTop(LineSize, &Button, &MainView);
		SplitRowLabelControl(Button, RatioLabel, RatioControls);
		Ui()->DoLabel(&RatioLabel, ScLocalize("Custom size"), 14.0f, TEXTALIGN_ML);

		CUIRect NumeratorRect, SeparatorRect, DenominatorRect;
		const float Gap = std::min(6.0f, RatioControls.w * 0.08f);
		const float SeparatorWidth = std::min(12.0f, RatioControls.w * 0.18f);
		const float FieldWidth = std::max(1.0f, (RatioControls.w - SeparatorWidth - 2.0f * Gap) / 2.0f);
		RatioControls.VSplitLeft(FieldWidth, &NumeratorRect, &RatioControls);
		RatioControls.VSplitLeft(Gap, nullptr, &RatioControls);
		RatioControls.VSplitLeft(SeparatorWidth, &SeparatorRect, &RatioControls);
		RatioControls.VSplitLeft(Gap, nullptr, &RatioControls);
		RatioControls.VSplitLeft(FieldWidth, &DenominatorRect, nullptr);

		Ui()->DoEditBox(&s_CustomAspectNumeratorInput, &NumeratorRect, 14.0f);
		Ui()->DoLabel(&SeparatorRect, ":", 14.0f, TEXTALIGN_MC);
		Ui()->DoEditBox(&s_CustomAspectDenominatorInput, &DenominatorRect, 14.0f);

		const int InputNum = std::max(1, s_CustomAspectNumeratorInput.GetInteger());
		const int InputDen = std::max(1, s_CustomAspectDenominatorInput.GetInteger());
		const bool HasPendingCustomChange = InputNum != g_Config.m_ScCustomAspectRatioNum || InputDen != g_Config.m_ScCustomAspectRatioDen;

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		CUIRect ButtonSpace, ApplyButton;
		MainView.HSplitTop(LineSize, &Button, &MainView);
		SplitRowLabelControl(Button, ButtonSpace, ApplyButton);
		(void)ButtonSpace;
		static CButtonContainer s_AspectApplyButton;
		if(DoButton_Menu(&s_AspectApplyButton, ScLocalize("Apply"), HasPendingCustomChange ? 0 : -1, &ApplyButton) && HasPendingCustomChange)
		{
			g_Config.m_ScCustomAspectRatioNum = InputNum;
			g_Config.m_ScCustomAspectRatioDen = InputDen;
			g_Config.m_ScCustomAspectRatio = std::clamp((int)std::lround((double)InputNum * 100.0 / (double)InputDen), 100, 1000);
			s_LastSyncedNum = InputNum;
			s_LastSyncedDen = InputDen;
			GameClient()->m_TClient.SetForcedAspect();
		}
	}
	else
	{
		s_CustomAspectInitialized = false;
		s_LastSyncedNum = -1;
		s_LastSyncedDen = -1;
	}

	if(AspectBlocked)
	{
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Label, &MainView);
		TextRender()->TextColor(1.0f, 0.4f, 0.4f, 1.0f);
		Ui()->DoLabel(&Label, ScLocalize("Looks like you're on a server where this feature is forbidden"), 14.0f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	const float LeftColumnEndY = Column.y;
	const float RightColumnEndY = RightColumn.y;
	CUIRect VisualsScrollContentRect;
	VisualsScrollContentRect.x = VisualsScrollContentX;
	VisualsScrollContentRect.y = std::max(LeftColumnEndY, RightColumnEndY) + MarginSmall * 2.0f;
	VisualsScrollContentRect.w = VisualsScrollContentW;
	VisualsScrollContentRect.h = 0.0f;
	s_VisualsScrollRegion.AddRect(VisualsScrollContentRect);
	EndSettingsBlock();
	s_VisualsScrollRegion.End();
}

// 667client: previews of the menu layouts, drawn like the real menus at the size of a card: the game with
// the own tee behind them, glass panels, labels and icons
enum
{
	UI_PREVIEW_ESC_CLASSIC = 0,
	UI_PREVIEW_ESC_PANEL,
	UI_PREVIEW_ESC_DOCK,
	UI_PREVIEW_ESC_SIDE,
	UI_PREVIEW_SETTINGS_CLASSIC,
	UI_PREVIEW_SETTINGS_WINDOW,
	UI_PREVIEW_SETTINGS_SIDEBAR,
	UI_PREVIEW_SETTINGS_TABS,
	UI_PREVIEW_SETTINGS_RAIL,
	UI_PREVIEW_BLOCKS_SIDE,
	UI_PREVIEW_BLOCKS_LAYERED,
	UI_PREVIEW_SURFACE_FIRST,
	UI_PREVIEW_THEME_FIRST = UI_PREVIEW_SURFACE_FIRST + SixClientUiTheme::UI_SURFACE_NUM,
};

// a small piece of a map: sky, hills, grass tiles and the own tee standing on them
void CMenus::RenderUiPreviewScene(const CUIRect &Area, float TeeX, float DimAlpha)
{
	const float Rounding = 6.0f;
	const auto R = [&](float X, float Y, float W, float H) {
		return CUIRect{Area.x + X * Area.w, Area.y + Y * Area.h, W * Area.w, H * Area.h};
	};
	Ui()->ClipEnable(&Area);

	const ColorRGBA SkyTop(0.27f, 0.43f, 0.66f, 1.0f);
	const ColorRGBA SkyBottom(0.6f, 0.74f, 0.88f, 1.0f);
	Area.Draw4(SkyTop, SkyTop, SkyBottom, SkyBottom, IGraphics::CORNER_ALL, Rounding);

	// sized by the height, so a wide strip repeats the scene instead of stretching it
	const float H = Area.h;
	const float Right = Area.x + Area.w;
	const auto Cloud = [&](float X, float Y, float W) {
		const ColorRGBA Color(1.0f, 1.0f, 1.0f, 0.38f);
		const CUIRect Base = {X, Area.y + Y * H, W * H, 0.055f * H};
		Base.Draw(Color, IGraphics::CORNER_ALL, Base.h * 0.5f);
		const CUIRect Puff = {Base.x + Base.w * 0.22f, Base.y - Base.h * 0.55f, Base.w * 0.42f, Base.h * 1.2f};
		Puff.Draw(Color, IGraphics::CORNER_ALL, Puff.h * 0.5f);
	};
	const float CloudPeriod = 2.3f * H;
	for(float X = Area.x + 0.15f * H; X < Right; X += CloudPeriod)
	{
		Cloud(X, 0.15f, 0.42f);
		Cloud(X + 1.25f * H, 0.25f, 0.32f);
	}

	// hills in the distance, bluer the farther they are
	const ColorRGBA FarHill(0.42f, 0.56f, 0.72f, 1.0f);
	const ColorRGBA NearHill(0.33f, 0.47f, 0.6f, 1.0f);
	const auto Hill = [&](float X, float Y, float W, ColorRGBA Color) {
		const CUIRect Rect = {X, Area.y + Y * H, W * H, (0.82f - Y) * H};
		Rect.Draw(Color, IGraphics::CORNER_T, std::min(Rect.h, Rect.w * 0.5f));
	};
	const float HillPeriod = 2.0f * H;
	for(float X = Area.x - 0.2f * H; X < Right; X += HillPeriod)
		Hill(X + 0.9f * H, 0.5f, 1.15f, FarHill);
	for(float X = Area.x - 0.2f * H; X < Right; X += HillPeriod)
	{
		Hill(X, 0.58f, 0.95f, NearHill);
		Hill(X + 1.45f * H, 0.63f, 0.75f, NearHill);
	}

	// solid tiles in the black of the entities view, with their tile edges showing
	const ColorRGBA SolidTop(0.09f, 0.09f, 0.1f, 1.0f);
	const ColorRGBA SolidBottom(0.03f, 0.03f, 0.035f, 1.0f);
	const ColorRGBA Seam(1.0f, 1.0f, 1.0f, 0.07f);
	const ColorRGBA Edge(1.0f, 1.0f, 1.0f, 0.16f);
	const float Tile = Area.h * 0.09f;
	const float Line = std::max(0.5f, Area.h * 0.005f);
	const auto Tiles = [&](const CUIRect &Rect, int Corners, float TileRounding) {
		Rect.Draw4(SolidTop, SolidTop, SolidBottom, SolidBottom, Corners, TileRounding);
		for(float X = Rect.x + Tile; X < Rect.x + Rect.w - Rounding; X += Tile)
		{
			const CUIRect SeamRect = {X, Rect.y, Line, Rect.h - (Corners & IGraphics::CORNER_B ? Rounding : 0.0f)};
			SeamRect.Draw(Seam, IGraphics::CORNER_NONE, 0.0f);
		}
		for(float Y = Rect.y + Tile; Y < Rect.y + Rect.h - Line - (Corners & IGraphics::CORNER_B ? Rounding : 0.0f); Y += Tile)
		{
			const CUIRect SeamRect = {Rect.x, Y, Rect.w, Line};
			SeamRect.Draw(Seam, IGraphics::CORNER_NONE, 0.0f);
		}
		const CUIRect EdgeRect = {Rect.x, Rect.y, Rect.w, Line};
		EdgeRect.Draw(Edge, IGraphics::CORNER_NONE, 0.0f);
	};
	const CUIRect Ground = R(0.0f, 0.8f, 1.0f, 0.2f);
	Tiles(Ground, IGraphics::CORNER_B, Rounding);
	const float PlatformPeriod = 2.2f * H;
	for(float X = Area.x + 0.16f * H; X < Right - Tile * 3.0f; X += PlatformPeriod)
	{
		Tiles(CUIRect{X, Area.y + 0.5f * H, Tile * 3.0f, Tile}, IGraphics::CORNER_ALL, Tile * 0.12f);
		if(X + 1.45f * H + Tile * 2.0f < Right)
			Tiles(CUIRect{X + 1.45f * H, Area.y + 0.4f * H, Tile * 2.0f, Tile}, IGraphics::CORNER_ALL, Tile * 0.12f);
	}

	// the own tee, standing on the grass (the settings previews draw their own)
	if(TeeX >= 0.0f)
	{
		CTeeRenderInfo TeeInfo;
		TeeInfo.Apply(GameClient()->m_Skins.Find(g_Config.m_ClPlayerSkin));
		TeeInfo.ApplyColors(g_Config.m_ClPlayerUseCustomColor, g_Config.m_ClPlayerColorBody, g_Config.m_ClPlayerColorFeet);
		TeeInfo.m_Size = Area.h * 0.2f;
		RenderTools()->RenderTee(CAnimState::GetIdle(), &TeeInfo, EMOTE_NORMAL, vec2(1.0f, 0.0f), vec2(Area.x + TeeX * Area.w, Ground.y - TeeInfo.m_Size * 0.3f));
	}

	if(DimAlpha > 0.0f)
		Area.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, DimAlpha), IGraphics::CORNER_ALL, Rounding);
	Ui()->ClipDisable();
}

// 667client: live previews at the top of some settings blocks, drawn from the current settings with a
// few rects, labels and tees, and only while they are on screen
void CMenus::DoSettingsBlockPreview(CUIRect *pView, int Kind)
{
	CUIRect Preview;
	pView->HSplitTop(SETTINGS_PREVIEW_HEIGHT, &Preview, pView);
	pView->HSplitTop(5.0f, nullptr, pView);
	if(Ui()->IsClipped())
	{
		const CUIRect *pClip = Ui()->ClipArea();
		if(pClip->h <= 0.0f || Preview.y >= pClip->y + pClip->h || Preview.y + Preview.h <= pClip->y)
			return;
	}
	RenderSettingsBlockPreview(Preview, Kind);
}

void CMenus::RenderSettingsBlockPreview(const CUIRect &Area, int Kind)
{
	const float Time = Client()->LocalTime();
	const float H = Area.h;
	const float S = H / 64.0f; // text and boxes grow with the strip
	const float GroundY = Area.y + H * 0.8f;
	const ColorRGBA Accent = SixClientUiTheme::CecenUiAccent();
	const auto Unpack = [](unsigned Color, bool Alpha = false) {
		return color_cast<ColorRGBA>(ColorHSLA(Color, Alpha));
	};

	bool Enabled = true;
	float Dim = 0.0f;
	switch(Kind)
	{
	case SETTINGS_PREVIEW_PLAYER_INDICATOR: Enabled = g_Config.m_TcPlayerIndicator != 0; break;
	case SETTINGS_PREVIEW_FINISH_PREDICTION:
		Enabled = g_Config.m_ScFinishPrediction != 0;
		Dim = 0.1f;
		break;
	case SETTINGS_PREVIEW_CHAT: Dim = 0.35f; break;
	case SETTINGS_PREVIEW_CHAT_MEDIA:
		Enabled = g_Config.m_ScChatMediaPreview != 0;
		Dim = 0.35f;
		break;
	case SETTINGS_PREVIEW_TEE_TRAILS: Enabled = g_Config.m_TcTeeTrail != 0; break;
	case SETTINGS_PREVIEW_RUN_ANALYSIS:
		Enabled = g_Config.m_ScRunReport != 0 || g_Config.m_ScRunFeedback != 0;
		Dim = 0.12f;
		break;
	default: break;
	}
	RenderUiPreviewScene(Area, -1.0f, Dim);
	Ui()->ClipEnable(&Area);

	CTeeRenderInfo TeeInfo;
	TeeInfo.Apply(GameClient()->m_Skins.Find(g_Config.m_ClPlayerSkin));
	TeeInfo.ApplyColors(g_Config.m_ClPlayerUseCustomColor, g_Config.m_ClPlayerColorBody, g_Config.m_ClPlayerColorFeet);
	const auto Tee = [&](vec2 Pos, float Size, float Alpha) {
		TeeInfo.m_Size = Size;
		RenderTools()->RenderTee(CAnimState::GetIdle(), &TeeInfo, EMOTE_NORMAL, vec2(1.0f, 0.0f), Pos, Alpha);
	};
	const auto Text = [&](float X, float Y, float Size, const char *pText, ColorRGBA Color) {
		TextRender()->TextColor(Color);
		TextRender()->Text(X, Y, Size, pText, -1.0f);
	};
	const auto Width = [&](float Size, const char *pText) {
		return TextRender()->TextWidth(Size, pText, -1, -1.0f);
	};
	const auto Circle = [](vec2 Center, float Radius, ColorRGBA Color) {
		const CUIRect Rect = {Center.x - Radius, Center.y - Radius, Radius * 2.0f, Radius * 2.0f};
		Rect.Draw(Color, IGraphics::CORNER_ALL, Radius);
	};
	const float TeeSize = H * 0.4f;
	const float TeeY = GroundY - TeeSize * 0.3f;

	switch(Kind)
	{
	case SETTINGS_PREVIEW_PLAYER_INDICATOR:
	{
		// the own tee and the indicators of three tees off screen around it: alive, frozen and being saved
		const vec2 Center(Area.x + Area.w * 0.5f, TeeY);
		const float Scale = TeeSize / 64.0f;
		const float Offset = g_Config.m_TcIndicatorOffset * Scale;
		const float OffsetMax = (g_Config.m_TcIndicatorVariableDistance ? g_Config.m_TcIndicatorOffsetMax : g_Config.m_TcIndicatorOffset) * Scale;
		for(int i = 0; i < 36; i++)
			Circle(Center + direction(i / 36.0f * 2.0f * pi) * Offset, 0.55f, ColorRGBA(1.0f, 1.0f, 1.0f, Enabled ? 0.32f : 0.16f));
		Tee(Center, TeeSize, 1.0f);
		struct SOther
		{
			float m_Angle;
			ColorRGBA m_Color;
			float m_Distance;
			bool m_Frozen;
		};
		const SOther aOthers[] = {
			{-0.8f, Unpack(g_Config.m_TcIndicatorAlive), 0.25f, false},
			{2.4f, Unpack(g_Config.m_TcIndicatorFreeze), 0.7f, true},
			{4.1f, Unpack(g_Config.m_TcIndicatorSaved), 1.0f, false},
		};
		const float Alpha = std::max(0.08f, g_Config.m_TcIndicatorOpacity / 100.0f);
		for(const SOther &Other : aOthers)
		{
			if(g_Config.m_TcPlayerIndicatorFreeze && !Other.m_Frozen)
				continue;
			const vec2 Pos = Center + direction(Other.m_Angle + Time * 0.35f) * mix(Offset, OffsetMax, Other.m_Distance);
			if(g_Config.m_TcIndicatorTees)
				Tee(Pos, std::max(6.0f, g_Config.m_TcIndicatorRadius * Scale * 4.0f), Alpha);
			else
				Circle(Pos, std::max(1.5f, g_Config.m_TcIndicatorRadius * Scale * 1.5f), Other.m_Color.WithAlpha(Alpha));
		}
		break;
	}
	case SETTINGS_PREVIEW_FINISH_PREDICTION:
	{
		// the tee runs to the flag and the HUD box shows what it shows in game: the time left or the
		// predicted finish and how far the tee is, with the HUD layout's background and scale
		const float Progress = std::fmod(Time * 0.06f, 1.0f);
		const float StartX = Area.x + Area.w * 0.12f;
		const float FlagX = Area.x + Area.w * 0.86f;
		const float TeeX = mix(StartX, FlagX - TeeSize, Progress);
		TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.95f));
		RenderFontIcon(CUIRect{FlagX - 7.0f, GroundY - 15.0f, 14.0f, 14.0f}, FontIcon::FLAG_CHECKERED, 10.0f, TEXTALIGN_MC);
		Tee(vec2(TeeX, TeeY), TeeSize, 1.0f);
		const bool ShowTime = g_Config.m_ScFinishPredictionShowTime != 0;
		const bool ShowPercentage = g_Config.m_ScFinishPredictionShowPercentage != 0;
		if(!ShowTime && !ShowPercentage)
			break;
		const bool ShowRemaining = g_Config.m_ScFinishPredictionTimeMode == 0;
		const int64_t TotalMs = 83450;
		const int64_t Ms = ShowRemaining ? (int64_t)((1.0f - Progress) * TotalMs) : TotalMs + (int64_t)(std::sin(Time * 0.7f) * 400.0f);
		char aTime[32];
		str_time(std::max<int64_t>(0, (Ms + 5) / 10), g_Config.m_ScFinishPredictionShowMillis ? ETimeFormat::HOURS_CENTISECS : ETimeFormat::HOURS, aTime, sizeof(aTime));
		char aTop[64];
		str_format(aTop, sizeof(aTop), "%s %s", ShowRemaining ? Localize("Left") : Localize("Finish"), aTime);
		char aProgress[32];
		str_format(aProgress, sizeof(aProgress), "%.1f%%", Progress * 100.0f);
		const auto Layout = HudLayout::Get(HudLayout::MODULE_FINISH_PREDICTION, HudLayout::CANVAS_HEIGHT * Graphics()->ScreenAspect(), HudLayout::CANVAS_HEIGHT);
		// the in-game sizes, scaled from the HUD canvas to the strip
		const float Scale = std::clamp(Layout.m_Scale / 100.0f, 0.25f, 3.0f) * 1.5f * S;
		const float TitleSize = 5.25f * Scale;
		const float ProgressSize = 4.75f * Scale;
		const float PaddingX = 6.0f * Scale;
		const float PaddingY = 4.0f * Scale;
		const float Gap = 1.5f * Scale;
		const float BoxW = std::max(ShowTime ? Width(TitleSize, aTop) : 0.0f, ShowPercentage ? Width(ProgressSize, aProgress) : 0.0f) + PaddingX * 2.0f;
		const float BoxH = (ShowTime ? TitleSize : 0.0f) + (ShowPercentage ? ProgressSize : 0.0f) + (ShowTime && ShowPercentage ? Gap : 0.0f) + PaddingY * 2.0f;
		const CUIRect Box = {Area.x + (Area.w - BoxW) / 2.0f, Area.y + 6.0f, BoxW, BoxH};
		if(Layout.m_BackgroundEnabled)
			Box.Draw(color_cast<ColorRGBA>(ColorHSLA(Layout.m_BackgroundColor, true)), IGraphics::CORNER_ALL, 5.0f * Scale);
		float Y = Box.y + PaddingY;
		if(ShowTime)
		{
			Text(Box.x + (BoxW - Width(TitleSize, aTop)) / 2.0f, Y, TitleSize, aTop, ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
			Y += TitleSize + Gap;
		}
		if(ShowPercentage)
			Text(Box.x + (BoxW - Width(ProgressSize, aProgress)) / 2.0f, Y, ProgressSize, aProgress, ColorRGBA(0.78f, 0.88f, 1.0f, 1.0f));
		break;
	}
	case SETTINGS_PREVIEW_CHAT:
	case SETTINGS_PREVIEW_CHAT_MEDIA:
	{
		// chat lines in the picked chat style, and a picture under a link with the chat media
		const bool Modern = g_Config.m_ScChatModernStyle != 0;
		const float FontSize = std::clamp((Modern ? 6.2f * g_Config.m_ScChatModernSize / 100.0f : 6.2f) * S, 4.0f, 11.0f);
		const float PadX = FontSize * 0.55f;
		const float PadY = FontSize * 0.3f;
		const float LineH = FontSize + PadY * 2.0f;
		const float Gap = Modern ? FontSize * 0.35f : 0.0f;
		enum
		{
			LINE_SERVER = 0,
			LINE_PLAYER,
			LINE_MENTION,
			LINE_LINK,
		};
		struct SChatLine
		{
			int m_Kind;
			const char *m_pName;
			const char *m_pText;
		};
		const SChatLine aChatLines[] = {
			{LINE_SERVER, nullptr, "*** 'brot' entered and joined the game"},
			{LINE_PLAYER, "Cecen", "gg, clean run"},
			{LINE_MENTION, "brot", "Cecen hook me pls"},
		};
		const SChatLine aMediaLines[] = {
			{LINE_LINK, "brot", "tenor.com/view/tee-dance-gif"},
		};
		const bool Media = Kind == SETTINGS_PREVIEW_CHAT_MEDIA;
		const SChatLine *pLines = Media ? aMediaLines : aChatLines;
		const int NumLines = Media ? (int)std::size(aMediaLines) : (int)std::size(aChatLines);
		const float X = Area.x + 10.0f;
		float Y = Media ? Area.y + 6.0f : Area.y + H - 6.0f - NumLines * (LineH + Gap) + Gap;
		if(!Modern)
		{
			float MaxW = 0.0f;
			for(int i = 0; i < NumLines; i++)
				MaxW = std::max(MaxW, (pLines[i].m_pName ? Width(FontSize, pLines[i].m_pName) + Width(FontSize, ": ") : 0.0f) + Width(FontSize, pLines[i].m_pText));
			const CUIRect Bg = {X, Y, MaxW + PadX * 2.0f, NumLines * LineH};
			Bg.Draw(Unpack(g_Config.m_ClChatBackgroundColor, true), IGraphics::CORNER_ALL, 2.0f);
		}
		for(int i = 0; i < NumLines; i++)
		{
			const SChatLine &Line = pLines[i];
			char aName[64] = "";
			if(Line.m_pName)
				str_format(aName, sizeof(aName), "%s: ", Line.m_pName);
			const float NameW = aName[0] ? Width(FontSize, aName) : 0.0f;
			const float TextW = Width(FontSize, Line.m_pText);
			ColorRGBA NameColor(1.0f, 1.0f, 1.0f, 1.0f);
			ColorRGBA TextColor = Unpack(g_Config.m_ClMessageColor);
			if(Line.m_Kind == LINE_SERVER)
				TextColor = Unpack(g_Config.m_ClMessageSystemColor);
			else if(Line.m_Kind == LINE_MENTION)
				TextColor = Unpack(g_Config.m_ClMessageHighlightColor);
			else if(Line.m_Kind == LINE_LINK)
				TextColor = ColorRGBA(0.56f, 0.76f, 1.0f, 1.0f);
			if(Modern)
			{
				NameColor = Unpack(g_Config.m_ScChatModernNameColor);
				ColorRGBA BarColor = Unpack(g_Config.m_ScChatModernBarColor);
				if(Line.m_Kind == LINE_SERVER)
					BarColor = TextColor = Unpack(g_Config.m_ScChatModernServerColor);
				else if(Line.m_Kind == LINE_MENTION)
					BarColor = TextColor = Unpack(g_Config.m_ScChatModernMentionColor);
				else if(Line.m_Kind == LINE_PLAYER)
					TextColor = Unpack(g_Config.m_ScChatModernTextColor);
				const CUIRect Bg = {X, Y, NameW + TextW + PadX * 2.0f, LineH};
				Bg.Draw(Unpack(g_Config.m_ScChatModernBgColor, true), IGraphics::CORNER_ALL, LineH * 0.35f);
				const CUIRect Bar = {X - FontSize * 0.6f, Y, std::max(1.2f, FontSize * 0.28f), LineH};
				Bar.Draw(BarColor, IGraphics::CORNER_ALL, Bar.w / 2.0f);
			}
			if(aName[0])
				Text(X + PadX, Y + PadY, FontSize, aName, NameColor);
			Text(X + PadX + NameW, Y + PadY, FontSize, Line.m_pText, TextColor);
			if(Line.m_Kind == LINE_LINK)
				CUIRect{X + PadX + NameW, Y + PadY + FontSize + 0.3f, TextW, 0.5f}.Draw(TextColor.WithAlpha(0.7f), IGraphics::CORNER_NONE, 0.0f);
			Y += LineH + Gap;
		}
		if(!Media)
			break;
		// the picture of the link, a GIF that moves when GIFs show
		const bool Gifs = g_Config.m_ScChatMediaGifs != 0;
		if(Gifs || g_Config.m_ScChatMediaPhotos)
		{
			const float PictureW = std::min(g_Config.m_ScChatMediaPreviewMaxWidth * 0.32f, Area.w * 0.4f);
			const float PictureH = std::min(PictureW * 0.56f, Area.y + H - 5.0f - Y);
			const CUIRect Picture = {X + PadX, Y + 1.0f, PictureW, PictureH};
			const ColorRGBA Top(0.98f, 0.62f, 0.45f, 1.0f);
			const ColorRGBA Bottom(0.55f, 0.36f, 0.75f, 1.0f);
			Picture.Draw4(Top, Top, Bottom, Bottom, IGraphics::CORNER_ALL, 3.0f);
			Ui()->ClipEnable(&Picture);
			const float Bob = Gifs ? std::sin(Time * 3.0f) * PictureH * 0.12f : 0.0f;
			Circle(vec2(Picture.x + PictureW * 0.68f, Picture.y + PictureH * 0.42f + Bob), PictureH * 0.16f, ColorRGBA(1.0f, 0.92f, 0.7f, 1.0f));
			const ColorRGBA HillColor(0.25f, 0.18f, 0.36f, 1.0f);
			CUIRect{Picture.x - PictureW * 0.1f, Picture.y + PictureH * 0.62f, PictureW * 0.7f, PictureH * 0.6f}.Draw(HillColor, IGraphics::CORNER_T, PictureH * 0.3f);
			CUIRect{Picture.x + PictureW * 0.45f, Picture.y + PictureH * 0.72f, PictureW * 0.7f, PictureH * 0.5f}.Draw(HillColor.WithAlpha(0.85f), IGraphics::CORNER_T, PictureH * 0.25f);
			Ui()->ClipDisable();
			if(Gifs)
			{
				const CUIRect Badge = {Picture.x + 2.5f, Picture.y + PictureH - 9.0f, 14.0f, 6.5f};
				Badge.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.55f), IGraphics::CORNER_ALL, 2.0f);
				Text(Badge.x + (Badge.w - Width(4.5f, "GIF")) / 2.0f, Badge.y + 0.8f, 4.5f, "GIF", ColorRGBA(1.0f, 1.0f, 1.0f, 0.95f));
			}
		}
		if(g_Config.m_ScChatMediaContentFilter)
		{
			// only from the allowed domains
			const char *pDomain = "tenor.com";
			const float ChipW = Width(5.5f, pDomain) + 13.0f;
			const CUIRect Chip = {Area.x + Area.w - ChipW - 5.0f, Area.y + H - 16.0f, ChipW, 10.0f};
			Chip.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_ALL, 5.0f);
			Circle(vec2(Chip.x + 5.5f, Chip.y + 5.0f), 1.7f, ColorRGBA(0.45f, 0.9f, 0.5f, 1.0f));
			Text(Chip.x + 9.5f, Chip.y + 2.0f, 5.5f, pDomain, ColorRGBA(0.9f, 0.91f, 0.93f, 1.0f));
		}
		break;
	}
	case SETTINGS_PREVIEW_TEE_TRAILS:
	{
		// the tee hops to the right, its trail follows the way it took
		const float HeadX = Area.x + Area.w * 0.62f;
		const auto Jump = [&](float T) {
			return H * 0.3f * std::fabs(std::sin(T * 2.4f));
		};
		{
			const int Points = std::clamp(g_Config.m_TcTeeTrailLength, 5, 200);
			const float Step = TeeSize * 0.11f;
			const float FullWidth = g_Config.m_TcTeeTrailWidth * TeeSize / 64.0f;
			const float Alpha = g_Config.m_TcTeeTrailAlpha / 100.0f;
			vec2 aPos[201];
			int Num = 0;
			for(int i = 0; i <= Points && Num < (int)std::size(aPos); i++)
			{
				aPos[Num++] = vec2(HeadX - i * Step, TeeY - Jump(Time - i / 50.0f));
				if(aPos[Num - 1].x < Area.x - FullWidth)
					break;
			}
			Graphics()->TextureClear();
			Graphics()->QuadsBegin();
			for(int i = 1; i < Num; i++)
			{
				const float Along = i / (float)Points;
				const auto HalfWidth = [&](int Index) {
					return (g_Config.m_TcTeeTrailTaper ? FullWidth * (1.0f - Index / (float)Points) : FullWidth) * 0.5f;
				};
				const auto Normal = [&](int Index) {
					const vec2 Dir = aPos[std::max(0, Index - 1)] - aPos[std::min(Num - 1, Index + 1)];
					const float Length = length(Dir);
					return Length > 0.0f ? vec2(-Dir.y, Dir.x) / Length : vec2(0.0f, -1.0f);
				};
				ColorRGBA Color;
				switch(g_Config.m_TcTeeTrailColorMode)
				{
				case 1: Color = Unpack(g_Config.m_TcTeeTrailColor); break;
				case 2: Color = TeeInfo.m_ColorBody; break;
				case 3: Color = color_cast<ColorRGBA>(ColorHSLA(std::fmod(Along * 0.8f + Time * 0.25f, 1.0f), 1.0f, 0.55f)); break;
				default:
				{
					const float Speed = std::clamp(std::fabs(aPos[i].y - aPos[i - 1].y) / Step, 0.0f, 1.0f);
					Color = ColorRGBA(mix(0.3f, 1.0f, Speed), mix(0.6f, 0.35f, Speed), mix(1.0f, 0.3f, Speed), 1.0f);
					break;
				}
				}
				Color.a = Alpha * (g_Config.m_TcTeeTrailFade ? 1.0f - Along : 1.0f);
				const vec2 N0 = Normal(i - 1) * HalfWidth(i - 1);
				const vec2 N1 = Normal(i) * HalfWidth(i);
				Graphics()->SetColor(Color);
				const IGraphics::CFreeformItem Item(aPos[i - 1].x + N0.x, aPos[i - 1].y + N0.y, aPos[i - 1].x - N0.x, aPos[i - 1].y - N0.y, aPos[i].x + N1.x, aPos[i].y + N1.y, aPos[i].x - N1.x, aPos[i].y - N1.y);
				Graphics()->QuadsDrawFreeform(&Item, 1);
			}
			Graphics()->QuadsEnd();
		}
		Tee(vec2(HeadX, TeeY - Jump(Time)), TeeSize, 1.0f);
		break;
	}
	case SETTINGS_PREVIEW_RUN_ANALYSIS:
	{
		// a run like in game: the tee runs to the flag, the live timing shows under it after its jumps and
		// hooks, and when it finishes the report shows on the right as long as sc_run_report_time says,
		// fading out in its last half second
		const bool ShowFeedback = g_Config.m_ScRunFeedback || !Enabled;
		const bool ShowReport = g_Config.m_ScRunReport || !Enabled;
		const float RunTime = 5.0f;
		const float Duration = (float)std::max(1, g_Config.m_ScRunReportTime);
		const float Loop = RunTime + (ShowReport ? Duration : 1.5f) + 0.6f;
		const float T = std::fmod(Time, Loop);
		const float StartX = Area.x + Area.w * 0.06f;
		const float FlagX = Area.x + Area.w * 0.48f;
		const float Run = std::clamp(T / RunTime, 0.0f, 1.0f);
		const float Hop = H * 0.22f * std::fabs(std::sin(std::min(T, RunTime) * 3.1f)) * (T < RunTime ? 1.0f : 0.0f);
		const vec2 TeePos(mix(StartX, FlagX - TeeSize * 0.6f, Run), TeeY - Hop);
		TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.95f));
		RenderFontIcon(CUIRect{FlagX - 7.0f, GroundY - 15.0f, 14.0f, 14.0f}, FontIcon::FLAG_CHECKERED, 10.0f, TEXTALIGN_MC);

		// a hook to the platform above while it hooks
		struct SEvent
		{
			float m_Time;
			const char *m_pText;
			ColorRGBA m_Color;
			bool m_Hook;
		};
		const SEvent aEvents[] = {
			{1.0f, "Jump  on time", ColorRGBA(0.45f, 0.9f, 0.5f, 1.0f), false},
			{2.3f, "Hook  +1 tick late", ColorRGBA(1.0f, 0.85f, 0.4f, 1.0f), true},
			{3.6f, "Jump  -2 tick early", ColorRGBA(1.0f, 0.45f, 0.45f, 1.0f), false},
		};
		for(const SEvent &Event : aEvents)
		{
			if(Event.m_Hook && T >= Event.m_Time && T < Event.m_Time + 0.6f)
			{
				const vec2 Target(TeePos.x + TeeSize * 1.6f, Area.y + H * 0.42f);
				const vec2 Dir = normalize(Target - TeePos);
				const vec2 Normal(-Dir.y, Dir.x);
				Graphics()->TextureClear();
				Graphics()->QuadsBegin();
				Graphics()->SetColor(ColorRGBA(0.85f, 0.85f, 0.9f, 0.9f));
				const IGraphics::CFreeformItem Chain(TeePos.x + Normal.x * 0.6f, TeePos.y + Normal.y * 0.6f, TeePos.x - Normal.x * 0.6f, TeePos.y - Normal.y * 0.6f, Target.x + Normal.x * 0.6f, Target.y + Normal.y * 0.6f, Target.x - Normal.x * 0.6f, Target.y - Normal.y * 0.6f);
				Graphics()->QuadsDrawFreeform(&Chain, 1);
				Graphics()->QuadsEnd();
				Circle(Target, 1.6f, ColorRGBA(0.85f, 0.85f, 0.9f, 1.0f));
			}
		}
		Tee(TeePos, TeeSize, 1.0f);

		if(ShowFeedback)
		{
			// the newest event, 1.5 seconds, fading after the first
			const SEvent *pShown = nullptr;
			for(const SEvent &Event : aEvents)
				if(T >= Event.m_Time && T < Event.m_Time + 1.5f)
					pShown = &Event;
			if(pShown)
			{
				const float Age = T - pShown->m_Time;
				const float Alpha = Age < 1.0f ? 1.0f : 1.0f - (Age - 1.0f) / 0.5f;
				const float Size = 6.5f * S;
				TextRender()->TextOutlineColor(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f * Alpha));
				Text(TeePos.x - Width(Size, pShown->m_pText) / 2.0f, GroundY + 2.0f, Size, pShown->m_pText, pShown->m_Color.WithAlpha(Alpha));
				TextRender()->TextOutlineColor(TextRender()->DefaultTextOutlineColor());
			}
		}

		const float Age = T - RunTime;
		if(!ShowReport || Age < 0.0f || Age > Duration)
			break;
		const float Alpha = Age < Duration - 0.5f ? 1.0f : (Duration - Age) / 0.5f;
		const char *apLines[] = {
			"Finished 42.18  (PB 41.90, +0.28s)",
			"Freeze 1.4s (3%)  ·  Air 38%  ·  Speed avg 11.2 / max 24.6 bps",
			"Hooks 14  ·  Jumps 9",
			"Lost most time at 30-40% (+0.18s), 70-80% (+0.09s)",
			"Timing vs PB: Hook 1.2 ticks off (64% within 1) Jump 0.8 ticks off (78% within 1)",
			"Session: 12 attempts, 3 finishes (25%), best 41.90, avg 43.05, trend -0.31s",
		};
		const int NumLines = (int)std::size(apLines);
		// the in-game sizes, as big as the strip lets them be
		const float Scale = std::min(1.15f * S, (H - 8.0f) / (NumLines * 8.5f + 2.0f * 8.5f * 0.2f + 8.0f));
		const float FontSize = 6.0f * Scale;
		const float LineHeight = 8.5f * Scale;
		float MaxWidth = 0.0f;
		for(int i = 0; i < NumLines; i++)
			MaxWidth = std::max(MaxWidth, Width(i == 0 ? FontSize * 1.2f : FontSize, apLines[i]));
		CUIRect Box = {Area.x + Area.w - MaxWidth - 18.0f * Scale, Area.y + (H - (NumLines * LineHeight + 2.0f * LineHeight * 0.2f + 8.0f * Scale)) / 2.0f, MaxWidth + 12.0f * Scale, NumLines * LineHeight + 2.0f * LineHeight * 0.2f + 8.0f * Scale};
		Box.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.55f * Alpha), IGraphics::CORNER_ALL, 4.0f * Scale);
		Box.Margin(5.0f * Scale, &Box);
		for(int i = 0; i < NumLines; i++)
		{
			CUIRect Line;
			Box.HSplitTop(i == 0 ? LineHeight * 1.2f : LineHeight, &Line, &Box);
			const ColorRGBA Color = i == 0 ? ColorRGBA(0.45f, 0.9f, 0.5f, Alpha) : ColorRGBA(1.0f, 1.0f, 1.0f, (i == NumLines - 1 ? 0.6f : 0.9f) * Alpha);
			TextRender()->TextColor(Color);
			Ui()->DoLabel(&Line, apLines[i], i == 0 ? FontSize * 1.2f : FontSize, TEXTALIGN_ML);
		}
		break;
	}
	default:
		break;
	}

	// a chip that says whether what the preview shows is on; off, it shows what it would look like, dimmed
	if(!Enabled)
		Area.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.4f), IGraphics::CORNER_ALL, 6.0f);
	const char *pChip = Enabled ? ScLocalize("Live") : ScLocalize("Off");
	const float ChipFont = 6.0f;
	const float ChipH = 11.0f;
	const CUIRect Chip = {Area.x + Area.w - Width(ChipFont, pChip) - 20.0f, Area.y + 5.0f, Width(ChipFont, pChip) + 15.0f, ChipH};
	Chip.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_ALL, ChipH / 2.0f);
	Circle(vec2(Chip.x + 6.0f, Chip.y + ChipH / 2.0f), 1.8f, Enabled ? Accent : ColorRGBA(0.6f, 0.6f, 0.65f, 1.0f));
	Text(Chip.x + 10.0f, Chip.y + (ChipH - ChipFont) / 2.0f - 0.5f, ChipFont, pChip, ColorRGBA(0.9f, 0.91f, 0.93f, 1.0f));
	TextRender()->TextColor(TextRender()->DefaultTextColor());
	Ui()->ClipDisable();
}

void CMenus::RenderUiStylePreview(const CUIRect &Area, int Kind)
{
	if(Kind >= UI_PREVIEW_SURFACE_FIRST && Kind < UI_PREVIEW_THEME_FIRST)
	{
		const int SurfaceStyle = Kind - UI_PREVIEW_SURFACE_FIRST;
		const ColorRGBA Accent = SixClientUiTheme::CecenUiAccent();
		Area.Draw(ColorRGBA(0.035f, 0.04f, 0.055f, 1.0f), IGraphics::CORNER_ALL, 5.0f);
		CUIRect Nav = {Area.x + Area.w * 0.04f, Area.y + Area.h * 0.08f, Area.w * 0.25f, Area.h * 0.84f};
		CUIRect Panel = {Area.x + Area.w * 0.32f, Area.y + Area.h * 0.08f, Area.w * 0.64f, Area.h * 0.84f};
		SixClientUiTheme::DrawSurfaceBox(Nav, 5.0f, false, true, SurfaceStyle);
		SixClientUiTheme::DrawSurfaceBox(Panel, 5.0f, false, false, SurfaceStyle);
		CUIRect NavItem = {Nav.x + Nav.w * 0.12f, Nav.y + Nav.h * 0.22f, Nav.w * 0.76f, Nav.h * 0.16f};
		NavItem.Draw(Accent.WithAlpha(0.82f), IGraphics::CORNER_ALL, 3.0f);
		for(int i = 0; i < 3; i++)
		{
			CUIRect Row = {Panel.x + Panel.w * 0.08f, Panel.y + Panel.h * (0.18f + i * 0.22f), Panel.w * 0.84f, Panel.h * 0.13f};
			SixClientUiTheme::DrawSurfaceBox(Row, 3.0f, false, false, SurfaceStyle, IGraphics::CORNER_ALL, 0.75f);
			CUIRect Control = {Row.x + Row.w * 0.68f, Row.y + Row.h * 0.35f, Row.w * 0.22f, Row.h * 0.3f};
			Control.Draw(Accent.WithAlpha(0.8f), IGraphics::CORNER_ALL, Control.h * 0.5f);
		}
		return;
	}

	if(Kind >= UI_PREVIEW_THEME_FIRST && Kind < UI_PREVIEW_THEME_FIRST + (int)std::size(gs_aScUiThemePresets))
	{
		const SScUiThemePreset &Preset = gs_aScUiThemePresets[Kind - UI_PREVIEW_THEME_FIRST];
		const ColorRGBA Bg = ScUiThemeRgb(Preset.m_Bg);
		const ColorRGBA Accent = ScUiThemeRgb(Preset.m_Accent);
		const ColorRGBA Accent2 = ScUiThemeRgb(Preset.m_Accent2);
		Area.Draw(ColorRGBA(0.025f, 0.028f, 0.04f, 1.0f), IGraphics::CORNER_ALL, 5.0f);
		CUIRect Frame = {Area.x + Area.w * 0.06f, Area.y + Area.h * 0.08f, Area.w * 0.88f, Area.h * 0.84f};
		Frame.Draw4(ScUiThemeMix(Bg, Accent, 0.13f), ScUiThemeMix(Bg, Accent, 0.13f), Bg, Bg, IGraphics::CORNER_ALL, 5.0f);
		CUIRect Sidebar = {Frame.x + Frame.w * 0.035f, Frame.y + Frame.h * 0.08f, Frame.w * 0.25f, Frame.h * 0.84f};
		Sidebar.Draw(ScUiThemeMix(Bg, ColorRGBA(0.0f, 0.0f, 0.0f, 1.0f), 0.24f), IGraphics::CORNER_ALL, 3.0f);
		CUIRect ActiveTab = {Sidebar.x + Sidebar.w * 0.1f, Sidebar.y + Sidebar.h * 0.2f, Sidebar.w * 0.8f, Sidebar.h * 0.15f};
		ActiveTab.Draw(Accent, IGraphics::CORNER_ALL, 2.0f);
		CUIRect Content = {Frame.x + Frame.w * 0.34f, Frame.y + Frame.h * 0.14f, Frame.w * 0.61f, Frame.h * 0.72f};
		for(int i = 0; i < 3; i++)
		{
			CUIRect Row = {Content.x, Content.y + i * Content.h * 0.31f, Content.w, Content.h * 0.22f};
			Row.Draw(ScUiThemeMix(Bg, ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f), 0.12f), IGraphics::CORNER_ALL, 2.0f);
			CUIRect Control = {Row.x + Row.w * 0.68f, Row.y + Row.h * 0.3f, Row.w * 0.24f, Row.h * 0.4f};
			Control.Draw4(Accent, Accent2, Accent, Accent2, IGraphics::CORNER_ALL, 2.0f);
		}
		return;
	}

	const ColorRGBA Accent = SixClientUiTheme::CecenUiAccent();
	const ColorRGBA AccentDark(Accent.r * 0.78f, Accent.g * 0.78f, Accent.b * 0.78f, 1.0f);
	const ColorRGBA White(1.0f, 1.0f, 1.0f, 0.95f);
	const ColorRGBA Soft(1.0f, 1.0f, 1.0f, 0.72f);
	const ColorRGBA Faint(1.0f, 1.0f, 1.0f, 0.5f);
	const ColorRGBA Row(1.0f, 1.0f, 1.0f, 0.09f);
	const ColorRGBA Red(1.0f, 0.45f, 0.47f, 1.0f);
	const bool Glass = SixClientUiTheme::IsLiquidGlass();
	const float S = Area.h / 90.0f; // one unit of the preview, the real menus are about six times as big
	const float FontSize = 5.0f * S;

	const auto R = [&](float X, float Y, float W, float H) {
		return CUIRect{Area.x + X * Area.w, Area.y + Y * Area.h, W * Area.w, H * Area.h};
	};
	const auto Panel = [&](const CUIRect &Rect, float Rounding) {
		SixClientUiTheme::DrawGlassPanel(Rect, Rounding, false);
	};
	const auto AccentFill = [&](const CUIRect &Rect, float Rounding, float Alpha) {
		const ColorRGBA Top = Accent.WithAlpha(Alpha);
		const ColorRGBA Bottom = AccentDark.WithAlpha(Alpha);
		Rect.Draw4(Top, Top, Bottom, Bottom, IGraphics::CORNER_ALL, Rounding);
	};
	const auto Label = [&](const CUIRect &Rect, const char *pText, float Size, int Align, ColorRGBA Color) {
		SLabelProperties Props;
		Props.m_MaxWidth = Rect.w;
		Props.m_EllipsisAtEnd = true;
		TextRender()->TextColor(Color);
		Ui()->DoLabel(&Rect, pText, Size, Align, Props);
	};
	const auto Icon = [&](const CUIRect &Rect, const char *pIcon, float Size, ColorRGBA Color) {
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		TextRender()->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_OVERSIZE);
		TextRender()->TextColor(Color);
		Ui()->DoLabel(&Rect, pIcon, Size, TEXTALIGN_MC);
		TextRender()->SetRenderFlags(0);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	};
	const auto RowRounding = [&](const CUIRect &Rect) {
		return SixClientUiTheme::RowRounding(Rect, 2.0f * S);
	};
	// a menu row: an icon and a label, filled with the accent on the open page
	const auto MenuRow = [&](const CUIRect &Rect, const char *pIcon, const char *pText, bool Active, ColorRGBA Color) {
		if(Active)
			AccentFill(Rect, RowRounding(Rect), 1.0f);
		CUIRect IconRect, LabelRect;
		Rect.VSplitLeft(Rect.h * 1.15f, &IconRect, &LabelRect);
		Icon(IconRect, pIcon, Rect.h * 0.46f, Active ? White : Color);
		Label(LabelRect, pText, std::min(FontSize, Rect.h * 0.6f), TEXTALIGN_ML, Active ? White : Color);
	};
	// a settings row: a label with a switch or a slider
	const auto SettingRow = [&](const CUIRect &Rect, const char *pText, int Control) {
		CUIRect LabelRect, ControlRect;
		Rect.VSplitRight(std::min(Rect.w * 0.36f, Rect.h * 2.6f), &LabelRect, &ControlRect);
		Label(LabelRect, pText, std::min(FontSize * 0.9f, Rect.h * 0.58f), TEXTALIGN_ML, Soft);
		if(Control == 2)
		{
			const float TrackH = std::max(1.0f, 1.1f * S);
			const CUIRect Track = {ControlRect.x + ControlRect.w * 0.12f, ControlRect.y + (ControlRect.h - TrackH) * 0.5f, ControlRect.w * 0.88f, TrackH};
			Track.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.2f), IGraphics::CORNER_ALL, TrackH * 0.5f);
			const CUIRect Fill = {Track.x, Track.y, Track.w * 0.62f, Track.h};
			Fill.Draw(Accent, IGraphics::CORNER_ALL, TrackH * 0.5f);
			const float Knob = std::min(ControlRect.h, 3.4f * S);
			const CUIRect KnobRect = {Fill.x + Fill.w - Knob * 0.5f, Track.y + TrackH * 0.5f - Knob * 0.5f, Knob, Knob};
			KnobRect.Draw(White, IGraphics::CORNER_ALL, Knob * 0.5f);
			return;
		}
		const float H = std::min(ControlRect.h * 0.8f, 4.4f * S);
		const float W = H * 1.75f;
		const CUIRect Switch = {ControlRect.x + ControlRect.w - W, ControlRect.y + (ControlRect.h - H) * 0.5f, W, H};
		if(Control == 0)
			AccentFill(Switch, H * 0.5f, 1.0f);
		else
			Switch.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.2f), IGraphics::CORNER_ALL, H * 0.5f);
		const float Inset = H * 0.14f;
		const float Knob = H - Inset * 2.0f;
		const CUIRect KnobRect = {Control == 0 ? Switch.x + Switch.w - Inset - Knob : Switch.x + Inset, Switch.y + Inset, Knob, Knob};
		KnobRect.Draw(White, IGraphics::CORNER_ALL, Knob * 0.5f);
	};
	const char *apSettingNames[] = {ScLocalize("Liquid glass"), ScLocalize("Pill buttons"), ScLocalize("Opacity"), ScLocalize("Animations"), ScLocalize("Blur"), ScLocalize("Speed"), ScLocalize("Shadows"), ScLocalize("Rounding")};
	// a block of the settings page: a title and its rows
	const auto SettingsBlock = [&](const CUIRect &Rect, const char *pTitle, int NumRows, int First) {
		Rect.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, Glass ? 0.05f : 0.04f), IGraphics::CORNER_ALL, 3.0f * S);
		CUIRect Inner, Title;
		Rect.Margin(2.5f * S, &Inner);
		Inner.HSplitTop(FontSize * 1.4f, &Title, &Inner);
		Label(Title, pTitle, FontSize, TEXTALIGN_ML, White);
		const float RowH = std::min(6.6f * S, Inner.h / std::max(1, NumRows));
		for(int i = 0; i < NumRows; i++)
		{
			CUIRect RowRect;
			Inner.HSplitTop(RowH, &RowRect, &Inner);
			const int Index = (First + i) % (int)std::size(apSettingNames);
			SettingRow(RowRect, apSettingNames[Index], Index % 3 == 2 ? 2 : Index % 2);
		}
	};
	// a DDNet check box row
	const auto CheckRow = [&](const CUIRect &Rect, const char *pText, bool Checked) {
		CUIRect Box, LabelRect;
		Rect.VSplitLeft(Rect.h, &Box, &LabelRect);
		Box.Margin(Rect.h * 0.16f, &Box);
		Box.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.25f), IGraphics::CORNER_ALL, Box.h * 0.2f);
		if(Checked)
			Label(Box, "X", Box.h * 0.85f, TEXTALIGN_MC, White);
		LabelRect.VSplitLeft(1.2f * S, nullptr, &LabelRect);
		Label(LabelRect, pText, std::min(FontSize * 0.9f, Rect.h * 0.62f), TEXTALIGN_ML, Soft);
	};
	const auto Circle = [&](const CUIRect &Center, float Size) {
		return CUIRect{Center.x + (Center.w - Size) * 0.5f, Center.y + (Center.h - Size) * 0.5f, Size, Size};
	};
	const ColorRGBA ClassicActive(0.0f, 0.0f, 0.0f, 0.5f);
	const ColorRGBA ClassicInactive(0.0f, 0.0f, 0.0f, 0.25f);
	const ColorRGBA ClassicButton(1.0f, 1.0f, 1.0f, 0.25f);

	switch(Kind)
	{
	case UI_PREVIEW_ESC_CLASSIC:
	{
		RenderUiPreviewScene(Area, 0.5f, 0.0f);
		// the DDNet game menu: tabs on top, the button bar under them and the game below
		CUIRect Bar = R(0.03f, 0.05f, 0.94f, 0.11f);
		CUIRect Tabs, Gear;
		Bar.VSplitRight(Bar.h * 1.5f, &Tabs, &Gear);
		Tabs.VSplitRight(1.0f * S, &Tabs, nullptr);
		const char *apTabs[] = {Localize("Game"), Localize("Players"), Localize("Server info"), Localize("Call vote")};
		const float TabW = Tabs.w / std::size(apTabs);
		for(int i = 0; i < (int)std::size(apTabs); i++)
		{
			const CUIRect Tab = {Tabs.x + i * TabW, Tabs.y, TabW - 0.6f * S, Tabs.h};
			Tab.Draw(i == 0 ? ClassicActive : ClassicInactive, IGraphics::CORNER_T, 2.5f * S);
			Label(Tab, apTabs[i], FontSize * 0.95f, TEXTALIGN_MC, i == 0 ? White : Soft);
		}
		Gear.Draw(ClassicInactive, IGraphics::CORNER_T, 2.5f * S);
		Icon(Gear, FontIcon::GEAR, Gear.h * 0.5f, Soft);

		CUIRect ButtonBar = R(0.03f, 0.16f, 0.94f, 0.14f);
		ButtonBar.Draw(ClassicActive, IGraphics::CORNER_B, 3.5f * S);
		ButtonBar.Margin(2.4f * S, &ButtonBar);
		const char *apButtons[] = {Localize("Spectate"), Localize("Kill"), Localize("Pause")};
		CUIRect Button;
		for(const char *pButton : apButtons)
		{
			ButtonBar.VSplitLeft(Area.w * 0.17f, &Button, &ButtonBar);
			ButtonBar.VSplitLeft(1.5f * S, nullptr, &ButtonBar);
			Button.Draw(ClassicButton, IGraphics::CORNER_ALL, Button.h * 0.2f);
			Label(Button, pButton, FontSize * 0.9f, TEXTALIGN_MC, White);
		}
		ButtonBar.VSplitRight(Area.w * 0.22f, nullptr, &Button);
		Button.Draw(ClassicButton, IGraphics::CORNER_ALL, Button.h * 0.2f);
		Label(Button, Localize("Disconnect"), FontSize * 0.9f, TEXTALIGN_MC, White);
		break;
	}
	case UI_PREVIEW_ESC_PANEL:
	{
		RenderUiPreviewScene(Area, 0.17f, Glass ? 0.3f : 0.15f);
		const CUIRect PanelRect = R(0.32f, 0.07f, 0.36f, 0.86f);
		Panel(PanelRect, 5.0f * S);
		CUIRect Inner, Header;
		PanelRect.Margin(3.0f * S, &Inner);
		Inner.HSplitTop(8.0f * S, &Header, &Inner);
		Label(Header, Localize("Menu"), FontSize * 1.2f, TEXTALIGN_ML, White);
		Inner.HSplitTop(1.5f * S, nullptr, &Inner);
		const char *apIcons[] = {FontIcon::HOUSE, FontIcon::USER_GROUP, FontIcon::INFO, FontIcon::LIST_UL, FontIcon::GEAR};
		const char *apLabels[] = {Localize("Game"), Localize("Players"), Localize("Server info"), Localize("Call vote"), Localize("Settings")};
		for(int i = 0; i < (int)std::size(apIcons); i++)
		{
			CUIRect RowRect;
			Inner.HSplitTop(8.4f * S, &RowRect, &Inner);
			Inner.HSplitTop(1.0f * S, nullptr, &Inner);
			MenuRow(RowRect, apIcons[i], apLabels[i], i == 0, Soft);
		}
		CUIRect Bottom;
		Inner.HSplitBottom(8.4f * S, nullptr, &Bottom);
		Bottom.Draw(Red.WithAlpha(0.12f), IGraphics::CORNER_ALL, RowRounding(Bottom));
		MenuRow(Bottom, FontIcon::RIGHT_FROM_BRACKET, Localize("Disconnect"), false, Red);
		break;
	}
	case UI_PREVIEW_ESC_DOCK:
	{
		RenderUiPreviewScene(Area, 0.5f, Glass ? 0.28f : 0.12f);
		// the pages in a glass pill on top
		const CUIRect TabBar = R(0.17f, 0.06f, 0.66f, 0.12f);
		Panel(TabBar, TabBar.h * 0.5f);
		CUIRect Tabs;
		TabBar.Margin(1.2f * S, &Tabs);
		const char *apTabs[] = {Localize("Game"), Localize("Players"), Localize("Server info"), Localize("Call vote")};
		const float TabW = Tabs.w / std::size(apTabs);
		for(int i = 0; i < (int)std::size(apTabs); i++)
		{
			const CUIRect Tab = {Tabs.x + i * TabW, Tabs.y, TabW, Tabs.h};
			if(i == 0)
				Tab.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.92f), IGraphics::CORNER_ALL, Tab.h * 0.5f);
			Label(Tab, apTabs[i], std::min(FontSize * 0.9f, Tab.h * 0.55f), TEXTALIGN_MC, i == 0 ? ColorRGBA(0.06f, 0.07f, 0.09f, 1.0f) : Soft);
		}
		// the race time chip
		const CUIRect Chip = R(0.38f, 0.21f, 0.24f, 0.08f);
		Panel(Chip, Chip.h * 0.5f);
		CUIRect ChipIcon, ChipLabel;
		Chip.VSplitLeft(Chip.h * 1.3f, &ChipIcon, &ChipLabel);
		Icon(ChipIcon, FontIcon::FLAG_CHECKERED, Chip.h * 0.45f, Soft);
		Label(ChipLabel, "01:23.45", Chip.h * 0.55f, TEXTALIGN_ML, White);
		// the dock
		const CUIRect Dock = R(0.1f, 0.73f, 0.8f, 0.19f);
		Panel(Dock, Dock.h * 0.5f);
		const char *apIcons[] = {FontIcon::PLAY, FontIcon::USER_GROUP, FontIcon::INFO, FontIcon::LIST_UL, FontIcon::GEAR, FontIcon::MUSIC, FontIcon::POWER_OFF};
		const int NumIcons = (int)std::size(apIcons);
		const float Size = Dock.h * 0.72f;
		const float Gap = (Dock.w - NumIcons * Size) / (NumIcons + 1);
		for(int i = 0; i < NumIcons; i++)
		{
			const CUIRect Item = {Dock.x + Gap + i * (Size + Gap), Dock.y + (Dock.h - Size) * 0.5f, Size, Size};
			const bool Quit = i == NumIcons - 1;
			if(i == 0)
				AccentFill(Item, Size * 0.5f, 1.0f);
			else
				Item.Draw(Quit ? Red.WithAlpha(0.18f) : Row, IGraphics::CORNER_ALL, Size * 0.5f);
			Icon(Item, apIcons[i], Size * 0.42f, Quit ? Red : White);
		}
		break;
	}
	case UI_PREVIEW_ESC_SIDE:
	{
		RenderUiPreviewScene(Area, 0.52f, Glass ? 0.28f : 0.12f);
		const CUIRect Side = R(0.03f, 0.05f, 0.32f, 0.9f);
		Panel(Side, 6.0f * S);
		CUIRect Inner;
		Side.Margin(3.0f * S, &Inner);
		// the own tee and name
		CUIRect Profile, Avatar;
		Inner.HSplitTop(10.0f * S, &Profile, &Inner);
		Profile.VSplitLeft(Profile.h, &Avatar, &Profile);
		Avatar.Draw(Accent.WithAlpha(0.3f), IGraphics::CORNER_ALL, Avatar.h * 0.5f);
		{
			CTeeRenderInfo TeeInfo;
			TeeInfo.Apply(GameClient()->m_Skins.Find(g_Config.m_ClPlayerSkin));
			TeeInfo.ApplyColors(g_Config.m_ClPlayerUseCustomColor, g_Config.m_ClPlayerColorBody, g_Config.m_ClPlayerColorFeet);
			TeeInfo.m_Size = Avatar.h * 1.05f;
			vec2 OffsetToMid;
			CRenderTools::GetRenderTeeOffsetToRenderedTee(CAnimState::GetIdle(), &TeeInfo, OffsetToMid);
			RenderTools()->RenderTee(CAnimState::GetIdle(), &TeeInfo, EMOTE_NORMAL, vec2(1.0f, 0.0f), Avatar.Center() + OffsetToMid);
		}
		Profile.VSplitLeft(2.0f * S, nullptr, &Profile);
		Label(Profile, g_Config.m_PlayerName[0] ? g_Config.m_PlayerName : "nameless tee", FontSize, TEXTALIGN_ML, White);
		Inner.HSplitTop(3.0f * S, nullptr, &Inner);
		const char *apIcons[] = {FontIcon::HOUSE, FontIcon::USER_GROUP, FontIcon::INFO, FontIcon::LIST_UL};
		const char *apLabels[] = {Localize("Game"), Localize("Players"), Localize("Server info"), Localize("Call vote")};
		for(int i = 0; i < (int)std::size(apIcons); i++)
		{
			CUIRect RowRect;
			Inner.HSplitTop(7.6f * S, &RowRect, &Inner);
			Inner.HSplitTop(0.8f * S, nullptr, &Inner);
			MenuRow(RowRect, apIcons[i], apLabels[i], i == 0, Soft);
		}
		// quick actions
		Inner.HSplitTop(2.0f * S, nullptr, &Inner);
		const char *apQuick[] = {FontIcon::PAUSE, FontIcon::FLAG_CHECKERED, FontIcon::PEN_TO_SQUARE, FontIcon::USER};
		for(int i = 0; i < 2; i++)
		{
			CUIRect QuickRow, Left, Right;
			Inner.HSplitTop(7.6f * S, &QuickRow, &Inner);
			Inner.HSplitTop(1.2f * S, nullptr, &Inner);
			QuickRow.VSplitMid(&Left, &Right, 1.2f * S);
			Left.Draw(Row, IGraphics::CORNER_ALL, RowRounding(Left));
			Right.Draw(Row, IGraphics::CORNER_ALL, RowRounding(Right));
			Icon(Left, apQuick[i * 2], Left.h * 0.45f, Soft);
			Icon(Right, apQuick[i * 2 + 1], Right.h * 0.45f, Soft);
		}
		CUIRect Continue;
		Inner.HSplitBottom(8.4f * S, nullptr, &Continue);
		AccentFill(Continue, RowRounding(Continue), 1.0f);
		Label(Continue, Localize("Continue"), FontSize, TEXTALIGN_MC, White);

		// the music card
		const CUIRect Card = R(0.66f, 0.05f, 0.31f, 0.46f);
		Panel(Card, 6.0f * S);
		CUIRect CardInner, CardHeader, Cover, Info;
		Card.Margin(3.0f * S, &CardInner);
		CardInner.HSplitTop(5.5f * S, &CardHeader, &CardInner);
		CUIRect HeaderIcon;
		CardHeader.VSplitLeft(CardHeader.h * 1.2f, &HeaderIcon, &CardHeader);
		Icon(HeaderIcon, FontIcon::MUSIC, CardHeader.h * 0.7f, Accent);
		Label(CardHeader, ScLocalize("Music"), FontSize * 0.9f, TEXTALIGN_ML, Soft);
		CardInner.HSplitTop(2.0f * S, nullptr, &CardInner);
		CUIRect CoverRow;
		CardInner.HSplitTop(12.0f * S, &CoverRow, &CardInner);
		CoverRow.VSplitLeft(CoverRow.h, &Cover, &Info);
		CMusicPlayer::SDockInfo DockInfo;
		const bool Playing = GameClient()->m_MusicPlayer.GetDockInfo(DockInfo) && DockInfo.m_Valid;
		if(!Playing || !DockInfo.m_HasArt || !GameClient()->m_MusicPlayer.DrawCoverArt(Cover, 2.0f * S))
		{
			AccentFill(Cover, 2.0f * S, 0.85f);
			Icon(Cover, FontIcon::MUSIC, Cover.h * 0.45f, White);
		}
		Info.VSplitLeft(2.0f * S, nullptr, &Info);
		CUIRect TitleRect, ArtistRect;
		Info.HSplitMid(&TitleRect, &ArtistRect);
		Label(TitleRect, Playing ? DockInfo.m_Title.c_str() : ScLocalize("Nothing playing"), FontSize * 0.9f, TEXTALIGN_BL, White);
		Label(ArtistRect, Playing ? DockInfo.m_Artist.c_str() : "Spotify", FontSize * 0.75f, TEXTALIGN_TL, Faint);
		CardInner.HSplitTop(2.5f * S, nullptr, &CardInner);
		CUIRect Progress;
		CardInner.HSplitTop(std::max(1.0f, 1.0f * S), &Progress, &CardInner);
		Progress.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.18f), IGraphics::CORNER_ALL, Progress.h * 0.5f);
		const float Done = Playing && DockInfo.m_DurationMs > 0 ? std::clamp((float)DockInfo.m_PositionMs / DockInfo.m_DurationMs, 0.0f, 1.0f) : 0.4f;
		const CUIRect ProgressFill = {Progress.x, Progress.y, std::max(Progress.h, Progress.w * Done), Progress.h};
		ProgressFill.Draw(White, IGraphics::CORNER_ALL, Progress.h * 0.5f);
		CardInner.HSplitTop(1.5f * S, nullptr, &CardInner);
		CUIRect Controls, Prev, Play, Next;
		CardInner.HSplitTop(std::min(CardInner.h, 8.0f * S), &Controls, &CardInner);
		Controls.VSplitMid(&Prev, &Next);
		Prev.VSplitRight(Controls.h * 0.5f, &Prev, nullptr);
		Next.VSplitLeft(Controls.h * 0.5f, nullptr, &Next);
		Play = Circle(Controls, Controls.h);
		Prev.VSplitRight(Controls.h * 0.6f, nullptr, &Prev);
		Next.VSplitLeft(Controls.h * 0.6f, &Next, nullptr);
		Play.Draw(White, IGraphics::CORNER_ALL, Play.h * 0.5f);
		Icon(Play, Playing && DockInfo.m_Playing ? FontIcon::PAUSE : FontIcon::PLAY, Play.h * 0.42f, ColorRGBA(0.05f, 0.05f, 0.06f, 1.0f));
		Icon(Prev, FontIcon::BACKWARD_STEP, Controls.h * 0.45f, Soft);
		Icon(Next, FontIcon::FORWARD_STEP, Controls.h * 0.45f, Soft);
		break;
	}
	case UI_PREVIEW_SETTINGS_CLASSIC:
	{
		RenderUiPreviewScene(Area, 0.5f, 0.35f);
		// DDNet's settings: the page with check boxes, the tabs on its right
		const CUIRect Page = R(0.03f, 0.05f, 0.75f, 0.9f);
		Page.Draw(ClassicActive, IGraphics::CORNER_ALL, 3.0f * S);
		const char *apTabs[] = {Localize("Language"), Localize("General"), Localize("Player"), Localize("Tee"), Localize("Appearance"), Localize("Controls"), Localize("Graphics")};
		for(int i = 0; i < (int)std::size(apTabs); i++)
		{
			const CUIRect Tab = R(0.78f, 0.07f + i * 0.123f, 0.19f, 0.105f);
			Tab.Draw(i == 1 ? ClassicActive : ClassicInactive, IGraphics::CORNER_R, 2.5f * S);
			CUIRect TabLabel;
			Tab.VMargin(1.0f * S, &TabLabel);
			Label(TabLabel, apTabs[i], std::min(FontSize * 0.8f, Tab.h * 0.5f), TEXTALIGN_MC, i == 1 ? White : Soft);
		}
		CUIRect Inner, Left, Right;
		Page.Margin(3.5f * S, &Inner);
		Inner.VSplitMid(&Left, &Right, 3.0f * S);
		const auto CheckColumn = [&](CUIRect Column, const char *pTitle, const char **ppRows, int NumRows) {
			CUIRect Title;
			Column.HSplitTop(FontSize * 1.6f, &Title, &Column);
			Label(Title, pTitle, FontSize * 1.05f, TEXTALIGN_ML, White);
			for(int i = 0; i < NumRows; i++)
			{
				CUIRect RowRect;
				Column.HSplitTop(6.4f * S, &RowRect, &Column);
				Column.HSplitTop(0.8f * S, nullptr, &Column);
				CheckRow(RowRect, ppRows[i], i % 3 != 1);
			}
		};
		const char *apDemo[] = {Localize("Auto demos"), Localize("Screenshots"), Localize("Auto statboard")};
		const char *apClient[] = {Localize("Show FPS"), Localize("Dynamic camera"), Localize("Show chat"), Localize("Show HUD"), Localize("Show kill messages")};
		CheckColumn(Left, Localize("Demo"), apDemo, (int)std::size(apDemo));
		CheckColumn(Right, Localize("Client"), apClient, (int)std::size(apClient));
		break;
	}
	case UI_PREVIEW_SETTINGS_WINDOW:
	{
		RenderUiPreviewScene(Area, 0.5f, 0.35f);
		const CUIRect Window = R(0.07f, 0.06f, 0.86f, 0.88f);
		Panel(Window, 6.0f * S);
		CUIRect Inner, Nav, Content;
		Window.Margin(3.0f * S, &Inner);
		Inner.VSplitLeft(Inner.w * 0.3f, &Nav, &Content);
		const CUIRect Divider = {Nav.x + Nav.w + 1.4f * S, Inner.y, std::max(0.5f, 0.3f * S), Inner.h};
		Divider.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.12f), IGraphics::CORNER_NONE, 0.0f);
		Content.VSplitLeft(3.4f * S, nullptr, &Content);
		const char *apIcons[] = {FontIcon::GEAR, FontIcon::USER, FontIcon::SHIRT, FontIcon::BRUSH, FontIcon::KEYBOARD, FontIcon::VOLUME_HIGH, FontIcon::STAR};
		const char *apLabels[] = {Localize("General"), Localize("Player"), Localize("Tee"), Localize("Appearance"), Localize("Controls"), Localize("Sound"), "Cecen"};
		for(int i = 0; i < (int)std::size(apIcons); i++)
		{
			CUIRect RowRect;
			Nav.HSplitTop(7.0f * S, &RowRect, &Nav);
			Nav.HSplitTop(0.8f * S, nullptr, &Nav);
			MenuRow(RowRect, apIcons[i], apLabels[i], i == 6, Soft);
		}
		CUIRect Title, Top, Bottom;
		Content.HSplitTop(FontSize * 1.8f, &Title, &Content);
		Label(Title, ScLocalize("Visuals"), FontSize * 1.25f, TEXTALIGN_ML, White);
		Content.HSplitMid(&Top, &Bottom, 2.0f * S);
		SettingsBlock(Top, ScLocalize("Look"), 3, 0);
		SettingsBlock(Bottom, ScLocalize("Animations"), 3, 3);
		break;
	}
	case UI_PREVIEW_SETTINGS_SIDEBAR:
	{
		RenderUiPreviewScene(Area, 0.5f, 0.35f);
		const CUIRect Sidebar = R(0.03f, 0.05f, 0.29f, 0.9f);
		Panel(Sidebar, 7.0f * S);
		CUIRect Inner;
		Sidebar.Margin(2.6f * S, &Inner);
		CUIRect Search, SearchIcon;
		Inner.HSplitTop(7.0f * S, &Search, &Inner);
		Search.Draw(Row, IGraphics::CORNER_ALL, Search.h * 0.5f);
		Search.VSplitLeft(Search.h * 1.1f, &SearchIcon, &Search);
		Icon(SearchIcon, FontIcon::MAGNIFYING_GLASS, Search.h * 0.42f, Faint);
		Label(Search, Localize("Search"), FontSize * 0.85f, TEXTALIGN_ML, Faint);
		const auto Group = [&](const char *pName) {
			CUIRect GroupRect;
			Inner.HSplitTop(2.0f * S, nullptr, &Inner);
			Inner.HSplitTop(5.0f * S, &GroupRect, &Inner);
			Label(GroupRect, pName, FontSize * 0.7f, TEXTALIGN_ML, Faint);
		};
		const auto Item = [&](const char *pIcon, const char *pText, bool Active) {
			CUIRect RowRect;
			Inner.HSplitTop(6.4f * S, &RowRect, &Inner);
			Inner.HSplitTop(0.5f * S, nullptr, &Inner);
			MenuRow(RowRect, pIcon, pText, Active, Soft);
		};
		Group(ScLocalize("Appearance"));
		Item(FontIcon::BRUSH, ScLocalize("Visuals"), false);
		Item(FontIcon::LAYER_GROUP, ScLocalize("UI"), true);
		Item(FontIcon::SHIRT, ScLocalize("Cosmetics"), false);
		Group(ScLocalize("Play & controls"));
		Item(FontIcon::FLAG_CHECKERED, ScLocalize("Gameplay"), false);
		Item(FontIcon::KEYBOARD, ScLocalize("Inputs"), false);

		const CUIRect ContentRect = R(0.345f, 0.05f, 0.625f, 0.9f);
		Panel(ContentRect, 7.0f * S);
		CUIRect Content, Header, Left, Right;
		ContentRect.Margin(3.0f * S, &Content);
		Content.HSplitTop(13.0f * S, &Header, &Content);
		Header.Draw(Row, IGraphics::CORNER_ALL, 3.5f * S);
		CUIRect HeaderIcon, HeaderTitle, HeaderText;
		Header.VMargin(2.5f * S, &Header);
		Header.VSplitLeft(Header.h * 0.75f, &HeaderIcon, &Header);
		AccentFill(Circle(HeaderIcon, HeaderIcon.w), HeaderIcon.w * 0.5f, 1.0f);
		Icon(Circle(HeaderIcon, HeaderIcon.w), FontIcon::LAYER_GROUP, HeaderIcon.w * 0.45f, White);
		Header.VSplitLeft(2.4f * S, nullptr, &Header);
		Header.HSplitMid(&HeaderTitle, &HeaderText);
		Label(HeaderTitle, ScLocalize("UI"), FontSize * 1.1f, TEXTALIGN_BL, White);
		Label(HeaderText, ScLocalize("Menu style, glass and animations"), FontSize * 0.75f, TEXTALIGN_TL, Faint);
		Content.HSplitTop(2.5f * S, nullptr, &Content);
		Content.VSplitMid(&Left, &Right, 2.5f * S);
		SettingsBlock(Left, ScLocalize("Look"), 4, 0);
		SettingsBlock(Right, ScLocalize("Animations"), 4, 3);
		break;
	}
	case UI_PREVIEW_SETTINGS_TABS:
	{
		RenderUiPreviewScene(Area, 0.5f, 0.35f);
		const CUIRect TabBar = R(0.18f, 0.05f, 0.64f, 0.12f);
		Panel(TabBar, TabBar.h * 0.5f);
		CUIRect Tabs;
		TabBar.Margin(1.2f * S, &Tabs);
		const char *apTabs[] = {Localize("General"), Localize("Controls"), "Cecen", Localize("Sound")};
		const float TabW = Tabs.w / std::size(apTabs);
		for(int i = 0; i < (int)std::size(apTabs); i++)
		{
			const CUIRect Tab = {Tabs.x + i * TabW, Tabs.y, TabW, Tabs.h};
			if(i == 2)
				Tab.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.92f), IGraphics::CORNER_ALL, Tab.h * 0.5f);
			Label(Tab, apTabs[i], std::min(FontSize * 0.85f, Tab.h * 0.55f), TEXTALIGN_MC, i == 2 ? ColorRGBA(0.06f, 0.07f, 0.09f, 1.0f) : Soft);
		}
		const char *apCategories[] = {ScLocalize("Visuals"), ScLocalize("UI"), ScLocalize("Gameplay"), ScLocalize("Inputs"), ScLocalize("Binds")};
		const int NumCategories = (int)std::size(apCategories);
		const CUIRect CategoryRow = R(0.05f, 0.2f, 0.9f, 0.075f);
		const float CategoryGap = 1.5f * S;
		const float CategoryW = (CategoryRow.w - CategoryGap * (NumCategories - 1)) / NumCategories;
		for(int i = 0; i < NumCategories; i++)
		{
			const CUIRect Category = {CategoryRow.x + i * (CategoryW + CategoryGap), CategoryRow.y, CategoryW, CategoryRow.h};
			if(i == 1)
				AccentFill(Category, Category.h * 0.5f, 1.0f);
			else
				Panel(Category, Category.h * 0.5f);
			Label(Category, apCategories[i], std::min(FontSize * 0.8f, Category.h * 0.6f), TEXTALIGN_MC, i == 1 ? White : Soft);
		}
		const CUIRect ContentRect = R(0.05f, 0.32f, 0.9f, 0.63f);
		Panel(ContentRect, 7.0f * S);
		CUIRect Content;
		ContentRect.Margin(3.0f * S, &Content);
		const float ColumnGap = 2.5f * S;
		const float ColumnW = (Content.w - ColumnGap * 2.0f) / 3.0f;
		const char *apTitles[] = {ScLocalize("Look"), ScLocalize("Menus"), ScLocalize("Animations")};
		for(int i = 0; i < 3; i++)
			SettingsBlock(CUIRect{Content.x + i * (ColumnW + ColumnGap), Content.y, ColumnW, Content.h}, apTitles[i], 3, i * 3);
		break;
	}
	case UI_PREVIEW_SETTINGS_RAIL:
	{
		RenderUiPreviewScene(Area, 0.5f, 0.35f);
		// the main menu buttons on top
		const char *apTop[] = {FontIcon::HOUSE, FontIcon::PLAY, FontIcon::CLAPPERBOARD, FontIcon::PEN_TO_SQUARE, FontIcon::GEAR};
		for(int i = 0; i < (int)std::size(apTop); i++)
		{
			const CUIRect Button = R(0.03f + i * 0.11f, 0.05f, 0.1f, 0.08f);
			if(i == 4)
				AccentFill(Button, Button.h * 0.5f, 1.0f);
			else
				Panel(Button, Button.h * 0.5f);
			Icon(Button, apTop[i], Button.h * 0.5f, i == 4 ? White : Soft);
		}
		const CUIRect Main = R(0.03f, 0.16f, 0.74f, 0.8f);
		Panel(Main, 6.0f * S);
		CUIRect Inner, Title, SubNav, Content;
		Main.Margin(3.0f * S, &Inner);
		Inner.HSplitTop(FontSize * 1.8f, &Title, &Inner);
		Label(Title, Localize("Settings"), FontSize * 1.2f, TEXTALIGN_ML, White);
		Inner.VSplitLeft(Inner.w * 0.27f, &SubNav, &Content);
		SubNav.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.2f), IGraphics::CORNER_ALL, 3.0f * S);
		SubNav.Margin(1.5f * S, &SubNav);
		const char *apSub[] = {ScLocalize("Visuals"), ScLocalize("UI"), ScLocalize("Gameplay"), ScLocalize("Inputs"), ScLocalize("Binds"), ScLocalize("Others")};
		for(int i = 0; i < (int)std::size(apSub); i++)
		{
			CUIRect RowRect;
			SubNav.HSplitTop(6.0f * S, &RowRect, &SubNav);
			SubNav.HSplitTop(0.6f * S, nullptr, &SubNav);
			if(i == 1)
				RowRect.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.16f), IGraphics::CORNER_ALL, RowRounding(RowRect));
			CUIRect RowLabel;
			RowRect.VMargin(1.5f * S, &RowLabel);
			Label(RowLabel, apSub[i], std::min(FontSize * 0.8f, RowRect.h * 0.6f), TEXTALIGN_ML, i == 1 ? White : Soft);
		}
		Content.VSplitLeft(2.5f * S, nullptr, &Content);
		CUIRect Header, HeaderIcon;
		Content.HSplitTop(9.0f * S, &Header, &Content);
		Header.Draw(Row, IGraphics::CORNER_ALL, 3.0f * S);
		Header.VSplitLeft(Header.h, &HeaderIcon, &Header);
		const CUIRect IconCircle = Circle(HeaderIcon, HeaderIcon.h * 0.66f);
		AccentFill(IconCircle, IconCircle.h * 0.5f, 1.0f);
		Icon(IconCircle, FontIcon::LAYER_GROUP, IconCircle.h * 0.5f, White);
		Label(Header, ScLocalize("UI"), FontSize, TEXTALIGN_ML, White);
		Content.HSplitTop(2.0f * S, nullptr, &Content);
		for(int i = 0; i < 4 && Content.h > 6.0f * S; i++)
		{
			CUIRect TileRow, Left, Right;
			Content.HSplitTop(7.4f * S, &TileRow, &Content);
			Content.HSplitTop(1.2f * S, nullptr, &Content);
			TileRow.VSplitMid(&Left, &Right, 1.5f * S);
			Left.Draw(Row, IGraphics::CORNER_ALL, 2.0f * S);
			Right.Draw(Row, IGraphics::CORNER_ALL, 2.0f * S);
			Left.VMargin(1.6f * S, &Left);
			Right.VMargin(1.6f * S, &Right);
			SettingRow(Left, apSettingNames[i * 2], (i * 2) % 3 == 2 ? 2 : i % 2);
			SettingRow(Right, apSettingNames[i * 2 + 1], (i * 2 + 1) % 3 == 2 ? 2 : (i + 1) % 2);
		}
		// the settings pages on the right rail
		const CUIRect Rail = R(0.79f, 0.05f, 0.18f, 0.91f);
		Panel(Rail, 6.0f * S);
		CUIRect RailInner;
		Rail.Margin(1.6f * S, &RailInner);
		const char *apRailIcons[] = {FontIcon::GEAR, FontIcon::USER, FontIcon::SHIRT, FontIcon::BRUSH, FontIcon::KEYBOARD, FontIcon::IMAGE, FontIcon::STAR, FontIcon::VOLUME_HIGH, FontIcon::NETWORK_WIRED, FontIcon::FOLDER};
		const float RailRowH = RailInner.h / std::size(apRailIcons);
		for(int i = 0; i < (int)std::size(apRailIcons); i++)
		{
			const CUIRect RowRect = {RailInner.x, RailInner.y + i * RailRowH, RailInner.w, RailRowH - 0.6f * S};
			if(i == 6)
				AccentFill(RowRect, RowRounding(RowRect), 1.0f);
			Icon(RowRect, apRailIcons[i], RowRect.h * 0.5f, i == 6 ? White : Soft);
		}
		break;
	}
	case UI_PREVIEW_BLOCKS_SIDE:
	case UI_PREVIEW_BLOCKS_LAYERED:
	{
		// two blocks of a settings page in the block style: rows with their switches and sliders on the right
		Area.Draw(ColorRGBA(0.09f, 0.094f, 0.12f, 1.0f), IGraphics::CORNER_ALL, 6.0f * S);
		CUIRect Page;
		Area.Margin(4.0f * S, &Page);
		const bool Side = Kind == UI_PREVIEW_BLOCKS_SIDE;
		const ColorRGBA CardColor(1.0f, 1.0f, 1.0f, 0.07f);
		const ColorRGBA Hairline(1.0f, 1.0f, 1.0f, 0.08f);
		const float RowH = 7.2f * S;
		const auto Rows = [&](CUIRect Rect, int NumRows, int First) {
			Rect.VMargin(2.4f * S, &Rect);
			for(int i = 0; i < NumRows; i++)
			{
				CUIRect RowRect;
				Rect.HSplitTop(RowH, &RowRect, &Rect);
				if(i > 0)
					CUIRect{RowRect.x, RowRect.y, RowRect.w, std::max(0.6f, 0.25f * S)}.Draw(Hairline, IGraphics::CORNER_NONE, 0.0f);
				const int Index = (First + i) % (int)std::size(apSettingNames);
				SettingRow(RowRect, apSettingNames[Index], Index % 3 == 2 ? 2 : Index % 2);
			}
		};
		const char *apTitles[] = {ScLocalize("Inputs"), ScLocalize("Snap Tap")};
		const int aNumRows[] = {4, 2};
		for(int b = 0; b < 2; b++)
		{
			const float CardH = aNumRows[b] * RowH + 1.6f * S;
			if(Side)
			{
				CUIRect Block, Gutter, Card;
				Page.HSplitTop(CardH, &Block, &Page);
				Block.VSplitLeft(Block.w * 0.28f, &Gutter, &Card);
				CUIRect Title;
				Gutter.HSplitTop(RowH, &Title, nullptr);
				Label(Title, apTitles[b], FontSize * 1.05f, TEXTALIGN_ML, White);
				Card.Draw(CardColor, IGraphics::CORNER_ALL, 3.0f * S);
				Card.HMargin(0.8f * S, &Card);
				Rows(Card, aNumRows[b], b * 4);
			}
			else
			{
				const float HeaderH = 7.6f * S;
				CUIRect Block, Header, Well;
				Page.HSplitTop(HeaderH + CardH + 1.8f * S, &Block, &Page);
				Block.Draw(CardColor, IGraphics::CORNER_ALL, 4.0f * S);
				Block.HSplitTop(HeaderH, &Header, &Well);
				Header.VMargin(2.4f * S, &Header);
				const float Dot = 1.8f * S;
				CUIRect{Header.x, Header.y + (Header.h - Dot) * 0.5f, Dot, Dot}.Draw(Accent, IGraphics::CORNER_ALL, Dot * 0.5f);
				Header.VSplitLeft(Dot + 1.6f * S, nullptr, &Header);
				Label(Header, apTitles[b], FontSize * 1.05f, TEXTALIGN_ML, White);
				Well.VMargin(1.2f * S, &Well);
				Well.HSplitBottom(1.2f * S, &Well, nullptr);
				Well.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.26f), IGraphics::CORNER_ALL, 3.0f * S);
				Well.HMargin(0.8f * S, &Well);
				Rows(Well, aNumRows[b], b * 4);
			}
			Page.HSplitTop(3.0f * S, nullptr, &Page);
		}
		break;
	}
	default:
		break;
	}
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CMenus::RenderSettingsSixClientUi(CUIRect MainView)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;

	static CScrollRegion s_UiScrollRegion;
	CScrollRegionParams UiScrollParams;
	UiScrollParams.m_ScrollUnit = 60.0f;
	UiScrollParams.m_ScrollbarMargin = 5.0f;
	s_UiScrollRegion.Begin(&MainView, &UiScrollParams);
	MainView.VSplitRight(5.0f, &MainView, nullptr);
	MainView.VSplitLeft(5.0f, nullptr, &MainView);
	const float UiScrollContentX = MainView.x;
	const float UiScrollContentW = MainView.w;

	CUIRect Content, Label, Button, LeftView, RightView, Column;

	// menu layouts: the ESC menu and the settings menu, each picked from a row of previews
	{
		const float CardPreviewHeight = 92.0f;
		const float CardLabelHeight = 18.0f;
		const float CardRowHeight = CardPreviewHeight + CardLabelHeight;
		const bool GlassOn = g_Config.m_ScUiSurfaceStyle == SixClientUiTheme::UI_SURFACE_LIQUID_GLASS || g_Config.m_ScUiLiquidGlass != 0;
		const float GlassExpanded = SC_MODULE_REVEAL(GlassOn, MarginSmall + LineSize, Client()->RenderFrameTime());
		const float StyleBlockHeight = LineSize +
					       5.0f * (MarginSmall * 3.0f + LineSize + CardRowHeight) +
					       MarginSmall + LineSize +
					       4.0f * (MarginSmall + LineSize) + GlassExpanded;

		MainView.HSplitTop(10.0f, nullptr, &MainView);
		CUIRect StyleBlock;
		MainView.HSplitTop(StyleBlockHeight, &StyleBlock, &MainView);
		StyleBlock.VMargin(MarginSmall, &StyleBlock);

		CUIRect StyleBlockBg = StyleBlock;
		StyleBlockBg.w += BlockPadding;
		StyleBlockBg.h += BlockPadding;
		StyleBlockBg.x -= BlockPadding * 0.5f;
		StyleBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&StyleBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScUiStyle, &StyleBlockBg);

		StyleBlock.HSplitTop(LineSize, &Label, &StyleBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("Menu style"), HeadlineFontSize);

		struct SStyleCard
		{
			int m_Preview;
			const char *m_pName;
			int m_Style; // -1: classic layout (sc_ui_style 0)
		};
		// a row of cards; Direct rows set *pStyle to the card's style, the others pick the Cecen UI layout
		const auto DoCardRow = [&](const char *pTitle, const SStyleCard *pCards, int NumCards, int *pStyle, CButtonContainer *pButtons, bool Direct = false, bool ThemePresets = false) {
			StyleBlock.HSplitTop(MarginSmall * 2.0f, nullptr, &StyleBlock);
			CUIRect RowLabel, Row;
			StyleBlock.HSplitTop(LineSize, &RowLabel, &StyleBlock);
			StyleBlock.HSplitTop(MarginSmall, nullptr, &StyleBlock);
			StyleBlock.HSplitTop(CardRowHeight, &Row, &StyleBlock);
			Ui()->DoLabel(&RowLabel, pTitle, 14.0f, TEXTALIGN_ML);

			const float Gap = 10.0f;
			const int NumSlots = std::max(NumCards, 4);
			const float CardWidth = (Row.w - Gap * (NumSlots - 1)) / NumSlots;
			for(int i = 0; i < NumCards; i++)
			{
				const SStyleCard &Card = pCards[i];
				CUIRect Slot = {Row.x + i * (CardWidth + Gap), Row.y, CardWidth, Row.h};
				CUIRect Preview, Name;
				Slot.HSplitTop(CardPreviewHeight, &Preview, &Name);
				const bool Selected = ThemePresets ? ScUiThemeIsPresetActive(gs_aScUiThemePresets[Card.m_Style]) :
						      Direct       ? *pStyle == Card.m_Style :
								     (Card.m_Style < 0 ? g_Config.m_ScUiStyle == 0 : (g_Config.m_ScUiStyle == 1 && *pStyle == Card.m_Style));
				const bool Hovered = Ui()->HotItem() == &pButtons[i];
				if(Ui()->DoButtonLogic(&pButtons[i], Selected, &Preview, BUTTONFLAG_LEFT))
				{
					if(ThemePresets)
						ScUiThemeApplyPreset(gs_aScUiThemePresets[Card.m_Style]);
					else if(Direct)
						*pStyle = Card.m_Style;
					else if(Card.m_Style < 0)
						g_Config.m_ScUiStyle = 0;
					else
					{
						g_Config.m_ScUiStyle = 1;
						*pStyle = Card.m_Style;
					}
				}
				const ColorRGBA Accent = SixClientUiTheme::CecenUiAccent();
				Preview.Draw(Selected ? Accent : ColorRGBA(1.0f, 1.0f, 1.0f, Hovered ? 0.35f : 0.12f), IGraphics::CORNER_ALL, 8.0f);
				CUIRect Inner;
				Preview.Margin(Selected ? 2.0f : 1.0f, &Inner);
				RenderUiStylePreview(Inner, Card.m_Preview);
				TextRender()->TextColor(Selected ? Accent : ColorRGBA(1.0f, 1.0f, 1.0f, Hovered ? 0.9f : 0.65f));
				Ui()->DoLabel(&Name, Card.m_pName, 12.0f, TEXTALIGN_MC);
				TextRender()->TextColor(TextRender()->DefaultTextColor());
			}
		};

		const SStyleCard aEscCards[] = {
			{UI_PREVIEW_ESC_CLASSIC, ScLocalize("Classic"), -1},
			{UI_PREVIEW_ESC_PANEL, ScLocalize("Cecen panel"), 0},
			{UI_PREVIEW_ESC_DOCK, ScLocalize("Glass dock"), 1},
			{UI_PREVIEW_ESC_SIDE, ScLocalize("Side panel"), 2},
		};
		static CButtonContainer s_aEscCardButtons[std::size(aEscCards)];
		DoCardRow(ScLocalize("ESC menu"), aEscCards, (int)std::size(aEscCards), &g_Config.m_ScEscMenuStyle, s_aEscCardButtons);

		const SStyleCard aSettingsCards[] = {
			{UI_PREVIEW_SETTINGS_CLASSIC, ScLocalize("Classic"), -1},
			{UI_PREVIEW_SETTINGS_WINDOW, ScLocalize("Cecen window"), 0},
			{UI_PREVIEW_SETTINGS_SIDEBAR, ScLocalize("Glass sidebar"), 1},
			{UI_PREVIEW_SETTINGS_TABS, ScLocalize("Pill tabs"), 2},
			{UI_PREVIEW_SETTINGS_RAIL, ScLocalize("Right rail"), 3},
		};
		static CButtonContainer s_aSettingsCardButtons[std::size(aSettingsCards)];
		DoCardRow(ScLocalize("Settings menu"), aSettingsCards, (int)std::size(aSettingsCards), &g_Config.m_ScSettingsStyle, s_aSettingsCardButtons);

		const SStyleCard aBlockCards[] = {
			{UI_PREVIEW_BLOCKS_SIDE, ScLocalize("Side title"), SixClientSettingsColumns::BLOCK_STYLE_SIDE},
			{UI_PREVIEW_BLOCKS_LAYERED, ScLocalize("Layered"), SixClientSettingsColumns::BLOCK_STYLE_LAYERED},
		};
		static CButtonContainer s_aBlockCardButtons[std::size(aBlockCards)];
		DoCardRow(ScLocalize("Settings blocks"), aBlockCards, (int)std::size(aBlockCards), &g_Config.m_ScSettingsBlockStyle, s_aBlockCardButtons, true);

		const SStyleCard aSurfaceCards[] = {
			{UI_PREVIEW_SURFACE_FIRST + (int)SixClientUiTheme::UI_SURFACE_MATTE, ScLocalize("Carbon Matte"), SixClientUiTheme::UI_SURFACE_MATTE},
			{UI_PREVIEW_SURFACE_FIRST + (int)SixClientUiTheme::UI_SURFACE_DUOTONE, ScLocalize("Tinted Duotone"), SixClientUiTheme::UI_SURFACE_DUOTONE},
			{UI_PREVIEW_SURFACE_FIRST + (int)SixClientUiTheme::UI_SURFACE_DUALTONE, ScLocalize("Dual-Tone"), SixClientUiTheme::UI_SURFACE_DUALTONE},
			{UI_PREVIEW_SURFACE_FIRST + (int)SixClientUiTheme::UI_SURFACE_OUTLINE, ScLocalize("Crisp Outline"), SixClientUiTheme::UI_SURFACE_OUTLINE},
			{UI_PREVIEW_SURFACE_FIRST + (int)SixClientUiTheme::UI_SURFACE_SOFT, ScLocalize("Soft Slate"), SixClientUiTheme::UI_SURFACE_SOFT},
			{UI_PREVIEW_SURFACE_FIRST + (int)SixClientUiTheme::UI_SURFACE_LIQUID_GLASS, ScLocalize("Liquid Glass"), SixClientUiTheme::UI_SURFACE_LIQUID_GLASS},
		};
		static CButtonContainer s_aSurfaceCardButtons[std::size(aSurfaceCards)];
		DoCardRow(ScLocalize("Surface style"), aSurfaceCards, (int)std::size(aSurfaceCards), &g_Config.m_ScUiSurfaceStyle, s_aSurfaceCardButtons, true);

		SStyleCard aThemeCards[std::size(gs_aScUiThemePresets)];
		for(int i = 0; i < (int)std::size(gs_aScUiThemePresets); i++)
			aThemeCards[i] = {UI_PREVIEW_THEME_FIRST + i, ScLocalize(gs_aScUiThemePresets[i].m_pName), i};
		static CButtonContainer s_aThemeCardButtons[std::size(aThemeCards)];
		DoCardRow(ScLocalize("UI color theme"), aThemeCards, (int)std::size(aThemeCards), &g_Config.m_ScUiThemes, s_aThemeCardButtons, true, true);

		StyleBlock.HSplitTop(MarginSmall, nullptr, &StyleBlock);
		StyleBlock.HSplitTop(LineSize, &Label, &StyleBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("Look"), 16.0f);
		StyleBlock.HSplitTop(MarginSmall, nullptr, &StyleBlock);
		StyleBlock.HSplitTop(LineSize, &Button, &StyleBlock);
		Ui()->DoScrollbarOption(&g_Config.m_ScUiSurfaceOpacity, &g_Config.m_ScUiSurfaceOpacity, &Button, ScLocalize("Surface opacity"), 65, 100, &CUi::ms_LinearScrollbarScale, 0u, "%");
		StyleBlock.HSplitTop(MarginSmall, nullptr, &StyleBlock);
		StyleBlock.HSplitTop(LineSize, &Content, &StyleBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScUiPillButtons, ScLocalize("Pill buttons"), &g_Config.m_ScUiPillButtons, &Content, LineSize);
		StyleBlock.HSplitTop(MarginSmall, nullptr, &StyleBlock);
		StyleBlock.HSplitTop(LineSize, &Content, &StyleBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScModernVoteMenu, ScLocalize("Modern Vote Menu"), &g_Config.m_ScModernVoteMenu, &Content, LineSize);
		StyleBlock.HSplitTop(MarginSmall, nullptr, &StyleBlock);
		StyleBlock.HSplitTop(LineSize, &Content, &StyleBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScUiThemes, ScLocalize("Enable custom UI colors"), &g_Config.m_ScUiThemes, &Content, LineSize);
		if(GlassExpanded > 0.5f)
		{
			CUIRect Visible = StyleBlock;
			Visible.h = GlassExpanded;
			Ui()->ClipEnable(&Visible);
			StyleBlock.HSplitTop(MarginSmall, nullptr, &StyleBlock);
			StyleBlock.HSplitTop(LineSize, &Button, &StyleBlock);
			Ui()->DoScrollbarOption(&g_Config.m_ScUiGlassOpacity, &g_Config.m_ScUiGlassOpacity, &Button, ScLocalize("Glass darkness"), 0, 100, &CUi::ms_LinearScrollbarScale, 0u, "%");
			Ui()->ClipDisable();
		}
	}

	MainView.HSplitTop(MarginBetweenViews, nullptr, &MainView);
	SixClientSettingsColumns::Split(MainView, &LeftView, &RightView, MarginBetweenViews);
	LeftView.VSplitLeft(MarginSmall, nullptr, &LeftView);
	RightView.VSplitRight(MarginSmall, &RightView, nullptr);

	Column = LeftView;
	CUIRect RightColumn = RightView;
	const float LeftColumnStartY = Column.y;
	const float RightColumnStartY = RightColumn.y;

	static CSixClientColumnSplit s_UiColumns;
	s_UiColumns.Begin(7, 4, MarginBetweenViews);
	int VisualsBlockIndex = 0;
	const auto NextVisualsColumn = [&]() -> CUIRect & {
		EndSettingsBlock();
		const bool Left = s_UiColumns.IsLeft(VisualsBlockIndex++);
		CUIRect &Target = Left ? Column : RightColumn;
		if(Target.y > (Left ? LeftColumnStartY : RightColumnStartY))
			Target.HSplitTop(MarginBetweenViews, nullptr, &Target);
		return Target;
	};
	const auto NextVisualsBlock = [&](float Height) {
		CUIRect &Target = NextVisualsColumn();
		const float Shown = BeginSettingsBlock(&s_UiColumns, Height);
		CUIRect Block;
		Target.HSplitTop(Shown, &Block, &Target);
		s_UiColumns.Record(VisualsBlockIndex - 1, Shown);
		return Block;
	};

	const float MediaBackgroundBlockHeight = LineSize + MarginSmall + LineSize + MarginSmall + LineSize + MarginSmall + LineSize + MarginSmall + LineSize + MarginSmall + LineSize;

	CUIRect MediaBackgroundBlock = NextVisualsBlock(MediaBackgroundBlockHeight);

	CUIRect MediaBackgroundBlockBg = MediaBackgroundBlock;
	MediaBackgroundBlockBg.w += BlockPadding;
	MediaBackgroundBlockBg.h += BlockPadding;
	MediaBackgroundBlockBg.x -= BlockPadding * 0.5f;
	MediaBackgroundBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&MediaBackgroundBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScMenuMediaBackground, &MediaBackgroundBlockBg);

	MainView = MediaBackgroundBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	DoSettingsBlockTitle(&Label, ScLocalize("Media Background"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	MainView.HSplitTop(LineSize, &Content, &MainView);
	const bool MenuMediaChanged = DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMenuMediaBackground, ScLocalize("Enable to main menu"), &g_Config.m_ScMenuMediaBackground, &Content, LineSize);

	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	MainView.HSplitTop(LineSize, &Content, &MainView);
	const bool GameMediaChanged = DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScGameMediaBackground, ScLocalize("Enable to game background"), &g_Config.m_ScGameMediaBackground, &Content, LineSize);

	auto ReloadMenuMediaFromConfig = [&]() {
		CMenuMediaBackground &MediaBackground = GameClient()->m_SixClient.MenuMediaBackground();
		const bool MediaStatusInGame = Client()->State() == IClient::STATE_ONLINE || Client()->State() == IClient::STATE_DEMOPLAYBACK;
		if(MediaStatusInGame)
			MediaBackground.ReloadFromConfig(g_Config.m_ScGameMediaBackground, g_Config.m_ScMenuMediaBackgroundPath);
		else
			MediaBackground.ReloadFromConfig(g_Config.m_ScMenuMediaBackground, g_Config.m_ScMenuMediaBackgroundPath);
	};

	if(MenuMediaChanged || GameMediaChanged)
		ReloadMenuMediaFromConfig();

	struct SMenuMediaFileListContext
	{
		std::vector<std::string> *m_pLabels;
		std::vector<std::string> *m_pPaths;
	};

	auto MenuMediaFileListScan = [](const char *pName, int IsDir, int StorageType, void *pUser) {
		(void)StorageType;
		if(IsDir)
			return 0;

		auto *pContext = static_cast<SMenuMediaFileListContext *>(pUser);
		const std::string Ext = MediaDecoder::ExtractExtensionLower(pName);
		const bool SupportedImage = Ext == "png" || Ext == "jpg" || Ext == "jpeg" || Ext == "webp" || Ext == "bmp" || Ext == "avif" || Ext == "gif";
		const bool SupportedVideo = Ext == "mp4" || Ext == "webm" || Ext == "mov" || Ext == "m4v" || Ext == "mkv" || Ext == "avi";
		if(!SupportedImage && !SupportedVideo)
			return 0;

		pContext->m_pLabels->emplace_back(pName);
		pContext->m_pPaths->emplace_back(std::string("667Client/backgrounds/") + pName);
		return 0;
	};

	Storage()->CreateFolder("667Client", IStorage::TYPE_SAVE);
	Storage()->CreateFolder("667Client/backgrounds", IStorage::TYPE_SAVE);

	static std::vector<std::string> s_vMenuMediaFileLabels;
	static std::vector<std::string> s_vMenuMediaFilePaths;
	s_vMenuMediaFileLabels.clear();
	s_vMenuMediaFilePaths.clear();
	SMenuMediaFileListContext MenuMediaContext{&s_vMenuMediaFileLabels, &s_vMenuMediaFilePaths};
	Storage()->ListDirectory(IStorage::TYPE_SAVE, "667Client/backgrounds", MenuMediaFileListScan, &MenuMediaContext);

	std::vector<int> vSortedIndices(s_vMenuMediaFileLabels.size());
	for(size_t i = 0; i < vSortedIndices.size(); ++i)
		vSortedIndices[i] = (int)i;
	std::sort(vSortedIndices.begin(), vSortedIndices.end(), [&](int Left, int Right) {
		return str_comp_nocase(s_vMenuMediaFileLabels[Left].c_str(), s_vMenuMediaFileLabels[Right].c_str()) < 0;
	});

	static std::vector<std::string> s_vMenuMediaDropDownLabels;
	static std::vector<const char *> s_vMenuMediaDropDownLabelPtrs;
	s_vMenuMediaDropDownLabels.clear();
	s_vMenuMediaDropDownLabelPtrs.clear();
	for(int SortedIndex : vSortedIndices)
		s_vMenuMediaDropDownLabels.push_back(s_vMenuMediaFileLabels[SortedIndex]);
	for(const std::string &LabelString : s_vMenuMediaDropDownLabels)
		s_vMenuMediaDropDownLabelPtrs.push_back(LabelString.c_str());

	int SelectedMediaFile = -1;
	for(size_t i = 0; i < vSortedIndices.size(); ++i)
	{
		const int SortedIndex = vSortedIndices[i];
		if(str_comp(g_Config.m_ScMenuMediaBackgroundPath, s_vMenuMediaFilePaths[SortedIndex].c_str()) == 0)
		{
			SelectedMediaFile = (int)i;
			break;
		}
	}

	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	CUIRect MediaPathRow, MediaFileDropDown, MediaReloadButton, MediaFolderButton;
	MainView.HSplitTop(LineSize, &MediaPathRow, &MainView);
	MediaPathRow.VSplitRight(20.0f, &MediaPathRow, &MediaFolderButton);
	MediaPathRow.VSplitRight(MarginSmall, &MediaPathRow, nullptr);
	MediaPathRow.VSplitRight(20.0f, &MediaPathRow, &MediaReloadButton);
	MediaPathRow.VSplitRight(MarginSmall, &MediaPathRow, nullptr);
	MediaFileDropDown = MediaPathRow;

	if(s_vMenuMediaDropDownLabelPtrs.empty())
	{
		static CButtonContainer s_MenuMediaEmptyButton;
		DoButton_Menu(&s_MenuMediaEmptyButton, ScLocalize("No media files in backgrounds folder"), -1, &MediaFileDropDown);
	}
	else
	{
		static CUi::SDropDownState s_MenuMediaFileDropDownState;
		static CScrollRegion s_MenuMediaFileDropDownScrollRegion;
		s_MenuMediaFileDropDownState.m_SelectionPopupContext.m_pScrollRegion = &s_MenuMediaFileDropDownScrollRegion;
		const int NewSelectedMediaFile = Ui()->DoDropDown(&MediaFileDropDown, SelectedMediaFile, s_vMenuMediaDropDownLabelPtrs.data(), s_vMenuMediaDropDownLabelPtrs.size(), s_MenuMediaFileDropDownState);
		if(NewSelectedMediaFile != SelectedMediaFile && NewSelectedMediaFile >= 0 && NewSelectedMediaFile < (int)vSortedIndices.size())
		{
			const int SortedIndex = vSortedIndices[NewSelectedMediaFile];
			str_copy(g_Config.m_ScMenuMediaBackgroundPath, s_vMenuMediaFilePaths[SortedIndex].c_str(), sizeof(g_Config.m_ScMenuMediaBackgroundPath));
			ReloadMenuMediaFromConfig();
		}
	}

	static CButtonContainer s_MenuMediaReloadButton;
	if(Ui()->DoButton_FontIcon(&s_MenuMediaReloadButton, FontIcon::ARROW_ROTATE_RIGHT, 0, &MediaReloadButton, BUTTONFLAG_LEFT))
		ReloadMenuMediaFromConfig();

	static CButtonContainer s_MenuMediaFolderButton;
	if(Ui()->DoButton_FontIcon(&s_MenuMediaFolderButton, FontIcon::FOLDER, 0, &MediaFolderButton, BUTTONFLAG_LEFT))
	{
		Storage()->CreateFolder("667Client", IStorage::TYPE_SAVE);
		Storage()->CreateFolder("667Client/backgrounds", IStorage::TYPE_SAVE);
		char aBuf[IO_MAX_PATH_LENGTH];
		Storage()->GetCompletePath(IStorage::TYPE_SAVE, "667Client/backgrounds", aBuf, sizeof(aBuf));
		Client()->ViewFile(aBuf);
	}

	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	MainView.HSplitTop(LineSize, &Button, &MainView);
	Ui()->DoScrollbarOption(&g_Config.m_ScGameMediaBackgroundOffset, &g_Config.m_ScGameMediaBackgroundOffset, &Button, ScLocalize("Map offset"), 0, 100, &CUi::ms_LinearScrollbarScale, 0u, "%");
	Ui()->DoToolTip(&g_Config.m_ScGameMediaBackgroundOffset, &Button, ScLocalize("0 keeps the image fixed to the screen. Higher values add camera parallax. Move the camera to see the effect."));

	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	MainView.HSplitTop(LineSize, &Button, &MainView);
	const bool MediaStatusInGame = Client()->State() == IClient::STATE_ONLINE || Client()->State() == IClient::STATE_DEMOPLAYBACK;
	const CMenuMediaBackground &MediaStatusSource = GameClient()->m_SixClient.MenuMediaBackground();
	const char *pMediaStatusText = MediaStatusSource.StatusText();
	char aMediaStatusBuf[256];
	if(MediaStatusInGame && MediaStatusSource.IsLoaded() && g_Config.m_ScGameMediaBackground && g_Config.m_ClOverlayEntities == 0)
	{
		str_format(aMediaStatusBuf, sizeof(aMediaStatusBuf), "%s %s", pMediaStatusText, ScLocalize("Hidden: overlay entities is 0."));
		pMediaStatusText = aMediaStatusBuf;
		TextRender()->TextColor(ColorRGBA(1.0f, 0.85f, 0.45f, 1.0f));
	}
	else if(MediaStatusSource.HasError())
		TextRender()->TextColor(ColorRGBA(1.0f, 0.45f, 0.45f, 1.0f));
	else if(MediaStatusSource.IsLoaded())
		TextRender()->TextColor(ColorRGBA(0.55f, 1.0f, 0.55f, 1.0f));
	Ui()->DoLabel(&Button, pMediaStatusText, 11.0f, TEXTALIGN_ML);
	TextRender()->TextColor(TextRender()->DefaultTextColor());

	{
		const bool RainEnabled = g_Config.m_ScMenuRainBackground != 0;
		const float RainExpanded = SC_MODULE_REVEAL(RainEnabled, MarginSmall + LineSize, Client()->RenderFrameTime());
		const float RainBlockHeight = LineSize + MarginSmall + LineSize + RainExpanded + 2.0f * (MarginSmall + LineSize);
		CUIRect RainBlock = NextVisualsBlock(RainBlockHeight);

		CUIRect RainBlockBg = RainBlock;
		RainBlockBg.w += BlockPadding;
		RainBlockBg.h += BlockPadding;
		RainBlockBg.x -= BlockPadding * 0.5f;
		RainBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&RainBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScMenuRainBackground, &RainBlockBg);

		CUIRect RainView = RainBlock;
		CUIRect RainLabel, RainContent;
		RainView.HSplitTop(LineSize, &RainLabel, &RainView);
		DoSettingsBlockTitle(&RainLabel, ScLocalize("Main menu"), HeadlineFontSize);
		RainView.HSplitTop(MarginSmall, nullptr, &RainView);
		RainView.HSplitTop(LineSize, &RainContent, &RainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMenuRainBackground, ScLocalize("Rain and spotlight in main menu"), &g_Config.m_ScMenuRainBackground, &RainContent, LineSize);

		if(RainExpanded > 0.5f)
		{
			CUIRect RainVisible = RainView;
			RainVisible.h = RainExpanded;
			Ui()->ClipEnable(&RainVisible);
			RainView.HSplitTop(MarginSmall, nullptr, &RainView);
			RainView.HSplitTop(LineSize, &RainContent, &RainView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMenuRainTone, ScLocalize("Red tone"), &g_Config.m_ScMenuRainTone, &RainContent, LineSize);
			Ui()->ClipDisable();
		}

		RainView = RainBlock;
		RainView.HSplitBottom(2.0f * (MarginSmall + LineSize), nullptr, &RainView);
		RainView.HSplitTop(MarginSmall, nullptr, &RainView);
		RainView.HSplitTop(LineSize, &RainContent, &RainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScStartMenuTextLogo, ScLocalize("Cecen Client text logo"), &g_Config.m_ScStartMenuTextLogo, &RainContent, LineSize);
		RainView.HSplitTop(MarginSmall, nullptr, &RainView);
		RainView.HSplitTop(LineSize, &RainContent, &RainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScStartMenuMonoImages, ScLocalize("Black and white menu images"), &g_Config.m_ScStartMenuMonoImages, &RainContent, LineSize);
	}

	{
		const float SwitchHeight = 24.0f;
		const float LegacyHintHeight = 28.0f;
		CUIRect CecenUiBlock = NextVisualsBlock(LineSize + MarginSmall + SwitchHeight + MarginSmall + SwitchHeight + MarginSmall + LegacyHintHeight);
		CUIRect CecenUiBlockBg = CecenUiBlock;
		CecenUiBlockBg.w += BlockPadding;
		CecenUiBlockBg.h += BlockPadding;
		CecenUiBlockBg.x -= BlockPadding * 0.5f;
		CecenUiBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&CecenUiBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScChatModernStyle, &CecenUiBlockBg);

		CecenUiBlock.HSplitTop(LineSize, &Label, &CecenUiBlock);
		DoSettingsBlockTitle(&Label, "CECEN", HeadlineFontSize);
		CecenUiBlock.HSplitTop(MarginSmall, nullptr, &CecenUiBlock);

		CUIRect ChatSwitch, OldChatButton, CecenChatButton;
		CecenUiBlock.HSplitTop(SwitchHeight, &ChatSwitch, &CecenUiBlock);
		ChatSwitch.VSplitMid(&OldChatButton, &CecenChatButton);
		static CButtonContainer s_OldChatButton, s_CecenChatButton;
		if(DoButton_Menu(&s_OldChatButton, ScLocalize("Old chat"), g_Config.m_ScChatModernStyle == 0, &OldChatButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
			g_Config.m_ScChatModernStyle = 0;
		if(DoButton_Menu(&s_CecenChatButton, ScLocalize("Cecen chat"), g_Config.m_ScChatModernStyle == 1, &CecenChatButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
			g_Config.m_ScChatModernStyle = 1;
		Ui()->DoToolTip(&s_OldChatButton, &OldChatButton, ScLocalize("The game's classic chat"));
		Ui()->DoToolTip(&s_CecenChatButton, &CecenChatButton, ScLocalize("Chat lines in rounded backgrounds with a colored accent bar"));

		CecenUiBlock.HSplitTop(MarginSmall, nullptr, &CecenUiBlock);
		CUIRect LegacyRow, LegacyButton, RevertButton;
		CecenUiBlock.HSplitTop(SwitchHeight, &LegacyRow, &CecenUiBlock);
		LegacyRow.VSplitMid(&LegacyButton, &RevertButton);
		const bool LegacyActive = g_Config.m_ScLegacyMode != 0;
		static CButtonContainer s_LegacyModeButton, s_LegacyRevertButton;
		if(DoButton_Menu(&s_LegacyModeButton, ScLocalize("Legacy mode"), LegacyActive, &LegacyButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L) && !LegacyActive)
			SetLegacyMode(Console(), Storage(), true);
		if(DoButton_Menu(&s_LegacyRevertButton, ScLocalize("Revert"), 0, &RevertButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R, 5.0f, 0.0f, LegacyActive ? ColorRGBA(1.0f, 1.0f, 1.0f, 0.25f) : ColorRGBA(1.0f, 1.0f, 1.0f, 0.08f)) && LegacyActive)
			SetLegacyMode(Console(), Storage(), false);
		Ui()->DoToolTip(&s_LegacyModeButton, &LegacyButton, ScLocalize("Turn off the Cecen Client features that are on by default"));
		Ui()->DoToolTip(&s_LegacyRevertButton, &RevertButton, ScLocalize("Bring back the features Legacy mode turned off"));

		CecenUiBlock.HSplitTop(MarginSmall, nullptr, &CecenUiBlock);
		CUIRect LegacyHint;
		CecenUiBlock.HSplitTop(LegacyHintHeight, &LegacyHint, &CecenUiBlock);
		SLabelProperties HintProps;
		HintProps.m_MaxWidth = LegacyHint.w;
		HintProps.m_EnableWidthCheck = false; // wrap to a second line instead of shrinking
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
		Ui()->DoLabel(&LegacyHint, LegacyActive ? ScLocalize("Legacy mode is on: the features Cecen Client turns on by default are off, only the settings you changed yourself are used. Revert brings them back.") : ScLocalize("For a plain client: turns off the features Cecen Client turns on by default. Settings you changed yourself stay as they are."), 10.0f, TEXTALIGN_TL, HintProps);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	const float ColorPickerLineSize = 22.0f;
	const float ColorPickerSpacing = 3.5f;

	const bool UiThemesExpanded = g_Config.m_ScUiThemes != 0;
	const float UiThemesBackgroundHeight = MarginSmall + LineSize + (g_Config.m_ScCustomUiBackground ? (ColorPickerSpacing + ColorPickerLineSize) : 0.0f);
	const float UiThemesExportImportHeight = MarginSmall + LineSize;
	float UiThemesCustomHeight = 0.0f;
	if(UiThemesExpanded)
	{
		g_Config.m_ScUiThemeElement = std::clamp(g_Config.m_ScUiThemeElement, 0, SixClientUiTheme::UI_THEME_ELEM_NUM - 1);
		const int Elem = g_Config.m_ScUiThemeElement;
		const int aEnabled[] = {
			g_Config.m_ScCustomUiText, g_Config.m_ScCustomUiCheckbox, g_Config.m_ScCustomUiScrollbar, g_Config.m_ScCustomUiButton,
			g_Config.m_ScCustomUiDropdown, g_Config.m_ScCustomUiEditBox, g_Config.m_ScCustomUiBlock, g_Config.m_ScCustomUiMainPanel,
			g_Config.m_ScCustomUiNavTab, g_Config.m_ScCustomUiBadge, g_Config.m_ScCustomUiBind};
		const int aGradient[] = {
			g_Config.m_ScCustomUiTextGradient, g_Config.m_ScCustomUiCheckboxGradient, g_Config.m_ScCustomUiScrollbarGradient, g_Config.m_ScCustomUiButtonGradient,
			g_Config.m_ScCustomUiDropdownGradient, g_Config.m_ScCustomUiEditBoxGradient, g_Config.m_ScCustomUiBlockGradient, g_Config.m_ScCustomUiMainPanelGradient,
			g_Config.m_ScCustomUiNavTabGradient, g_Config.m_ScCustomUiBadgeGradient, g_Config.m_ScCustomUiBindGradient};
		const int aUseAccent[] = {
			g_Config.m_ScCustomUiTextUseAccent, g_Config.m_ScCustomUiCheckboxUseAccent, g_Config.m_ScCustomUiScrollbarUseAccent, g_Config.m_ScCustomUiButtonUseAccent,
			g_Config.m_ScCustomUiDropdownUseAccent, g_Config.m_ScCustomUiEditBoxUseAccent, g_Config.m_ScCustomUiBlockUseAccent, g_Config.m_ScCustomUiMainPanelUseAccent,
			g_Config.m_ScCustomUiNavTabUseAccent, g_Config.m_ScCustomUiBadgeUseAccent, g_Config.m_ScCustomUiBindUseAccent};
		UiThemesCustomHeight = MarginSmall + LineSize;
		UiThemesCustomHeight += MarginSmall + (aEnabled[Elem] ? ColorPickerLineSize : LineSize);
		if(aEnabled[Elem])
		{
			UiThemesCustomHeight += MarginSmall + (aGradient[Elem] ? ColorPickerLineSize : LineSize);
			if(aGradient[Elem])
				UiThemesCustomHeight += MarginSmall + LineSize;
			UiThemesCustomHeight += MarginSmall + (aUseAccent[Elem] ? ColorPickerLineSize : LineSize);
			if(Elem == SixClientUiTheme::UI_THEME_ELEM_BLOCK || Elem == SixClientUiTheme::UI_THEME_ELEM_PANEL || Elem == SixClientUiTheme::UI_THEME_ELEM_NAV)
				UiThemesCustomHeight += MarginSmall + LineSize;
		}
	}
	const float UiThemesExpandedTargetHeight = UiThemesCustomHeight + UiThemesBackgroundHeight + UiThemesExportImportHeight;
	const float UiThemesExpandedHeight = SC_MODULE_REVEAL(UiThemesExpanded, UiThemesExpandedTargetHeight, Client()->RenderFrameTime());
	const float UiThemesBlockHeight = LineSize + UiThemesExpandedHeight;
	CUIRect UiThemesBlock = NextVisualsBlock(UiThemesBlockHeight);

	CUIRect UiThemesBlockBg = UiThemesBlock;
	UiThemesBlockBg.w += BlockPadding;
	UiThemesBlockBg.h += BlockPadding;
	UiThemesBlockBg.x -= BlockPadding * 0.5f;
	UiThemesBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&UiThemesBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScUiThemes, &UiThemesBlockBg);

	MainView = UiThemesBlock;
	MainView.HSplitTop(LineSize, &Label, &MainView);
	CUIRect UiThemesTitleLabel, UiThemesResetButton;
	Label.VSplitRight(LineSize + 8.0f, &UiThemesTitleLabel, &UiThemesResetButton);
	static CButtonContainer s_UiThemesResetButton;
	const bool UiThemesResetClicked = Ui()->DoButton_FontIcon(&s_UiThemesResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &UiThemesResetButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_UiThemesResetButton, &UiThemesResetButton, ScLocalize("Reset to defaults"));
	if(UiThemesResetClicked)
		ScUiThemeResetDefaults();
	UiThemesTitleLabel.VSplitRight(MarginSmall, &UiThemesTitleLabel, nullptr);
	DoSettingsBlockTitle(&UiThemesTitleLabel, ScLocalize("Custom UI colors"), HeadlineFontSize);

	if(UiThemesExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = UiThemesExpandedHeight;
		Ui()->ClipEnable(&Visible);

		int *apEnable[] = {
			&g_Config.m_ScCustomUiText, &g_Config.m_ScCustomUiCheckbox, &g_Config.m_ScCustomUiScrollbar, &g_Config.m_ScCustomUiButton,
			&g_Config.m_ScCustomUiDropdown, &g_Config.m_ScCustomUiEditBox, &g_Config.m_ScCustomUiBlock, &g_Config.m_ScCustomUiMainPanel,
			&g_Config.m_ScCustomUiNavTab, &g_Config.m_ScCustomUiBadge, &g_Config.m_ScCustomUiBind};
		unsigned *apColor[] = {
			&g_Config.m_ScCustomUiTextColor, &g_Config.m_ScCustomUiCheckboxColor, &g_Config.m_ScCustomUiScrollbarColor, &g_Config.m_ScCustomUiButtonColor,
			&g_Config.m_ScCustomUiDropdownColor, &g_Config.m_ScCustomUiEditBoxColor, &g_Config.m_ScCustomUiBlockColor, &g_Config.m_ScCustomUiMainPanelColor,
			&g_Config.m_ScCustomUiNavTabColor, &g_Config.m_ScCustomUiBadgeColor, &g_Config.m_ScCustomUiBindColor};
		int *apGradient[] = {
			&g_Config.m_ScCustomUiTextGradient, &g_Config.m_ScCustomUiCheckboxGradient, &g_Config.m_ScCustomUiScrollbarGradient, &g_Config.m_ScCustomUiButtonGradient,
			&g_Config.m_ScCustomUiDropdownGradient, &g_Config.m_ScCustomUiEditBoxGradient, &g_Config.m_ScCustomUiBlockGradient, &g_Config.m_ScCustomUiMainPanelGradient,
			&g_Config.m_ScCustomUiNavTabGradient, &g_Config.m_ScCustomUiBadgeGradient, &g_Config.m_ScCustomUiBindGradient};
		unsigned *apGradientColor[] = {
			&g_Config.m_ScCustomUiTextGradientColor, &g_Config.m_ScCustomUiCheckboxGradientColor, &g_Config.m_ScCustomUiScrollbarGradientColor, &g_Config.m_ScCustomUiButtonGradientColor,
			&g_Config.m_ScCustomUiDropdownGradientColor, &g_Config.m_ScCustomUiEditBoxGradientColor, &g_Config.m_ScCustomUiBlockGradientColor, &g_Config.m_ScCustomUiMainPanelGradientColor,
			&g_Config.m_ScCustomUiNavTabGradientColor, &g_Config.m_ScCustomUiBadgeGradientColor, &g_Config.m_ScCustomUiBindGradientColor};
		int *apUseAccent[] = {
			&g_Config.m_ScCustomUiTextUseAccent, &g_Config.m_ScCustomUiCheckboxUseAccent, &g_Config.m_ScCustomUiScrollbarUseAccent, &g_Config.m_ScCustomUiButtonUseAccent,
			&g_Config.m_ScCustomUiDropdownUseAccent, &g_Config.m_ScCustomUiEditBoxUseAccent, &g_Config.m_ScCustomUiBlockUseAccent, &g_Config.m_ScCustomUiMainPanelUseAccent,
			&g_Config.m_ScCustomUiNavTabUseAccent, &g_Config.m_ScCustomUiBadgeUseAccent, &g_Config.m_ScCustomUiBindUseAccent};
		unsigned *apAccentColor[] = {
			&g_Config.m_ScCustomUiTextAccentColor, &g_Config.m_ScCustomUiCheckboxAccentColor, &g_Config.m_ScCustomUiScrollbarAccentColor, &g_Config.m_ScCustomUiButtonAccentColor,
			&g_Config.m_ScCustomUiDropdownAccentColor, &g_Config.m_ScCustomUiEditBoxAccentColor, &g_Config.m_ScCustomUiBlockAccentColor, &g_Config.m_ScCustomUiMainPanelAccentColor,
			&g_Config.m_ScCustomUiNavTabAccentColor, &g_Config.m_ScCustomUiBadgeAccentColor, &g_Config.m_ScCustomUiBindAccentColor};
		const ColorRGBA aDefaults[] = {
			ColorRGBA(1, 1, 1, 1), ColorRGBA(1, 1, 1, 1), ColorRGBA(1, 1, 1, 1), ColorRGBA(1, 1, 1, 1),
			ColorRGBA(1, 1, 1, 1), ColorRGBA(1, 1, 1, 1), ColorRGBA(0, 0, 0, 1), ColorRGBA(0, 0, 0, 1),
			ColorRGBA(0, 0, 0, 1), ColorRGBA(1, 1, 1, 1), ColorRGBA(1, 1, 1, 1)};

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		const char *apUiThemeElements[] = {
			ScLocalize("Text"), ScLocalize("Checkbox"), ScLocalize("Scrollbar"), ScLocalize("Button"), ScLocalize("Droplist"),
			ScLocalize("Input field"), ScLocalize("Function block"), ScLocalize("UI background"), ScLocalize("Settings tabs"),
			ScLocalize("Badge"), ScLocalize("Binds")};
		static CUi::SDropDownState s_UiThemeElementDropDownState;
		static CScrollRegion s_UiThemeElementDropDownScrollRegion;
		s_UiThemeElementDropDownState.m_SelectionPopupContext.m_pScrollRegion = &s_UiThemeElementDropDownScrollRegion;
		g_Config.m_ScUiThemeElement = Ui()->DoDropDown(&Content, g_Config.m_ScUiThemeElement, apUiThemeElements, (int)std::size(apUiThemeElements), s_UiThemeElementDropDownState);
		g_Config.m_ScUiThemeElement = std::clamp(g_Config.m_ScUiThemeElement, 0, SixClientUiTheme::UI_THEME_ELEM_NUM - 1);
		const int Elem = g_Config.m_ScUiThemeElement;

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		{
			const float EnableRowH = *apEnable[Elem] ? ColorPickerLineSize : LineSize;
			MainView.HSplitTop(EnableRowH, &Content, &MainView);
			CUIRect CheckArea, ColorPicker;
			Content.VSplitRight(*apEnable[Elem] ? ColorPickerLineSize : 0.0f, &CheckArea, &ColorPicker);
			CUIRect CheckLine = CheckArea;
			CheckLine.HMargin((CheckArea.h - LineSize) * 0.5f, &CheckLine);
			DoButton_CheckBoxAutoVMarginAndSet(apEnable[Elem], (*(apEnable[Elem]) ? ScLocalize("Enabled") : ScLocalize("Disabled")), apEnable[Elem], &CheckLine, LineSize);
			if(*apEnable[Elem])
			{
				DoButton_ColorPicker(&ColorPicker, apColor[Elem], true, aDefaults[Elem], true);
				SixClientSettingsSearch::DrawItemHighlight(apColor[Elem], &ColorPicker);
			}
		}

		if(*apEnable[Elem])
		{
			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			{
				const float GradientRowH = *apGradient[Elem] ? ColorPickerLineSize : LineSize;
				MainView.HSplitTop(GradientRowH, &Content, &MainView);
				CUIRect CheckArea, GradientPicker;
				Content.VSplitRight(*apGradient[Elem] ? ColorPickerLineSize : 0.0f, &CheckArea, &GradientPicker);
				CUIRect CheckLine = CheckArea;
				CheckLine.HMargin((CheckArea.h - LineSize) * 0.5f, &CheckLine);
				const int PrevGradient = *apGradient[Elem];
				DoButton_CheckBoxAutoVMarginAndSet(apGradient[Elem], ScLocalize("Gradient"), apGradient[Elem], &CheckLine, LineSize);
				if(PrevGradient == 0 && *apGradient[Elem] != 0)
					*apGradientColor[Elem] = SixClientUiTheme::DarkenConfigColor(*apColor[Elem]);
				if(*apGradient[Elem])
				{
					DoButton_ColorPicker(&GradientPicker, apGradientColor[Elem], true, aDefaults[Elem], true);
					SixClientSettingsSearch::DrawItemHighlight(apGradientColor[Elem], &GradientPicker);
				}
			}

			if(*apGradient[Elem])
			{
				MainView.HSplitTop(MarginSmall, nullptr, &MainView);
				MainView.HSplitTop(LineSize, &Button, &MainView);
				Ui()->DoScrollbarOption(&g_Config.m_ScCustomUiGradientAnimateSpeed, &g_Config.m_ScCustomUiGradientAnimateSpeed, &Button, ScLocalize("Animate speed"), 0, 100, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");
			}

			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			{
				const float AccentRowH = *apUseAccent[Elem] ? ColorPickerLineSize : LineSize;
				MainView.HSplitTop(AccentRowH, &Content, &MainView);
				CUIRect CheckArea, AccentPicker;
				Content.VSplitRight(*apUseAccent[Elem] ? ColorPickerLineSize : 0.0f, &CheckArea, &AccentPicker);
				CUIRect CheckLine = CheckArea;
				CheckLine.HMargin((CheckArea.h - LineSize) * 0.5f, &CheckLine);
				DoButton_CheckBoxAutoVMarginAndSet(apUseAccent[Elem], ScLocalize("Accent"), apUseAccent[Elem], &CheckLine, LineSize);
				if(*apUseAccent[Elem])
				{
					DoButton_ColorPicker(&AccentPicker, apAccentColor[Elem], true, aDefaults[Elem], true);
					SixClientSettingsSearch::DrawItemHighlight(apAccentColor[Elem], &AccentPicker);
				}
			}

			if(Elem == SixClientUiTheme::UI_THEME_ELEM_BLOCK)
			{
				MainView.HSplitTop(MarginSmall, nullptr, &MainView);
				MainView.HSplitTop(LineSize, &Button, &MainView);
				Ui()->DoScrollbarOption(&g_Config.m_ScCustomUiBlockOpacity, &g_Config.m_ScCustomUiBlockOpacity, &Button, ScLocalize("Opacity"), 0, 100, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");
			}
			else if(Elem == SixClientUiTheme::UI_THEME_ELEM_PANEL)
			{
				MainView.HSplitTop(MarginSmall, nullptr, &MainView);
				MainView.HSplitTop(LineSize, &Button, &MainView);
				Ui()->DoScrollbarOption(&g_Config.m_ScCustomUiMainPanelOpacity, &g_Config.m_ScCustomUiMainPanelOpacity, &Button, ScLocalize("Opacity"), 0, 100, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");
			}
			else if(Elem == SixClientUiTheme::UI_THEME_ELEM_NAV)
			{
				MainView.HSplitTop(MarginSmall, nullptr, &MainView);
				MainView.HSplitTop(LineSize, &Button, &MainView);
				Ui()->DoScrollbarOption(&g_Config.m_ScCustomUiNavTabOpacity, &g_Config.m_ScCustomUiNavTabOpacity, &Button, ScLocalize("Opacity"), 0, 100, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");
			}
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		static char s_aSavedMenuMap[sizeof(g_Config.m_ClMenuMap)] = "";
		static bool s_HasSavedMenuMap = false;
		const int PrevBackground = g_Config.m_ScCustomUiBackground;
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCustomUiBackground, ScLocalize("Enable colorable background"), &g_Config.m_ScCustomUiBackground, &Content, LineSize);
		if(PrevBackground == 0 && g_Config.m_ScCustomUiBackground != 0)
		{
			str_copy(s_aSavedMenuMap, g_Config.m_ClMenuMap);
			s_HasSavedMenuMap = true;
			str_copy(g_Config.m_ClMenuMap, "");
			GameClient()->m_MenuBackground.LoadMenuBackground(false, false);
		}
		if(PrevBackground != 0 && g_Config.m_ScCustomUiBackground == 0)
		{
			if(s_HasSavedMenuMap)
			{
				str_copy(g_Config.m_ClMenuMap, s_aSavedMenuMap);
				s_HasSavedMenuMap = false;
			}
			GameClient()->m_MenuBackground.LoadMenuBackground();
		}
		if(g_Config.m_ScCustomUiBackground)
		{
			MainView.HSplitTop(ColorPickerSpacing, nullptr, &MainView);
			static CButtonContainer s_BackgroundColorResetId;
			DoLine_ColorPicker(&s_BackgroundColorResetId, ColorPickerLineSize, 13.0f, 0.0f, &MainView, ScLocalize("Background color"), &g_Config.m_UiColor, color_cast<ColorRGBA>(ColorHSLA(0xE4A046AFU, true)), false, nullptr, true);
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		CUIRect ExportButton, ImportButton;
		Button.VSplitMid(&ExportButton, &ImportButton, MarginSmall);
		static CButtonContainer s_UiThemeExportButton;
		static CButtonContainer s_UiThemeImportButton;
		static int64_t s_UiThemeExportFeedbackTime = 0;
		static int64_t s_UiThemeImportFeedbackTime = 0;
		const int64_t Now = time_get();
		const int64_t FeedbackDuration = time_freq();
		const char *pExportLabel = (s_UiThemeExportFeedbackTime != 0 && Now - s_UiThemeExportFeedbackTime < FeedbackDuration) ? ScLocalize("Exported!") : ScLocalize("Export");
		const char *pImportLabel = (s_UiThemeImportFeedbackTime != 0 && Now - s_UiThemeImportFeedbackTime < FeedbackDuration) ? ScLocalize("Imported!") : ScLocalize("Import");
		if(DoButton_Menu(&s_UiThemeExportButton, pExportLabel, 0, &ExportButton, BUTTONFLAG_LEFT))
		{
			char aBuf[4096];
			aBuf[0] = '\0';
			auto AppendLine = [&](const char *pLine) {
				str_append(aBuf, pLine, sizeof(aBuf));
				str_append(aBuf, "\n", sizeof(aBuf));
			};
			auto AppendElem = [&](const char *pName, int Enable, unsigned Color, int Gradient, unsigned GradientColor, int Accent, unsigned AccentColor, int Opacity = -1) {
				char aLine[256];
				if(Opacity >= 0)
					str_format(aLine, sizeof(aLine), "%s enable=%d color=$%08X gradient=%d gradient_color=$%08X accent=%d accent_color=$%08X opacity=%d", pName, Enable, Color, Gradient, GradientColor, Accent, AccentColor, Opacity);
				else
					str_format(aLine, sizeof(aLine), "%s enable=%d color=$%08X gradient=%d gradient_color=$%08X accent=%d accent_color=$%08X", pName, Enable, Color, Gradient, GradientColor, Accent, AccentColor);
				AppendLine(aLine);
			};
			AppendLine("SC_UI_THEME_EXPORT v1");
			{
				char aLine[128];
				str_format(aLine, sizeof(aLine), "animate_speed=%d", g_Config.m_ScCustomUiGradientAnimateSpeed);
				AppendLine(aLine);
				str_format(aLine, sizeof(aLine), "background=%d", g_Config.m_ScCustomUiBackground);
				AppendLine(aLine);
				str_format(aLine, sizeof(aLine), "ui_color=$%08X", g_Config.m_UiColor);
				AppendLine(aLine);
			}
			AppendElem("text", g_Config.m_ScCustomUiText, g_Config.m_ScCustomUiTextColor, g_Config.m_ScCustomUiTextGradient, g_Config.m_ScCustomUiTextGradientColor, g_Config.m_ScCustomUiTextUseAccent, g_Config.m_ScCustomUiTextAccentColor);
			AppendElem("checkbox", g_Config.m_ScCustomUiCheckbox, g_Config.m_ScCustomUiCheckboxColor, g_Config.m_ScCustomUiCheckboxGradient, g_Config.m_ScCustomUiCheckboxGradientColor, g_Config.m_ScCustomUiCheckboxUseAccent, g_Config.m_ScCustomUiCheckboxAccentColor);
			AppendElem("scrollbar", g_Config.m_ScCustomUiScrollbar, g_Config.m_ScCustomUiScrollbarColor, g_Config.m_ScCustomUiScrollbarGradient, g_Config.m_ScCustomUiScrollbarGradientColor, g_Config.m_ScCustomUiScrollbarUseAccent, g_Config.m_ScCustomUiScrollbarAccentColor);
			AppendElem("button", g_Config.m_ScCustomUiButton, g_Config.m_ScCustomUiButtonColor, g_Config.m_ScCustomUiButtonGradient, g_Config.m_ScCustomUiButtonGradientColor, g_Config.m_ScCustomUiButtonUseAccent, g_Config.m_ScCustomUiButtonAccentColor);
			AppendElem("droplist", g_Config.m_ScCustomUiDropdown, g_Config.m_ScCustomUiDropdownColor, g_Config.m_ScCustomUiDropdownGradient, g_Config.m_ScCustomUiDropdownGradientColor, g_Config.m_ScCustomUiDropdownUseAccent, g_Config.m_ScCustomUiDropdownAccentColor);
			AppendElem("input", g_Config.m_ScCustomUiEditBox, g_Config.m_ScCustomUiEditBoxColor, g_Config.m_ScCustomUiEditBoxGradient, g_Config.m_ScCustomUiEditBoxGradientColor, g_Config.m_ScCustomUiEditBoxUseAccent, g_Config.m_ScCustomUiEditBoxAccentColor);
			AppendElem("block", g_Config.m_ScCustomUiBlock, g_Config.m_ScCustomUiBlockColor, g_Config.m_ScCustomUiBlockGradient, g_Config.m_ScCustomUiBlockGradientColor, g_Config.m_ScCustomUiBlockUseAccent, g_Config.m_ScCustomUiBlockAccentColor, g_Config.m_ScCustomUiBlockOpacity);
			AppendElem("panel", g_Config.m_ScCustomUiMainPanel, g_Config.m_ScCustomUiMainPanelColor, g_Config.m_ScCustomUiMainPanelGradient, g_Config.m_ScCustomUiMainPanelGradientColor, g_Config.m_ScCustomUiMainPanelUseAccent, g_Config.m_ScCustomUiMainPanelAccentColor, g_Config.m_ScCustomUiMainPanelOpacity);
			AppendElem("nav", g_Config.m_ScCustomUiNavTab, g_Config.m_ScCustomUiNavTabColor, g_Config.m_ScCustomUiNavTabGradient, g_Config.m_ScCustomUiNavTabGradientColor, g_Config.m_ScCustomUiNavTabUseAccent, g_Config.m_ScCustomUiNavTabAccentColor, g_Config.m_ScCustomUiNavTabOpacity);
			AppendElem("badge", g_Config.m_ScCustomUiBadge, g_Config.m_ScCustomUiBadgeColor, g_Config.m_ScCustomUiBadgeGradient, g_Config.m_ScCustomUiBadgeGradientColor, g_Config.m_ScCustomUiBadgeUseAccent, g_Config.m_ScCustomUiBadgeAccentColor);
			AppendElem("binds", g_Config.m_ScCustomUiBind, g_Config.m_ScCustomUiBindColor, g_Config.m_ScCustomUiBindGradient, g_Config.m_ScCustomUiBindGradientColor, g_Config.m_ScCustomUiBindUseAccent, g_Config.m_ScCustomUiBindAccentColor);
			Input()->SetClipboardText(aBuf);
			s_UiThemeExportFeedbackTime = Now;
		}
		Ui()->DoToolTip(&s_UiThemeExportButton, &ExportButton, ScLocalize("Copy theme to clipboard"));
		if(DoButton_Menu(&s_UiThemeImportButton, pImportLabel, 0, &ImportButton, BUTTONFLAG_LEFT))
		{
			const std::string Clipboard = Input()->GetClipboardText();
			if(ScUiThemeImportFromText(Clipboard.c_str()))
			{
				if(g_Config.m_ScCustomUiBackground)
				{
					str_copy(g_Config.m_ClMenuMap, "");
					GameClient()->m_MenuBackground.LoadMenuBackground(false, false);
				}
				s_UiThemeImportFeedbackTime = Now;
			}
		}
		Ui()->DoToolTip(&s_UiThemeImportButton, &ImportButton, ScLocalize("Paste theme from clipboard"));

		Ui()->ClipDisable();
	}

	const bool AnimationsExpanded = g_Config.m_ScAnimations != 0;
	const float AnimationsExpandedTargetHeight = 6.0f * (MarginSmall + LineSize);
	const float AnimationsExpandedHeight = SC_MODULE_REVEAL(AnimationsExpanded, AnimationsExpandedTargetHeight, Client()->RenderFrameTime());
	const float AnimationsBlockHeight = LineSize + MarginSmall + LineSize + AnimationsExpandedHeight;

	CUIRect AnimationsBlock = NextVisualsBlock(AnimationsBlockHeight);

	CUIRect AnimationsBlockBg = AnimationsBlock;
	AnimationsBlockBg.w += BlockPadding;
	AnimationsBlockBg.h += BlockPadding;
	AnimationsBlockBg.x -= BlockPadding * 0.5f;
	AnimationsBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&AnimationsBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScAnimations, &AnimationsBlockBg);

	MainView = AnimationsBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	CUIRect AnimationsTitleLabel, AnimationsResetButton;
	Label.VSplitRight(LineSize + 8.0f, &AnimationsTitleLabel, &AnimationsResetButton);
	static CButtonContainer s_AnimationsResetButton;
	const bool AnimationsResetClicked = Ui()->DoButton_FontIcon(&s_AnimationsResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &AnimationsResetButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_AnimationsResetButton, &AnimationsResetButton, ScLocalize("Reset to defaults"));
	if(AnimationsResetClicked)
	{
		g_Config.m_ScAnimations = DefaultConfig::ScAnimations;
		g_Config.m_ScModuleUiRevealAnimation = DefaultConfig::ScModuleUiRevealAnimation;
		g_Config.m_ScModuleUiRevealAnimationMs = DefaultConfig::ScModuleUiRevealAnimationMs;
		g_Config.m_ScKillfeedAnimation = DefaultConfig::ScKillfeedAnimation;
		g_Config.m_ScKillfeedAnimationMs = DefaultConfig::ScKillfeedAnimationMs;
		g_Config.m_ScChatAnimationType = DefaultConfig::ScChatAnimationType;
		g_Config.m_ScMainMenuAnimation = DefaultConfig::ScMainMenuAnimation;
		g_Config.m_ScMainMenuAnimationSpeed = DefaultConfig::ScMainMenuAnimationSpeed;
	}
	DoSettingsBlockTitle(&AnimationsTitleLabel, ScLocalize("Animations"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	MainView.HSplitTop(LineSize, &Content, &MainView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScAnimations, ScLocalize("Enable animations"), &g_Config.m_ScAnimations, &Content, LineSize);

	if(AnimationsExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = AnimationsExpandedHeight;
		Ui()->ClipEnable(&Visible);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScModuleUiRevealAnimation, ScLocalize("Settings animation"), &g_Config.m_ScModuleUiRevealAnimation, &Content, LineSize);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScModuleUiRevealAnimationMs, &g_Config.m_ScModuleUiRevealAnimationMs, &Button, ScLocalize("Settings (ms)"), 1, 500);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScKillfeedAnimation, ScLocalize("Killfeed animation"), &g_Config.m_ScKillfeedAnimation, &Content, LineSize);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScKillfeedAnimationMs, &g_Config.m_ScKillfeedAnimationMs, &Button, ScLocalize("Killfeed (ms)"), 1, 500);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMainMenuAnimation, ScLocalize("Main menu animation"), &g_Config.m_ScMainMenuAnimation, &Content, LineSize);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScMainMenuAnimationSpeed, &g_Config.m_ScMainMenuAnimationSpeed, &Button, ScLocalize("Main menu speed"), 1, 50);

		Ui()->ClipDisable();
	}

	// music player, moved here from Visuals
	const auto DoHighFpsIntakeTooltip = [&](const void *pId, const CUIRect &Row) {
		Ui()->DoToolTip(pId, &Row, ScLocalize("high fps intake"));
		Ui()->Tooltips()->SetFadeTime(pId, 0.0f);
		Ui()->Tooltips()->SetTextColor(pId, ColorRGBA(1.0f, 0.55f, 0.16f, 1.0f));
	};

	const float MusicPlayerColorPickerLineSize = 22.0f;
	const float MusicPlayerColorPickerLabelSize = 12.0f;
	const float MusicPlayerColorPickerSpacing = 3.5f;
	const bool MusicPlayerEnabled = g_Config.m_ScMusicPlayer != 0;
	const bool MusicPlayerShowStaticColor = MusicPlayerEnabled && g_Config.m_ScMusicPlayerColorMode == 0;
	const bool MusicPlayerShowLyrics = MusicPlayerEnabled && g_Config.m_ScMusicPlayerShowLyrics != 0;
	const float MusicPlayerBaseRows = 6.0f;
	const float MusicPlayerPreviewHeight = 84.0f;
	// direction and columns shape bars, spectrum and dots; rounding only bars and dots
	const int MusicPlayerVisualizerStyle = std::clamp(g_Config.m_ScMusicPlayerVisualizerStyle, 0, 4);
	const bool MusicPlayerShapedVisualizer = MusicPlayerVisualizerStyle >= 1 && MusicPlayerVisualizerStyle <= 3;
	const int MusicPlayerShapeRows = MusicPlayerShapedVisualizer ? (MusicPlayerVisualizerStyle == 2 ? 2 : 3) : 0;
	const float MusicPlayerShapeHeight = SC_MODULE_REVEAL(MusicPlayerShapedVisualizer, (MarginSmall + LineSize) * MusicPlayerShapeRows, Client()->RenderFrameTime());
	const float MusicPlayerLyricsTargetHeight = MarginSmall + LineSize;
	const float MusicPlayerLyricsExpandedHeight = SC_MODULE_REVEAL(MusicPlayerShowLyrics, MusicPlayerLyricsTargetHeight, Client()->RenderFrameTime());
	const float MusicPlayerExpandedTargetHeight =
		MarginSmall + MusicPlayerPreviewHeight +
		(MarginSmall + LineSize) * MusicPlayerBaseRows + MusicPlayerShapeHeight +
		(MusicPlayerShowStaticColor ? MusicPlayerColorPickerSpacing + MusicPlayerColorPickerLineSize : 0.0f) +
		MusicPlayerLyricsExpandedHeight;
	const float MusicPlayerExpandedHeight = SC_MODULE_REVEAL(MusicPlayerEnabled, MusicPlayerExpandedTargetHeight, Client()->RenderFrameTime());
	const float MusicPlayerContentHeight = LineSize + MarginSmall + LineSize + MusicPlayerExpandedHeight;

	CUIRect MusicPlayerBlock = NextVisualsBlock(MusicPlayerContentHeight);

	CUIRect MusicPlayerBlockBg = MusicPlayerBlock;
	MusicPlayerBlockBg.w += BlockPadding;
	MusicPlayerBlockBg.h += BlockPadding;
	MusicPlayerBlockBg.x -= BlockPadding * 0.5f;
	MusicPlayerBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&MusicPlayerBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScMusicPlayer, &MusicPlayerBlockBg);

	MainView = MusicPlayerBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	CUIRect MusicPlayerTitleLabel, MusicPlayerHudEditorButton, MusicPlayerResetButton;
	Label.VSplitRight(LineSize + 8.0f, &Label, &MusicPlayerResetButton);
	Label.VSplitRight(MarginSmall, &Label, nullptr);
	Label.VSplitRight(LineSize + 8.0f, &MusicPlayerTitleLabel, &MusicPlayerHudEditorButton);
	static CButtonContainer s_MusicPlayerResetButton;
	if(Ui()->DoButton_FontIcon(&s_MusicPlayerResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &MusicPlayerResetButton, BUTTONFLAG_LEFT))
	{
		g_Config.m_ScMusicPlayerStyle = DefaultConfig::ScMusicPlayerStyle;
		g_Config.m_ScMusicPlayerColorMode = DefaultConfig::ScMusicPlayerColorMode;
		g_Config.m_ScMusicPlayerStaticColor = DefaultConfig::ScMusicPlayerStaticColor;
		g_Config.m_ScMusicPlayerTextScale = DefaultConfig::ScMusicPlayerTextScale;
		g_Config.m_ScMusicPlayerVisualizerStyle = DefaultConfig::ScMusicPlayerVisualizerStyle;
		g_Config.m_ScMusicPlayerVisualizerMode = DefaultConfig::ScMusicPlayerVisualizerMode;
		g_Config.m_ScMusicPlayerVisualizerRounding = DefaultConfig::ScMusicPlayerVisualizerRounding;
		g_Config.m_ScMusicPlayerVisualizerColumns = DefaultConfig::ScMusicPlayerVisualizerColumns;
		g_Config.m_ScMusicPlayerShowLyrics = DefaultConfig::ScMusicPlayerShowLyrics;
		g_Config.m_ScMusicPlayerShowCurrentTime = DefaultConfig::ScMusicPlayerShowCurrentTime;
		g_Config.m_ScMusicDock = DefaultConfig::ScMusicDock;
	}
	Ui()->DoToolTip(&s_MusicPlayerResetButton, &MusicPlayerResetButton, ScLocalize("Reset to defaults"));
	static CButtonContainer s_MusicPlayerHudEditorButton;
	const bool MusicPlayerCanOpenHudEditor = Client()->State() == IClient::STATE_ONLINE || Client()->State() == IClient::STATE_DEMOPLAYBACK;
	const bool MusicPlayerHudEditorClicked = Ui()->DoButton_FontIcon(&s_MusicPlayerHudEditorButton, FontIcon::UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, MusicPlayerCanOpenHudEditor ? 0 : -1, &MusicPlayerHudEditorButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_MusicPlayerHudEditorButton, &MusicPlayerHudEditorButton, MusicPlayerCanOpenHudEditor ? ScLocalize("Open in HUD editor") : ScLocalize("Join a game first"));
	Ui()->Tooltips()->SetFadeTime(&s_MusicPlayerHudEditorButton, 0.0f);
	if(MusicPlayerHudEditorClicked && MusicPlayerCanOpenHudEditor)
	{
		SetActive(false);
		GameClient()->m_HudEditor.Activate();
	}
	DoSettingsBlockTitle(&MusicPlayerTitleLabel, ScLocalize("Music Player"), HeadlineFontSize);

	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	MainView.HSplitTop(LineSize, &Content, &MainView);
	const CUIRect MusicPlayerEnableRow = Content;
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMusicPlayer, ScLocalize("Enable music player"), &g_Config.m_ScMusicPlayer, &Content, LineSize);
	DoHighFpsIntakeTooltip(&g_Config.m_ScMusicPlayer, MusicPlayerEnableRow);

	if(MusicPlayerExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = MusicPlayerExpandedHeight;
		Ui()->ClipEnable(&Visible);

		// the player as it looks in game, drawn by the HUD code with these settings
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		CUIRect MusicPlayerPreview;
		MainView.HSplitTop(MusicPlayerPreviewHeight, &MusicPlayerPreview, &MainView);
		RenderUiPreviewScene(MusicPlayerPreview, 0.12f, 0.12f);
		CUIRect MusicPlayerPreviewSky = MusicPlayerPreview;
		MusicPlayerPreviewSky.h *= 0.8f;
		GameClient()->m_MusicPlayer.RenderSettingsPreview(MusicPlayerPreviewSky);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);

		{
			MainView.HSplitTop(LineSize, &Button, &MainView);
			CUIRect MusicPlayerStyleLabel, MusicPlayerNormalButton, MusicPlayerCardButton;
			Button.VSplitLeft(150.0f, &MusicPlayerStyleLabel, &Button);
			Ui()->DoLabel(&MusicPlayerStyleLabel, ScLocalize("Style"), 14.0f, TEXTALIGN_ML);
			Button.VSplitMid(&MusicPlayerNormalButton, &MusicPlayerCardButton, 2.0f);
			static CButtonContainer s_MusicPlayerStyleNormal;
			static CButtonContainer s_MusicPlayerStyleCard;
			if(DoButton_Menu(&s_MusicPlayerStyleNormal, ScLocalize("Normal"), g_Config.m_ScMusicPlayerStyle == 0, &MusicPlayerNormalButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
				g_Config.m_ScMusicPlayerStyle = 0;
			if(DoButton_Menu(&s_MusicPlayerStyleCard, ScLocalize("Card"), g_Config.m_ScMusicPlayerStyle == 1, &MusicPlayerCardButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
				g_Config.m_ScMusicPlayerStyle = 1;
			Ui()->DoToolTip(&s_MusicPlayerStyleCard, &MusicPlayerCardButton, ScLocalize("A card with the cover, title, artist and progress in the top right corner"));
			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		}

		MainView.HSplitTop(LineSize, &Button, &MainView);
		CUIRect MusicPlayerColorModeLabel, MusicPlayerColorModeSelect;
		Button.VSplitLeft(150.0f, &MusicPlayerColorModeLabel, &MusicPlayerColorModeSelect);
		Ui()->DoLabel(&MusicPlayerColorModeLabel, ScLocalize("Color mode"), 14.0f, TEXTALIGN_ML);
		static CUi::SDropDownState s_MusicPlayerColorModeState;
		static CScrollRegion s_MusicPlayerColorModeScrollRegion;
		s_MusicPlayerColorModeState.m_SelectionPopupContext.m_pScrollRegion = &s_MusicPlayerColorModeScrollRegion;
		const char *apMusicPlayerColorModes[2] = {
			ScLocalize("Static"),
			ScLocalize("Cover"),
		};
		g_Config.m_ScMusicPlayerColorMode = std::clamp(g_Config.m_ScMusicPlayerColorMode, 0, 1);
		g_Config.m_ScMusicPlayerColorMode = Ui()->DoDropDown(&MusicPlayerColorModeSelect, g_Config.m_ScMusicPlayerColorMode, apMusicPlayerColorModes, (int)std::size(apMusicPlayerColorModes), s_MusicPlayerColorModeState);

		if(MusicPlayerShowStaticColor)
		{
			static CButtonContainer s_MusicPlayerStaticColorButton;
			MainView.HSplitTop(MusicPlayerColorPickerSpacing, nullptr, &MainView);
			DoLine_ColorPicker(&s_MusicPlayerStaticColorButton, MusicPlayerColorPickerLineSize, MusicPlayerColorPickerLabelSize, MusicPlayerColorPickerSpacing, &MainView, ScLocalize("Static color"), &g_Config.m_ScMusicPlayerStaticColor, ColorRGBA(0.34f, 0.53f, 0.79f, 1.0f), false);
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		CUIRect MusicPlayerVisualizerStyleLabel, MusicPlayerVisualizerStyleSelect;
		Button.VSplitLeft(150.0f, &MusicPlayerVisualizerStyleLabel, &MusicPlayerVisualizerStyleSelect);
		Ui()->DoLabel(&MusicPlayerVisualizerStyleLabel, ScLocalize("Visualizer"), 14.0f, TEXTALIGN_ML);
		static CUi::SDropDownState s_MusicPlayerVisualizerStyleState;
		static CScrollRegion s_MusicPlayerVisualizerStyleScrollRegion;
		s_MusicPlayerVisualizerStyleState.m_SelectionPopupContext.m_pScrollRegion = &s_MusicPlayerVisualizerStyleScrollRegion;
		const char *apMusicPlayerVisualizerStyles[5] = {
			ScLocalize("Waves"),
			ScLocalize("Bars"),
			ScLocalize("Spectrum"),
			ScLocalize("Dots"),
			ScLocalize("Pulse"),
		};
		g_Config.m_ScMusicPlayerVisualizerStyle = Ui()->DoDropDown(&MusicPlayerVisualizerStyleSelect, MusicPlayerVisualizerStyle, apMusicPlayerVisualizerStyles, (int)std::size(apMusicPlayerVisualizerStyles), s_MusicPlayerVisualizerStyleState);

		if(MusicPlayerShapeHeight > 0.5f)
		{
			CUIRect ShapeRows;
			MainView.HSplitTop(MusicPlayerShapeHeight, &ShapeRows, &MainView);
			Ui()->ClipEnable(&ShapeRows);

			ShapeRows.HSplitTop(MarginSmall, nullptr, &ShapeRows);
			ShapeRows.HSplitTop(LineSize, &Button, &ShapeRows);
			CUIRect MusicPlayerVisualizerModeLabel, MusicPlayerVisualizerModeButtons;
			Button.VSplitLeft(150.0f, &MusicPlayerVisualizerModeLabel, &MusicPlayerVisualizerModeButtons);
			Ui()->DoLabel(&MusicPlayerVisualizerModeLabel, ScLocalize("Grows from"), 14.0f, TEXTALIGN_ML);
			static CButtonContainer s_aMusicPlayerVisualizerModeButtons[3];
			const char *apMusicPlayerVisualizerModes[3] = {
				ScLocalize("Bottom"),
				ScLocalize("Center"),
				ScLocalize("Top"),
			};
			const float ModeButtonW = MusicPlayerVisualizerModeButtons.w / 3.0f;
			for(int i = 0; i < 3; i++)
			{
				CUIRect ModeButton = {MusicPlayerVisualizerModeButtons.x + i * ModeButtonW, MusicPlayerVisualizerModeButtons.y, ModeButtonW - (i < 2 ? 2.0f : 0.0f), MusicPlayerVisualizerModeButtons.h};
				const int Corners = i == 0 ? IGraphics::CORNER_L : (i == 2 ? IGraphics::CORNER_R : IGraphics::CORNER_NONE);
				if(DoButton_Menu(&s_aMusicPlayerVisualizerModeButtons[i], apMusicPlayerVisualizerModes[i], g_Config.m_ScMusicPlayerVisualizerMode == i, &ModeButton, BUTTONFLAG_LEFT, nullptr, Corners))
					g_Config.m_ScMusicPlayerVisualizerMode = i;
			}

			ShapeRows.HSplitTop(MarginSmall, nullptr, &ShapeRows);
			ShapeRows.HSplitTop(LineSize, &Button, &ShapeRows);
			Ui()->DoScrollbarOption(&g_Config.m_ScMusicPlayerVisualizerColumns, &g_Config.m_ScMusicPlayerVisualizerColumns, &Button, ScLocalize("Columns"), 5, 10);

			if(MusicPlayerVisualizerStyle != 2)
			{
				ShapeRows.HSplitTop(MarginSmall, nullptr, &ShapeRows);
				ShapeRows.HSplitTop(LineSize, &Button, &ShapeRows);
				CUIRect MusicPlayerRoundingLabel, MusicPlayerRoundingButtons;
				Button.VSplitLeft(150.0f, &MusicPlayerRoundingLabel, &MusicPlayerRoundingButtons);
				Ui()->DoLabel(&MusicPlayerRoundingLabel, ScLocalize("Rounding"), 14.0f, TEXTALIGN_ML);
				static CButtonContainer s_MusicPlayerVisualizerRoundingCube;
				static CButtonContainer s_MusicPlayerVisualizerRoundingSoft;
				if(g_Config.m_ScMusicPlayerVisualizerRounding > 200)
					g_Config.m_ScMusicPlayerVisualizerRounding = 200;
				const int MusicPlayerRoundingPreset = g_Config.m_ScMusicPlayerVisualizerRounding < 100 ? 0 : 1;
				CUIRect MusicPlayerCubeButton, MusicPlayerSoftButton;
				MusicPlayerRoundingButtons.VSplitMid(&MusicPlayerCubeButton, &MusicPlayerSoftButton, 2.0f);
				if(DoButton_Menu(&s_MusicPlayerVisualizerRoundingCube, ScLocalize("Cube"), MusicPlayerRoundingPreset == 0, &MusicPlayerCubeButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
					g_Config.m_ScMusicPlayerVisualizerRounding = 0;
				if(DoButton_Menu(&s_MusicPlayerVisualizerRoundingSoft, ScLocalize("Soft"), MusicPlayerRoundingPreset == 1, &MusicPlayerSoftButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
					g_Config.m_ScMusicPlayerVisualizerRounding = 200;
			}
			Ui()->ClipDisable();
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScMusicPlayerTextScale, &g_Config.m_ScMusicPlayerTextScale, &Button, ScLocalize("Text scale"), 70, 150, &CUi::ms_LinearScrollbarScale, 0u, "%");

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		{
			CUIRect LyricsRow = Content;
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMusicPlayerShowLyrics, ScLocalize("Show song lyrics"), &g_Config.m_ScMusicPlayerShowLyrics, &LyricsRow, LineSize);
		}

		if(MusicPlayerLyricsExpandedHeight > 0.5f)
		{
			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			MainView.HSplitTop(LineSize, &Content, &MainView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMusicPlayerShowCurrentTime, ScLocalize("Show current time"), &g_Config.m_ScMusicPlayerShowCurrentTime, &Content, LineSize);
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMusicDock, ScLocalize("Open dock on hover (player, lyrics, quick actions)"), &g_Config.m_ScMusicDock, &Content, LineSize);

		Ui()->ClipDisable();
	}

	const float LeftColumnEndY = Column.y;
	const float RightColumnEndY = RightColumn.y;
	CUIRect UiScrollContentRect;
	UiScrollContentRect.x = UiScrollContentX;
	UiScrollContentRect.y = std::max(LeftColumnEndY, RightColumnEndY) + MarginSmall * 2.0f;
	UiScrollContentRect.w = UiScrollContentW;
	UiScrollContentRect.h = 0.0f;
	s_UiScrollRegion.AddRect(UiScrollContentRect);
	EndSettingsBlock();
	s_UiScrollRegion.End();
}

void CMenus::DoTickAmountSlider(int *pValue, const CUIRect *pRect, const char *pLabel, int Min, int Max, int Scale)
{
	CUIRect Button = *pRect;
	int Value = std::clamp(*pValue, Min, Max);

	const int Increment = std::max(1, (Max - Min) / 35);
	if(Input()->ModifierIsPressed() && Input()->KeyPress(KEY_MOUSE_WHEEL_UP) && Ui()->MouseInside(&Button))
		Value = std::clamp(Value + Increment, Min, Max);
	if(Input()->ModifierIsPressed() && Input()->KeyPress(KEY_MOUSE_WHEEL_DOWN) && Ui()->MouseInside(&Button))
		Value = std::clamp(Value - Increment, Min, Max);

	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "%s: %.2f %s", pLabel, Value / (float)Scale, ScLocalize("ticks"));

	CUIRect Label, ScrollBar;
	Button.VSplitMid(&Label, &ScrollBar, std::min(10.0f, Button.w * 0.05f));
	Ui()->DoLabel(&Label, aBuf, std::min(Label.h, 22.0f) * CUi::ms_FontmodHeight * 0.8f, TEXTALIGN_ML);

	const float Rel = (Value - Min) / (float)(Max - Min);
	const float NewRel = Ui()->DoScrollbarH(pValue, &ScrollBar, Rel, nullptr, nullptr);
	Value = (int)(Min + NewRel * (Max - Min) + 0.5f);
	*pValue = std::clamp(Value, Min, Max);
}

void CMenus::DoDefaultZoomSlider(const void *pId, const CUIRect *pRect, const char *pLabel)
{
	const int Max = CCameraExtras::MAX_DEFAULT_ZOOM_TENTHS;
	const int Current = CCameraExtras::DefaultZoomTenths();
	int Value = Current;

	// one wheel notch is 0.1, so exact values are reachable even where a pixel of the slider is more than that
	if(Input()->ModifierIsPressed() && Ui()->MouseInside(pRect))
	{
		if(Input()->KeyPress(KEY_MOUSE_WHEEL_UP))
			Value = std::min(Value + 1, Max);
		if(Input()->KeyPress(KEY_MOUSE_WHEEL_DOWN))
			Value = std::max(Value - 1, 0);
	}

	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "%s: %d.%d", pLabel, Value / 10, Value % 10);

	CUIRect Label, ScrollBar;
	pRect->VSplitMid(&Label, &ScrollBar, std::min(10.0f, pRect->w * 0.05f));
	Ui()->DoLabel(&Label, aBuf, std::min(Label.h, 22.0f) * CUi::ms_FontmodHeight * 0.8f, TEXTALIGN_ML);

	SixClientSettingsSearch::DrawItemHighlight(pId, pRect);

	const float NewRel = Ui()->DoScrollbarH(pId, &ScrollBar, Value / (float)Max, nullptr, nullptr);
	Value = std::clamp((int)(NewRel * Max + 0.5f), 0, Max);

	if(Value != Current)
	{
		CCameraExtras::SetDefaultZoomTenths(Value);
		GameClient()->m_Camera.SetZoom(CCamera::ZoomStepsToValue(CCameraExtras::DefaultZoomLevel() - 10.0f), g_Config.m_ClSmoothZoomTime, true);
	}
}

void CMenus::RenderSettingsSixClientGameplay(CUIRect MainView)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float FontSize = 13.0f;
	const float EditBoxFontSize = 11.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;
	const float WheelPreviewHeight = 84.0f;

	static CScrollRegion s_GameplayScrollRegion;
	CScrollRegionParams GameplayScrollParams;
	GameplayScrollParams.m_ScrollUnit = 60.0f;
	GameplayScrollParams.m_ScrollbarMargin = 5.0f;
	s_GameplayScrollRegion.Begin(&MainView, &GameplayScrollParams);
	MainView.VSplitRight(5.0f, &MainView, nullptr);
	MainView.VSplitLeft(5.0f, nullptr, &MainView);
	const float GameplayScrollContentX = MainView.x;
	const float GameplayScrollContentW = MainView.w;

	CUIRect Content, Label, Button, LeftView, RightView;

	SixClientSettingsColumns::Split(MainView, &LeftView, &RightView, MarginBetweenViews);
	LeftView.VSplitLeft(MarginSmall, nullptr, &LeftView);
	RightView.VSplitRight(MarginSmall, &RightView, nullptr);

	CUIRect LeftColumn = LeftView;
	LeftColumn.HSplitTop(10.0f, nullptr, &LeftColumn);
	CUIRect RightColumn = RightView;
	RightColumn.HSplitTop(10.0f, nullptr, &RightColumn);
	const float LeftColumnStartY = LeftColumn.y;
	const float RightColumnStartY = RightColumn.y;

	static CSixClientColumnSplit s_GameplayColumns;
	s_GameplayColumns.Begin(6, 3, MarginBetweenViews);
	int GameplayBlockIndex = 0;
	const auto NextGameplayBlock = [&](float Height) {
		const int Index = GameplayBlockIndex++;
		const bool Left = s_GameplayColumns.IsLeft(Index);
		CUIRect &Column = Left ? LeftColumn : RightColumn;
		if(Column.y > (Left ? LeftColumnStartY : RightColumnStartY))
			Column.HSplitTop(MarginBetweenViews, nullptr, &Column);
		const float Shown = BeginSettingsBlock(&s_GameplayColumns, Height);
		CUIRect Block;
		Column.HSplitTop(Shown, &Block, &Column);
		s_GameplayColumns.Record(Index, Shown);
		return Block;
	};

	const bool GoresModeExpanded = g_Config.m_ScGoresMode != 0;
	const float GoresModeHeaderHeight = LineSize + MarginSmall + LineSize;
	const float GoresModeExpandedTargetHeight = MarginSmall + LineSize;
	const float GoresModeExpandedHeight = SC_MODULE_REVEAL(GoresModeExpanded, GoresModeExpandedTargetHeight, Client()->RenderFrameTime());
	const float GoresModeBlockHeight = GoresModeHeaderHeight + GoresModeExpandedHeight;

	CUIRect GoresModeBlock = NextGameplayBlock(GoresModeBlockHeight);

	CUIRect GoresModeBlockBg = GoresModeBlock;
	GoresModeBlockBg.w += BlockPadding;
	GoresModeBlockBg.h += BlockPadding;
	GoresModeBlockBg.x -= BlockPadding * 0.5f;
	GoresModeBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&GoresModeBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScGoresMode, &GoresModeBlockBg);

	CUIRect GoresModeView = GoresModeBlock;
	GoresModeView.HSplitTop(LineSize, &Label, &GoresModeView);
	DoSettingsBlockTitle(&Label, ScLocalize("Gores mode"), HeadlineFontSize);
	GoresModeView.HSplitTop(MarginSmall, nullptr, &GoresModeView);

	GoresModeView.HSplitTop(LineSize, &Content, &GoresModeView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScGoresMode, ScLocalize("Enable gores mode"), &g_Config.m_ScGoresMode, &Content, LineSize);

	if(GoresModeExpandedHeight > 0.5f)
	{
		CUIRect Visible = GoresModeView;
		Visible.h = GoresModeExpandedHeight;
		Ui()->ClipEnable(&Visible);

		GoresModeView.HSplitTop(MarginSmall, nullptr, &GoresModeView);
		GoresModeView.HSplitTop(LineSize, &Content, &GoresModeView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScGoresModeDisableIfWeapons, ScLocalize("Disable if you have shotgun, grenade or laser"), &g_Config.m_ScGoresModeDisableIfWeapons, &Content, LineSize);

		Ui()->ClipDisable();
	}

	const float CinematicStrengthHeight = g_Config.m_ScCinematicCamera ? LineSize : 0.0f;
	const float BetterSpectateDelayHeight = g_Config.m_ScBetterSpectate ? LineSize : 0.0f;
	const float SpecMovedNotifyTextHeight = g_Config.m_ScSpecMovedNotify ? LineSize : 0.0f;
	const float AutoLockDelayHeight = g_Config.m_ScAutoTeamLock ? LineSize : 0.0f;
#if defined(CONF_AUTOUPDATE)
	const float AutoUpdateHeight = LineSize;
#else
	const float AutoUpdateHeight = 0.0f;
#endif
	const float GameplayQoLBlockHeight =
		LineSize + MarginSmall +
		9.0f * LineSize +
		AutoUpdateHeight +
		CinematicStrengthHeight + BetterSpectateDelayHeight + SpecMovedNotifyTextHeight + AutoLockDelayHeight;
	CUIRect GameplayQoLBlock = NextGameplayBlock(GameplayQoLBlockHeight);

	CUIRect GameplayQoLBlockBg = GameplayQoLBlock;
	GameplayQoLBlockBg.w += BlockPadding;
	GameplayQoLBlockBg.h += BlockPadding;
	GameplayQoLBlockBg.x -= BlockPadding * 0.5f;
	GameplayQoLBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&GameplayQoLBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScAutoUpdate, &GameplayQoLBlockBg);

	GameplayQoLBlock.HSplitTop(LineSize, &Label, &GameplayQoLBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Gameplay QoL"), HeadlineFontSize);
	GameplayQoLBlock.HSplitTop(MarginSmall, nullptr, &GameplayQoLBlock);

#if defined(CONF_AUTOUPDATE)
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScAutoUpdate, ScLocalize("Automatic update"), &g_Config.m_ScAutoUpdate, &GameplayQoLBlock, LineSize);
#endif
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCinematicCamera, ScLocalize("Cinematic camera"), &g_Config.m_ScCinematicCamera, &GameplayQoLBlock, LineSize);
	if(g_Config.m_ScCinematicCamera)
	{
		GameplayQoLBlock.HSplitTop(LineSize, &Button, &GameplayQoLBlock);
		Ui()->DoScrollbarOption(&g_Config.m_ScCinematicCameraStrength, &g_Config.m_ScCinematicCameraStrength, &Button, ScLocalize("Strength"), 0, 100, &CUi::ms_LinearScrollbarScale, 0, "%");
	}
	GameplayQoLBlock.HSplitTop(LineSize, &Button, &GameplayQoLBlock);
	DoDefaultZoomSlider(&g_Config.m_ScDefaultZoomTenths, &Button, Localize("Default zoom"));
	Ui()->DoToolTip(&g_Config.m_ScDefaultZoomTenths, &Button, ScLocalize("Zoom level used when you join and when you reset the zoom. Hold Ctrl (Cmd on macOS) and scroll for 0.1 steps."));
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScExtendZoom, ScLocalize("Extend zoom (0.5 steps)"), &g_Config.m_ScExtendZoom, &GameplayQoLBlock, LineSize);
	{
		CUIRect BetterSpectateRow;
		GameplayQoLBlock.HSplitTop(LineSize, &BetterSpectateRow, &GameplayQoLBlock);
		if(DoButton_CheckBox(&g_Config.m_ScBetterSpectate, ScLocalize("Better spectate"), g_Config.m_ScBetterSpectate, &BetterSpectateRow))
		{
			g_Config.m_ScBetterSpectate ^= 1;
			GameClient()->m_SpecPauseRadio.SyncSpectateBinds(g_Config.m_ScBetterSpectate != 0);
		}
		Ui()->DoToolTip(&g_Config.m_ScBetterSpectate, &BetterSpectateRow, ScLocalize("Replace your say /pause bind (default: Q) with +specpause (pause/spec radio)"));
	}
	if(g_Config.m_ScBetterSpectate)
	{
		GameplayQoLBlock.HSplitTop(LineSize, &Button, &GameplayQoLBlock);
		Ui()->DoScrollbarOption(&g_Config.m_ScSpecPauseShowDelay, &g_Config.m_ScSpecPauseShowDelay, &Button, ScLocalize("Show delay"), 0, 1000, &CUi::ms_LinearScrollbarScale, 0, "ms");
	}
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSpecMovedNotify, ScLocalize("Notify when moved in spec"), &g_Config.m_ScSpecMovedNotify, &GameplayQoLBlock, LineSize);
	if(g_Config.m_ScSpecMovedNotify)
	{
		static CLineInput s_SpecMovedNotifyTextInput;
		s_SpecMovedNotifyTextInput.SetBuffer(g_Config.m_ScSpecMovedNotifyText, sizeof(g_Config.m_ScSpecMovedNotifyText));
		s_SpecMovedNotifyTextInput.SetEmptyText("you moved in game");
		GameplayQoLBlock.HSplitTop(LineSize, &Button, &GameplayQoLBlock);
		CUIRect TextLabel, TextField;
		Button.VSplitMid(&TextLabel, &TextField, std::min(10.0f, Button.w * 0.05f));
		Ui()->DoLabel(&TextLabel, ScLocalize("Notification text"), 14.0f, TEXTALIGN_ML);
		Ui()->DoEditBox(&s_SpecMovedNotifyTextInput, &TextField, 14.0f);
	}
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScAutoTeamLock, ScLocalize("Lock team automatically after joining"), &g_Config.m_ScAutoTeamLock, &GameplayQoLBlock, LineSize);
	if(g_Config.m_ScAutoTeamLock)
	{
		GameplayQoLBlock.HSplitTop(LineSize, &Button, &GameplayQoLBlock);
		Ui()->DoScrollbarOption(&g_Config.m_ScAutoTeamLockDelay, &g_Config.m_ScAutoTeamLockDelay, &Button, ScLocalize("Auto lock delay"), 0, 30, &CUi::ms_LinearScrollbarScale, 0, "s");
	}
	{
		CUIRect ConfirmQuitRow;
		GameplayQoLBlock.HSplitTop(LineSize, &ConfirmQuitRow, &GameplayQoLBlock);
		if(DoButton_CheckBox(&g_Config.m_ScConfirmQuit, ScLocalize("Confirm before quitting"), g_Config.m_ScConfirmQuit, &ConfirmQuitRow))
			g_Config.m_ScConfirmQuit ^= 1;
	}
	{
		CUIRect EgoTilesAntiLagRow;
		GameplayQoLBlock.HSplitTop(LineSize, &EgoTilesAntiLagRow, &GameplayQoLBlock);
		if(DoButton_CheckBox(&g_Config.m_TcEgoTilesAntiLag, ScLocalize("Moving/ego tiles prediction"), g_Config.m_TcEgoTilesAntiLag, &EgoTilesAntiLagRow))
			g_Config.m_TcEgoTilesAntiLag ^= 1;
	}
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScHidePower, ScLocalize("Hide KoG power effect"), &g_Config.m_ScHidePower, &GameplayQoLBlock, LineSize);

	const bool FastActionsExpanded = g_Config.m_ScFastActions != 0;
	const float FastActionsHeaderHeight = LineSize + MarginSmall + LineSize;
	const float FastActionsExpandedTargetHeight = MarginSmall + WheelPreviewHeight + MarginSmall + LineSize + MarginSmall + LineSize + MarginSmall + LineSize + MarginSmall + LineSize + MarginSmall + LineSize * 0.8f + MarginSmall + LineSize;
	const float FastActionsExpandedHeight = SC_MODULE_REVEAL(FastActionsExpanded, FastActionsExpandedTargetHeight, Client()->RenderFrameTime());
	const float FastActionsBlockHeight = FastActionsHeaderHeight + FastActionsExpandedHeight;

	CUIRect FastActionsBlock = NextGameplayBlock(FastActionsBlockHeight);

	CUIRect FastActionsBlockBg = FastActionsBlock;
	FastActionsBlockBg.w += BlockPadding;
	FastActionsBlockBg.h += BlockPadding;
	FastActionsBlockBg.x -= BlockPadding * 0.5f;
	FastActionsBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&FastActionsBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScFastActions, &FastActionsBlockBg);

	MainView = FastActionsBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	DoSettingsBlockTitle(&Label, ScLocalize("Fast Actions"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	MainView.HSplitTop(LineSize, &Content, &MainView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFastActions, ScLocalize("Enable Fast Actions"), &g_Config.m_ScFastActions, &Content, LineSize);

	if(FastActionsExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = FastActionsExpandedHeight;
		Ui()->ClipEnable(&Visible);

		static char s_aBindName[FAST_ACTIONS_MAX_NAME] = "";
		static char s_aBindCommand[FAST_ACTIONS_MAX_CMD] = "";
		static int s_SelectedBindIndex = 0;
		static int s_LastSelectedBindIndex = -1;

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		CUIRect WheelPreview;
		MainView.HSplitTop(WheelPreviewHeight, &WheelPreview, &MainView);
		const vec2 Center = WheelPreview.Center();
		const float LineInset = 18.0f;
		const float LineHalfWidth = std::max(40.0f, WheelPreview.w / 2.0f - LineInset);
		const float LineHeight = std::min(WheelPreview.h * 0.78f, 44.0f);
		const float SelectBandHalfHeight = LineHeight * 1.2f;
		const float LabelW = 52.0f;
		const float LabelH = 52.0f;
		const float TextHalfRange = std::max(0.0f, LineHalfWidth - LabelW / 2.0f - 2.0f);

		Graphics()->DrawRect(Center.x - LineHalfWidth, Center.y - LineHeight / 2.0f, LineHalfWidth * 2.0f, LineHeight, ColorRGBA(0.0f, 0.0f, 0.0f, 0.3f), IGraphics::CORNER_ALL, 8.0f);

		int HoveringIndex = -1;
		const vec2 MouseDelta = Ui()->MousePos() - Center;
		const int SegmentCount = static_cast<int>(GameClient()->m_FastActions.m_vBinds.size());
		const auto IsLegacySlotName = [](const char *pName, int SlotIndex) {
			if(pName[0] == '\0')
				return false;
			char aSlotName[16];
			str_format(aSlotName, sizeof(aSlotName), "%d", SlotIndex + 1);
			return str_comp(pName, aSlotName) == 0;
		};
		const bool HoverInsideLine = absolute(MouseDelta.x) <= LineHalfWidth && absolute(MouseDelta.y) <= SelectBandHalfHeight;
		if(HoverInsideLine && SegmentCount > 0)
		{
			const float HoverPos01 = TextHalfRange > 0.0f ? (MouseDelta.x + TextHalfRange) / (2.0f * TextHalfRange) : 0.5f;
			HoveringIndex = std::clamp((int)std::round(HoverPos01 * (SegmentCount - 1)), 0, SegmentCount - 1);

			if(Ui()->MouseButtonClicked(0) || Ui()->MouseButtonClicked(2))
			{
				s_SelectedBindIndex = HoveringIndex;
				const CFastActions::CBind &Bind = GameClient()->m_FastActions.m_vBinds[HoveringIndex];
				if(IsLegacySlotName(Bind.m_aName, HoveringIndex))
					s_aBindName[0] = '\0';
				else
					str_copy(s_aBindName, Bind.m_aName);
				str_copy(s_aBindCommand, GameClient()->m_FastActions.m_vBinds[HoveringIndex].m_aCommand);
			}
		}

		s_SelectedBindIndex = std::clamp(s_SelectedBindIndex, 0, std::max(0, SegmentCount - 1));
		if(s_SelectedBindIndex != s_LastSelectedBindIndex &&
			s_SelectedBindIndex < static_cast<int>(GameClient()->m_FastActions.m_vBinds.size()))
		{
			const CFastActions::CBind &Bind = GameClient()->m_FastActions.m_vBinds[s_SelectedBindIndex];
			if(IsLegacySlotName(Bind.m_aName, s_SelectedBindIndex))
				s_aBindName[0] = '\0';
			else
				str_copy(s_aBindName, Bind.m_aName);
			str_copy(s_aBindCommand, GameClient()->m_FastActions.m_vBinds[s_SelectedBindIndex].m_aCommand);
			s_LastSelectedBindIndex = s_SelectedBindIndex;
		}

		for(int i = 0; i < static_cast<int>(GameClient()->m_FastActions.m_vBinds.size()); i++)
		{
			TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
			float SegmentFontSize = FontSize * 1.1f;
			if(i == s_SelectedBindIndex)
			{
				SegmentFontSize = FontSize * 1.7f;
				TextRender()->TextColor(ColorRGBA(0.5f, 1.0f, 0.75f, 1.0f));
			}
			else if(i == HoveringIndex)
			{
				SegmentFontSize = FontSize * 1.35f;
			}

			const float Pos01 = GameClient()->m_FastActions.m_vBinds.size() <= 1 ? 0.5f : (float)i / (float)(GameClient()->m_FastActions.m_vBinds.size() - 1);
			const vec2 Pos = vec2(Center.x - TextHalfRange + Pos01 * (TextHalfRange * 2.0f), Center.y);
			const CUIRect Rect = CUIRect{Pos.x - LabelW / 2.0f, Pos.y - LabelH / 2.0f, LabelW, LabelH};
			char aBindPreviewText[16];
			str_format(aBindPreviewText, sizeof(aBindPreviewText), "%d", i + 1);
			Ui()->DoLabel(&Rect, aBindPreviewText, SegmentFontSize, TEXTALIGN_MC);
		}
		TextRender()->TextColor(TextRender()->DefaultTextColor());

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		char aSlotLabel[64];
		str_format(aSlotLabel, sizeof(aSlotLabel), "%s %d", ScLocalize("Selected slot"), s_SelectedBindIndex + 1);
		Ui()->DoLabel(&Button, aSlotLabel, FontSize, TEXTALIGN_ML);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Button.VSplitLeft(150.0f, &Label, &Button);
		Ui()->DoLabel(&Label, ScLocalize("Name:"), FontSize, TEXTALIGN_ML);
		static CLineInput s_BindNameInput;
		s_BindNameInput.SetBuffer(s_aBindName, sizeof(s_aBindName));
		s_BindNameInput.SetEmptyText(ScLocalize("Name (optional)"));
		Ui()->DoEditBox(&s_BindNameInput, &Button, EditBoxFontSize);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Button.VSplitLeft(150.0f, &Label, &Button);
		Ui()->DoLabel(&Label, ScLocalize("Command:"), FontSize, TEXTALIGN_ML);
		static CLineInput s_BindCommandInput;
		s_BindCommandInput.SetBuffer(s_aBindCommand, sizeof(s_aBindCommand));
		s_BindCommandInput.SetEmptyText(ScLocalize("Command"));
		Ui()->DoEditBox(&s_BindCommandInput, &Button, EditBoxFontSize);

		if(s_SelectedBindIndex < static_cast<int>(GameClient()->m_FastActions.m_vBinds.size()))
		{
			str_copy(GameClient()->m_FastActions.m_vBinds[s_SelectedBindIndex].m_aName, s_aBindName);
			str_copy(GameClient()->m_FastActions.m_vBinds[s_SelectedBindIndex].m_aCommand, s_aBindCommand);
		}

		static CButtonContainer s_FastActionsClearButton;
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		if(DoButton_Menu(&s_FastActionsClearButton, ScLocalize("Clear command"), 0, &Button) &&
			s_SelectedBindIndex < static_cast<int>(GameClient()->m_FastActions.m_vBinds.size()))
		{
			GameClient()->m_FastActions.m_vBinds[s_SelectedBindIndex].m_aCommand[0] = '\0';
			s_aBindCommand[0] = '\0';
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize * 0.8f, &Label, &MainView);
		Ui()->DoLabel(&Label, ScLocalize("In game: hold bind key, press 1..6, release key to execute"), FontSize * 0.8f, TEXTALIGN_ML);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Label, &MainView);
		static CButtonContainer s_FastActionsReaderButton;
		static CButtonContainer s_FastActionsClearKeyButton;
		DoLine_KeyReader(Label, s_FastActionsReaderButton, s_FastActionsClearKeyButton, ScLocalize("Fast Actions key"), "+fa");

		Ui()->ClipDisable();
	}

	{
		const bool FastPracticeHudEnabled = g_Config.m_ScFastPracticeHud != 0;
		const int FastPracticeBindCount = 7;
		const float FastPracticeExpandedTarget = (MarginSmall + LineSize) * 3.0f + (MarginSmall + LineSize) * (1 + FastPracticeBindCount) + MarginSmall + LineSize * 0.8f;
		const float FastPracticeExpanded = SC_MODULE_REVEAL(FastPracticeHudEnabled, FastPracticeExpandedTarget, Client()->RenderFrameTime());
		const float FastPracticeBlockHeight = LineSize + MarginSmall + LineSize + FastPracticeExpanded;
		CUIRect FastPracticeBlock = NextGameplayBlock(FastPracticeBlockHeight);

		CUIRect FastPracticeBlockBg = FastPracticeBlock;
		FastPracticeBlockBg.w += BlockPadding;
		FastPracticeBlockBg.h += BlockPadding;
		FastPracticeBlockBg.x -= BlockPadding * 0.5f;
		FastPracticeBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&FastPracticeBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScFastPracticeHud, &FastPracticeBlockBg);

		CUIRect FastPracticeView = FastPracticeBlock;
		FastPracticeView.HSplitTop(LineSize, &Label, &FastPracticeView);
		DoSettingsBlockTitle(&Label, ScLocalize("Fast Practice"), HeadlineFontSize);
		FastPracticeView.HSplitTop(MarginSmall, nullptr, &FastPracticeView);
		FastPracticeView.HSplitTop(LineSize, &Content, &FastPracticeView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFastPracticeHud, ScLocalize("Show practice overlay"), &g_Config.m_ScFastPracticeHud, &Content, LineSize);

		if(FastPracticeExpanded > 0.5f)
		{
			CUIRect FastPracticeVisible = FastPracticeView;
			FastPracticeVisible.h = FastPracticeExpanded;
			Ui()->ClipEnable(&FastPracticeVisible);

			FastPracticeView.HSplitTop(MarginSmall, nullptr, &FastPracticeView);
			FastPracticeView.HSplitTop(LineSize, &Content, &FastPracticeView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFastPracticeShowBinds, ScLocalize("Show binds on overlay"), &g_Config.m_ScFastPracticeShowBinds, &Content, LineSize);

			FastPracticeView.HSplitTop(MarginSmall, nullptr, &FastPracticeView);
			FastPracticeView.HSplitTop(LineSize, &Button, &FastPracticeView);
			Ui()->DoScrollbarOption(&g_Config.m_ScFastPracticeHudSize, &g_Config.m_ScFastPracticeHudSize, &Button, ScLocalize("Overlay size"), 50, 300, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, "%");

			FastPracticeView.HSplitTop(MarginSmall, nullptr, &FastPracticeView);
			FastPracticeView.HSplitTop(LineSize, &Button, &FastPracticeView);
			Ui()->DoScrollbarOption(&g_Config.m_ScFastPracticeHudY, &g_Config.m_ScFastPracticeHudY, &Button, ScLocalize("Vertical offset"), 0, 280);

			FastPracticeView.HSplitTop(MarginSmall, nullptr, &FastPracticeView);
			FastPracticeView.HSplitTop(LineSize * 0.8f, &Label, &FastPracticeView);
			Ui()->DoLabel(&Label, ScLocalize("Practice binds (shown in-game while practice is on)"), FontSize * 0.8f, TEXTALIGN_ML);

			struct SPracticeBindRow
			{
				const char *m_pLabel;
				const char *m_pCommand;
			};
			static const SPracticeBindRow s_aPracticeBinds[] = {
				{"Toggle practice", "fast_practice_toggle"},
				{"/r", "say /r"},
				{"/invincible", "say /invincible"},
				{"/telecursor", "say /telecursor"},
				{"/tp", "say /tp"},
				{"/lasttp", "say /lasttp"},
				{"/infjump", "say /infjump"},
			};
			static CButtonContainer s_aPracticeBindReaders[std::size(s_aPracticeBinds)];
			static CButtonContainer s_aPracticeBindClears[std::size(s_aPracticeBinds)];

			for(size_t i = 0; i < std::size(s_aPracticeBinds); i++)
			{
				FastPracticeView.HSplitTop(MarginSmall, nullptr, &FastPracticeView);
				FastPracticeView.HSplitTop(LineSize, &Label, &FastPracticeView);
				DoLine_KeyReader(Label, s_aPracticeBindReaders[i], s_aPracticeBindClears[i], ScLocalize(s_aPracticeBinds[i].m_pLabel), s_aPracticeBinds[i].m_pCommand);
			}

			Ui()->ClipDisable();
		}
	}

	const bool FinishPredictionEnabled = g_Config.m_ScFinishPrediction != 0;
	const bool FinishPredictionShowTimeOptions = FinishPredictionEnabled && g_Config.m_ScFinishPredictionShowTime != 0;
	const float FinishPredictionTimeExpandedHeight = SC_MODULE_REVEAL(FinishPredictionShowTimeOptions, (MarginSmall + LineSize) * 2.0f, Client()->RenderFrameTime());
	const float FinishPredictionExpandedTargetHeight = (MarginSmall + LineSize) + FinishPredictionTimeExpandedHeight + (MarginSmall + LineSize) * 3.0f;
	const float FinishPredictionExpandedHeight = SC_MODULE_REVEAL(FinishPredictionEnabled, FinishPredictionExpandedTargetHeight, Client()->RenderFrameTime());
	const float FinishPredictionBlockHeight = LineSize + MarginSmall + SETTINGS_PREVIEW_HEIGHT + MarginSmall + LineSize + FinishPredictionExpandedHeight;
	CUIRect FinishPredictionBlock = NextGameplayBlock(FinishPredictionBlockHeight);

	CUIRect FinishPredictionBlockBg = FinishPredictionBlock;
	FinishPredictionBlockBg.w += BlockPadding;
	FinishPredictionBlockBg.h += BlockPadding;
	FinishPredictionBlockBg.x -= BlockPadding * 0.5f;
	FinishPredictionBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&FinishPredictionBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScFinishPrediction, &FinishPredictionBlockBg);

	CUIRect FinishPredictionView = FinishPredictionBlock;
	FinishPredictionView.HSplitTop(LineSize, &Label, &FinishPredictionView);
	CUIRect FinishPredictionTitleLabel, FinishPredictionHudEditorButton;
	Label.VSplitRight(LineSize + 8.0f, &FinishPredictionTitleLabel, &FinishPredictionHudEditorButton);
	static CButtonContainer s_FinishPredictionHudEditorButton;
	const bool FinishPredictionCanOpenHudEditor = Client()->State() == IClient::STATE_ONLINE || Client()->State() == IClient::STATE_DEMOPLAYBACK;
	const bool FinishPredictionHudEditorClicked = Ui()->DoButton_FontIcon(&s_FinishPredictionHudEditorButton, FontIcon::UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, FinishPredictionCanOpenHudEditor ? 0 : -1, &FinishPredictionHudEditorButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_FinishPredictionHudEditorButton, &FinishPredictionHudEditorButton, FinishPredictionCanOpenHudEditor ? ScLocalize("Open in HUD editor") : ScLocalize("Join a game first"));
	Ui()->Tooltips()->SetFadeTime(&s_FinishPredictionHudEditorButton, 0.0f);
	if(FinishPredictionHudEditorClicked && FinishPredictionCanOpenHudEditor)
	{
		SetActive(false);
		GameClient()->m_HudEditor.Activate();
	}
	DoSettingsBlockTitle(&FinishPredictionTitleLabel, ScLocalize("Finish Prediction"), HeadlineFontSize);
	FinishPredictionView.HSplitTop(MarginSmall, nullptr, &FinishPredictionView);
	DoSettingsBlockPreview(&FinishPredictionView, SETTINGS_PREVIEW_FINISH_PREDICTION);

	FinishPredictionView.HSplitTop(LineSize, &Content, &FinishPredictionView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFinishPrediction, ScLocalize("Enable finish prediction"), &g_Config.m_ScFinishPrediction, &Content, LineSize);
	HudLayout::SetEnabled(HudLayout::MODULE_FINISH_PREDICTION, g_Config.m_ScFinishPrediction != 0);

	if(FinishPredictionExpandedHeight > 0.5f)
	{
		CUIRect Visible = FinishPredictionView;
		Visible.h = FinishPredictionExpandedHeight;
		Ui()->ClipEnable(&Visible);

		FinishPredictionView.HSplitTop(MarginSmall, nullptr, &FinishPredictionView);
		FinishPredictionView.HSplitTop(LineSize, &Content, &FinishPredictionView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFinishPredictionShowTime, ScLocalize("Show time"), &g_Config.m_ScFinishPredictionShowTime, &Content, LineSize);

		if(FinishPredictionTimeExpandedHeight > 0.5f)
		{
			CUIRect TimeVisible = FinishPredictionView;
			TimeVisible.h = FinishPredictionTimeExpandedHeight;
			Ui()->ClipEnable(&TimeVisible);

			FinishPredictionView.HSplitTop(MarginSmall, nullptr, &FinishPredictionView);
			FinishPredictionView.HSplitTop(LineSize, &Button, &FinishPredictionView);
			static CButtonContainer s_FinishPredictionRemainingButton;
			static CButtonContainer s_FinishPredictionFinishTimeButton;
			CUIRect Left, Right;
			Button.VSplitMid(&Left, &Right);
			if(DoButton_Menu(&s_FinishPredictionRemainingButton, ScLocalize("Time left"), g_Config.m_ScFinishPredictionTimeMode == 0, &Left, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
				g_Config.m_ScFinishPredictionTimeMode = 0;
			if(DoButton_Menu(&s_FinishPredictionFinishTimeButton, ScLocalize("Finish time"), g_Config.m_ScFinishPredictionTimeMode == 1, &Right, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
				g_Config.m_ScFinishPredictionTimeMode = 1;

			FinishPredictionView.HSplitTop(MarginSmall, nullptr, &FinishPredictionView);
			FinishPredictionView.HSplitTop(LineSize, &Content, &FinishPredictionView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFinishPredictionShowMillis, ScLocalize("Show milliseconds"), &g_Config.m_ScFinishPredictionShowMillis, &Content, LineSize);

			Ui()->ClipDisable();
		}

		FinishPredictionView.HSplitTop(MarginSmall, nullptr, &FinishPredictionView);
		FinishPredictionView.HSplitTop(LineSize, &Content, &FinishPredictionView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFinishPredictionShowPercentage, ScLocalize("Show percentage"), &g_Config.m_ScFinishPredictionShowPercentage, &Content, LineSize);

		FinishPredictionView.HSplitTop(MarginSmall, nullptr, &FinishPredictionView);
		FinishPredictionView.HSplitTop(LineSize, &Content, &FinishPredictionView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFinishPredictionShowAlways, ScLocalize("Show always"), &g_Config.m_ScFinishPredictionShowAlways, &Content, LineSize);

		FinishPredictionView.HSplitTop(MarginSmall, nullptr, &FinishPredictionView);
		FinishPredictionView.HSplitTop(LineSize, &Content, &FinishPredictionView);
		const int PrevConsiderFreezeWalls = g_Config.m_ScFinishPredictionConsiderFreezeWalls;
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFinishPredictionConsiderFreezeWalls, ScLocalize("Consider freeze walls"), &g_Config.m_ScFinishPredictionConsiderFreezeWalls, &Content, LineSize);
		if(PrevConsiderFreezeWalls != g_Config.m_ScFinishPredictionConsiderFreezeWalls)
			GameClient()->m_FinishPrediction.RequestPathRebuild();

		Ui()->ClipDisable();
	}

	{
		const float RunAnalysisBlockHeight = LineSize + MarginSmall + SETTINGS_PREVIEW_HEIGHT + 5.0f * (MarginSmall + LineSize);
		CUIRect RunAnalysisBlock = NextGameplayBlock(RunAnalysisBlockHeight);
		CUIRect RunAnalysisBlockBg = RunAnalysisBlock;
		RunAnalysisBlockBg.w += BlockPadding;
		RunAnalysisBlockBg.h += BlockPadding;
		RunAnalysisBlockBg.x -= BlockPadding * 0.5f;
		RunAnalysisBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&RunAnalysisBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScRunReport, &RunAnalysisBlockBg);

		CUIRect RunView = RunAnalysisBlock;
		RunView.HSplitTop(LineSize, &Label, &RunView);
		DoSettingsBlockTitle(&Label, ScLocalize("Run Analysis"), HeadlineFontSize);

		RunView.HSplitTop(MarginSmall, nullptr, &RunView);
		DoSettingsBlockPreview(&RunView, SETTINGS_PREVIEW_RUN_ANALYSIS);
		RunView.HSplitTop(LineSize, &Content, &RunView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScRunReport, ScLocalize("Report after every run"), &g_Config.m_ScRunReport, &Content, LineSize);

		RunView.HSplitTop(MarginSmall, nullptr, &RunView);
		RunView.HSplitTop(LineSize, &Button, &RunView);
		Ui()->DoScrollbarOption(&g_Config.m_ScRunReportTime, &g_Config.m_ScRunReportTime, &Button, ScLocalize("Report duration"), 2, 30, &CUi::ms_LinearScrollbarScale, 0, "s");

		RunView.HSplitTop(MarginSmall, nullptr, &RunView);
		RunView.HSplitTop(LineSize, &Content, &RunView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScRunFeedback, ScLocalize("Live hook and jump timing vs PB"), &g_Config.m_ScRunFeedback, &Content, LineSize);

		RunView.HSplitTop(MarginSmall, nullptr, &RunView);
		RunView.HSplitTop(LineSize, &Content, &RunView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScRunStatsSave, ScLocalize("Save attempt statistics per map"), &g_Config.m_ScRunStatsSave, &Content, LineSize);

		RunView.HSplitTop(MarginSmall, nullptr, &RunView);
		RunView.HSplitTop(LineSize, &Label, &RunView);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
		Ui()->DoLabel(&Label, ScLocalize("Needs race ghosts enabled. Type sc_run_stats for your map stats."), FontSize * 0.8f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	const float LeftColumnEndY = LeftColumn.y;
	const float RightColumnEndY = RightColumn.y;
	CUIRect GameplayScrollContentRect;
	GameplayScrollContentRect.x = GameplayScrollContentX;
	GameplayScrollContentRect.y = std::max(LeftColumnEndY, RightColumnEndY) + MarginSmall * 2.0f;
	GameplayScrollContentRect.w = GameplayScrollContentW;
	GameplayScrollContentRect.h = 0.0f;
	s_GameplayScrollRegion.AddRect(GameplayScrollContentRect);
	EndSettingsBlock();
	s_GameplayScrollRegion.End();
}

// 667client: moved out of the Gameplay page into a tab of its own
void CMenus::RenderSettingsSixClientInputs(CUIRect MainView)
{
	[[maybe_unused]] const float LineSize = SixClientSettingsColumns::RowHeight();
	[[maybe_unused]] const float MarginSmall = 3.5f;
	[[maybe_unused]] const float HeadlineFontSize = 18.0f;
	[[maybe_unused]] const float FontSize = 13.0f;
	[[maybe_unused]] const float EditBoxFontSize = 11.0f;
	[[maybe_unused]] const float MarginBetweenViews = 20.0f;
	[[maybe_unused]] const float BlockPadding = MarginBetweenViews * 0.5f;
	[[maybe_unused]] const float WheelPreviewHeight = 84.0f;

	static CScrollRegion s_InputsScrollRegion;
	CScrollRegionParams GameplayScrollParams;
	GameplayScrollParams.m_ScrollUnit = 60.0f;
	GameplayScrollParams.m_ScrollbarMargin = 5.0f;
	s_InputsScrollRegion.Begin(&MainView, &GameplayScrollParams);
	MainView.VSplitRight(5.0f, &MainView, nullptr);
	MainView.VSplitLeft(5.0f, nullptr, &MainView);
	const float GameplayScrollContentX = MainView.x;
	const float GameplayScrollContentW = MainView.w;

	[[maybe_unused]] CUIRect Content, Label, Button;
	CUIRect LeftView, RightView;

	SixClientSettingsColumns::Split(MainView, &LeftView, &RightView, MarginBetweenViews);
	LeftView.VSplitLeft(MarginSmall, nullptr, &LeftView);
	RightView.VSplitRight(MarginSmall, &RightView, nullptr);

	CUIRect LeftColumn = LeftView;
	LeftColumn.HSplitTop(10.0f, nullptr, &LeftColumn);
	CUIRect RightColumn = RightView;
	RightColumn.HSplitTop(10.0f, nullptr, &RightColumn);
	const float LeftColumnStartY = LeftColumn.y;
	const float RightColumnStartY = RightColumn.y;

	static CSixClientColumnSplit s_InputsColumns;
	s_InputsColumns.Begin(8, 2, MarginBetweenViews);
	int GameplayBlockIndex = 0;
	const auto NextGameplayBlock = [&](float Height) {
		const int Index = GameplayBlockIndex++;
		const bool Left = s_InputsColumns.IsLeft(Index);
		CUIRect &Column = Left ? LeftColumn : RightColumn;
		if(Column.y > (Left ? LeftColumnStartY : RightColumnStartY))
			Column.HSplitTop(MarginBetweenViews, nullptr, &Column);
		const float Shown = BeginSettingsBlock(&s_InputsColumns, Height);
		CUIRect Block;
		Column.HSplitTop(Shown, &Block, &Column);
		s_InputsColumns.Record(Index, Shown);
		return Block;
	};

	const int InputsMode = g_Config.m_ScInputs;
	const bool InputsEnabled = InputsMode != SC_INPUTS_OFF;
	const float SixInputLines = 8.0f + (GameClient()->m_FastInputLog.Result().m_Valid ? 4.0f : 0.0f);
	const float InputsModeFieldsHeight = (InputsMode == SC_INPUTS_SIX ? SixInputLines : (InputsMode == SC_INPUTS_BEST ? 5.0f : 2.0f)) * (MarginSmall + LineSize);
	const float InputsExpandedTargetHeight = (MarginSmall + LineSize) + InputsModeFieldsHeight;
	const float InputsExpandedHeight = SC_MODULE_REVEAL(InputsEnabled, InputsExpandedTargetHeight, Client()->RenderFrameTime());
	const float InputsHeaderHeight = LineSize + MarginSmall + LineSize;
	const bool InputDebounceBlocked = GameClient()->m_Controls.IsInputDebounceBlocked();
	const float InputsFooterLines = g_Config.m_ClSubTickAiming ? 1.0f : 2.0f;
	const float InputsBlockHeight = InputsHeaderHeight + InputsExpandedHeight + InputsFooterLines * (MarginSmall + LineSize);

	CUIRect InputsBlock = NextGameplayBlock(InputsBlockHeight);

	CUIRect InputsBlockBg = InputsBlock;
	InputsBlockBg.w += BlockPadding;
	InputsBlockBg.h += BlockPadding;
	InputsBlockBg.x -= BlockPadding * 0.5f;
	InputsBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&InputsBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScInputs, &InputsBlockBg);

	InputsBlock.HSplitTop(LineSize, &Label, &InputsBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Inputs"), HeadlineFontSize);
	InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);

	InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
	{
		static CButtonContainer s_InputsEnabledButton;
		static int s_LastNonOffMode = SC_INPUTS_SIX;
		if(InputsEnabled)
			s_LastNonOffMode = InputsMode;
		if(DoButton_CheckBox(&s_InputsEnabledButton, ScLocalize("Enable Inputs"), InputsEnabled, &Content))
			g_Config.m_ScInputs = InputsEnabled ? SC_INPUTS_OFF : s_LastNonOffMode;
	}

	if(InputsExpandedHeight > 0.5f)
	{
		CUIRect Visible = InputsBlock;
		Visible.h = InputsExpandedHeight;
		Ui()->ClipEnable(&Visible);

		InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
		InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
		{
			static const int s_aModes[] = {SC_INPUTS_SIX, SC_INPUTS_FAST, SC_INPUTS_BEST, SC_INPUTS_SAIKO, SC_INPUTS_F, SC_INPUTS_CLOUD, SC_INPUTS_MEOW, SC_INPUTS_NEXT};
			const char *apModeNames[] = {"667 Input", ScLocalize("Fast Input"), ScLocalize("Best Input"), ScLocalize("Saiko Input"), ScLocalize("F Input"), ScLocalize("Cloud Input"), ScLocalize("Meow Input"), ScLocalize("Next Input")};
			const char *apModeTips[] = {
				ScLocalize("667 input: predicts your own tee ahead by an amount that follows your connection, up to the max offset. Inputs are sent the moment they change and server corrections are blended out."),
				ScLocalize("Fast input (TClient): predicts your movement a fixed number of milliseconds ahead so it feels more instant."),
				ScLocalize("Best input (BestClient): predicts your tee ahead by the offset, with smoothing, latency compensation and a choice of how positions are interpolated."),
				ScLocalize("Saiko input: sends your input as soon as a key changes instead of waiting for the next tick, and predicts your tee ahead by the offset."),
				ScLocalize("F input (BestClient): predicts up to two ticks ahead and carries the rest of the offset on with your tee's speed, smoothed so it doesn't jitter."),
				ScLocalize("Cloud input: keeps its own copy of your input and repredicts every frame from it. Other players are shown at most one tick ahead."),
				ScLocalize("Meow input (MeowClient): keeps its own copy of your input, repredicts as soon as it changes and shows your tee ahead by the offset."),
				ScLocalize("Next input (NovaClient): shows your tee ahead by the offset and predicts one tick further, so the hook is shown a tick ahead of the tee.")};
			int Selected = 0;
			for(int i = 0; i < (int)std::size(s_aModes); i++)
				if(s_aModes[i] == InputsMode)
					Selected = i;
			CUIRect ModeLabel, ModeSelect;
			Button.VSplitMid(&ModeLabel, &ModeSelect, MarginSmall);
			Ui()->DoLabel(&ModeLabel, ScLocalize("Fast input mode"), FontSize, TEXTALIGN_ML);
			static CUi::SDropDownState s_InputsModeState;
			static CScrollRegion s_InputsModeScrollRegion;
			s_InputsModeState.m_SelectionPopupContext.m_pScrollRegion = &s_InputsModeScrollRegion;
			const int NewSelected = Ui()->DoDropDown(&ModeSelect, Selected, apModeNames, (int)std::size(apModeNames), s_InputsModeState);
			if(NewSelected != Selected && NewSelected >= 0 && NewSelected < (int)std::size(s_aModes))
			{
				g_Config.m_ScInputs = s_aModes[NewSelected];
				if(s_aModes[NewSelected] == SC_INPUTS_NEXT && g_Config.m_ScNextInputAmount == 0)
				{
					int Amount = 0;
					switch(InputsMode)
					{
					case SC_INPUTS_FAST: Amount = g_Config.m_TcFastInputAmount * 5; break;
					case SC_INPUTS_MEOW: Amount = round_to_int(g_Config.m_ScMeowInputAmount / 10000.0f); break;
					case SC_INPUTS_SAIKO: Amount = g_Config.m_ScSaikoInputAmount; break;
					}
					g_Config.m_ScNextInputAmount = std::clamp(Amount, 0, 500);
				}
			}
			Ui()->DoToolTip(&s_InputsModeState.m_ButtonContainer, &ModeSelect, apModeTips[Selected]);
		}

		if(InputsMode == SC_INPUTS_SIX)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoTickAmountSlider(&g_Config.m_ScSixInputAmount, &Button, ScLocalize("Max prediction offset"), 0, 300);
			Ui()->DoToolTip(&g_Config.m_ScSixInputAmount, &Button, ScLocalize("The highest prediction offset 667 input may use, in ticks (1.00 = 20 ms). Higher feels more instant, but on a bad connection the tee gets corrected back more often."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			Ui()->DoScrollbarOption(&g_Config.m_ScSixInputSmoothing, &g_Config.m_ScSixInputSmoothing, &Button, ScLocalize("Correction smoothing"), 0, 100, &CUi::ms_LinearScrollbarScale, 0, "ms");
			Ui()->DoToolTip(&g_Config.m_ScSixInputSmoothing, &Button, ScLocalize("When the server disagrees with the prediction, the difference is faded out over this many milliseconds instead of snapping. 0 snaps instantly."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScSixInputAdaptive, &Content, ScLocalize("Lowers the offset automatically while the server keeps correcting your predictions, and raises it again once the connection is stable."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSixInputAdaptive, ScLocalize("Adaptive offset"), &g_Config.m_ScSixInputAdaptive, &Content, LineSize);

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScSixInputSubTick, &Content, ScLocalize("Starts the response from the exact moment inside the tick the key was pressed, instead of from the start of the next tick."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSixInputSubTick, ScLocalize("Sub-tick input timing"), &g_Config.m_ScSixInputSubTick, &Content, LineSize);

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScSixInputJumpEase, &Content, ScLocalize("Spreads the position change of a jump over one tick instead of showing it as a single jump."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSixInputJumpEase, ScLocalize("Smooth jump start"), &g_Config.m_ScSixInputJumpEase, &Content, LineSize);

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScSixInputOthers, &Content, ScLocalize("Also shows other players predicted ahead with 667 input."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSixInputOthers, ScLocalize("667 input others"), &g_Config.m_ScSixInputOthers, &Content, LineSize);

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Label, &InputsBlock);
			char aSixStatus[128];
			str_format(aSixStatus, sizeof(aSixStatus), ScLocalize("Active offset: %.2f ticks · avg correction: %.1f"), GameClient()->m_SixInput.OffsetTicks(), GameClient()->m_SixInput.AverageError());
			TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
			Ui()->DoLabel(&Label, aSixStatus, 11.0f, TEXTALIGN_ML);
			TextRender()->TextColor(TextRender()->DefaultTextColor());

			CFastInputLog &InputLog = GameClient()->m_FastInputLog;
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			static CButtonContainer s_CalibrateButton;
			if(InputLog.Calibrating())
			{
				char aCalibrating[128];
				str_format(aCalibrating, sizeof(aCalibrating), ScLocalize("Finding your best input… %d%% (click to cancel)"), (int)(InputLog.CalibrationProgress() * 100.0f));
				if(DoButton_Menu(&s_CalibrateButton, aCalibrating, 1, &Button))
					InputLog.CancelCalibration();
			}
			else if(DoButton_Menu(&s_CalibrateButton, ScLocalize("Find your best input"), 0, &Button))
			{
				InputLog.StartCalibration();
				if(InputLog.Calibrating() && Client()->State() == IClient::STATE_ONLINE)
					SetActive(false);
			}
			Ui()->DoToolTip(&s_CalibrateButton, &Button, ScLocalize("Play normally for two minutes of movement. Cecen Client measures your inputs and connection and suggests the most stable 667 input settings for you."));

			const CFastInputLog::SResult &Result = InputLog.Result();
			if(Result.m_Valid)
			{
				char aLine[256];
				InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
				InputsBlock.HSplitTop(LineSize, &Label, &InputsBlock);
				str_format(aLine, sizeof(aLine), ScLocalize("Best for you: offset %.2f · smoothing %d ms · adaptive %s · smooth jump %s"), Result.m_Amount / 100.0f, Result.m_Smoothing, Result.m_Adaptive ? ScLocalize("on") : ScLocalize("off"), Result.m_JumpEase ? ScLocalize("on") : ScLocalize("off"));
				TextRender()->TextColor(0.45f, 0.8f, 1.0f, 1.0f);
				Ui()->DoLabel(&Label, aLine, 12.0f, TEXTALIGN_ML);
				TextRender()->TextColor(TextRender()->DefaultTextColor());

				InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
				InputsBlock.HSplitTop(LineSize, &Label, &InputsBlock);
				str_format(aLine, sizeof(aLine), ScLocalize("Ping %.0f ms, jitter %.1f ms · worst input jump %.1f units · %.2f corrections/s"), Result.m_PingMs, Result.m_JitterMs, Result.m_ShiftWorst, Result.m_CorrectionsPerSec);
				TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.6f);
				Ui()->DoLabel(&Label, aLine, 11.0f, TEXTALIGN_ML);

				InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
				InputsBlock.HSplitTop(LineSize, &Label, &InputsBlock);
				if(!Result.m_EnoughData)
					str_format(aLine, sizeof(aLine), ScLocalize("Only %.0f s of movement was recorded, this is a rough guess."), Result.m_MovingSeconds);
				else if(Result.m_Lost > 0 || Result.m_AimDrift > 2.0f || Result.m_SnapTap)
					str_format(aLine, sizeof(aLine), ScLocalize("Apply also fixes: %d lost presses, %.1f° aim drift%s"), Result.m_Lost, Result.m_AimDrift, Result.m_SnapTap ? ScLocalize(", A+D overlap (Snap Tap)") : "");
				else
					str_format(aLine, sizeof(aLine), ScLocalize("No lost presses, no aim drift, %d server mismatches."), Result.m_ServerMismatches);
				Ui()->DoLabel(&Label, aLine, 11.0f, TEXTALIGN_ML);
				TextRender()->TextColor(TextRender()->DefaultTextColor());

				InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
				InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
				CUIRect ApplyButton, DismissButton;
				Button.VSplitMid(&ApplyButton, &DismissButton, MarginSmall);
				static CButtonContainer s_ApplyResultButton, s_DismissResultButton;
				if(DoButton_Menu(&s_ApplyResultButton, ScLocalize("Apply"), 0, &ApplyButton))
					InputLog.ApplyResult();
				if(DoButton_Menu(&s_DismissResultButton, ScLocalize("Dismiss"), 0, &DismissButton))
					InputLog.ClearResult();
			}
		}
		else if(InputsMode == SC_INPUTS_FAST)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoSliderWithScaledValue(&g_Config.m_TcFastInputAmount, &g_Config.m_TcFastInputAmount, &Button, ScLocalize("Prediction offset"), 1, 40, 1, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_NOCLAMPVALUE, "ms");
			Ui()->DoToolTip(&g_Config.m_TcFastInputAmount, &Button, ScLocalize("How far ahead your movement is predicted, in ms. Higher feels faster, but the tee jumps back more when the server corrects it."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_TcFastInputOthers, &Content, ScLocalize("Also predicts other players ahead by the same amount."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_TcFastInputOthers, ScLocalize("Fast Input others"), &g_Config.m_TcFastInputOthers, &Content, LineSize);
		}
		else if(InputsMode == SC_INPUTS_BEST)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoTickAmountSlider(&g_Config.m_ScBestInputAmount, &Button, ScLocalize("Prediction offset"), 0, 1000);
			Ui()->DoToolTip(&g_Config.m_ScBestInputAmount, &Button, ScLocalize("Prediction offset in ticks (1.00 = 20 ms)."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			Ui()->DoScrollbarOption(&g_Config.m_ScBestInputSmoothing, &g_Config.m_ScBestInputSmoothing, &Button, ScLocalize("Smoothing"), 0, 100, &CUi::ms_LinearScrollbarScale, 0, "%");
			Ui()->DoToolTip(&g_Config.m_ScBestInputSmoothing, &Button, ScLocalize("Lowers the offset for a calmer tee: 100% halves it."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			Ui()->DoScrollbarOption(&g_Config.m_ScBestInputLatencyComp, &g_Config.m_ScBestInputLatencyComp, &Button, ScLocalize("Latency compensation"), 0, 50, &CUi::ms_LinearScrollbarScale, 0, "%");
			Ui()->DoToolTip(&g_Config.m_ScBestInputLatencyComp, &Button, ScLocalize("Raises the offset by this much to make up for a slow connection."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			{
				CUIRect InterpolationLabel, InterpolationSelect;
				Button.VSplitMid(&InterpolationLabel, &InterpolationSelect, MarginSmall);
				Ui()->DoLabel(&InterpolationLabel, ScLocalize("Interpolation"), FontSize, TEXTALIGN_ML);
				const char *apInterpolation[] = {ScLocalize("Linear"), ScLocalize("Cubic"), ScLocalize("Smooth")};
				static CUi::SDropDownState s_BestInterpolationState;
				static CScrollRegion s_BestInterpolationScrollRegion;
				s_BestInterpolationState.m_SelectionPopupContext.m_pScrollRegion = &s_BestInterpolationScrollRegion;
				const int Current = std::clamp(g_Config.m_ScBestInputInterpolation, 1, 3) - 1;
				g_Config.m_ScBestInputInterpolation = Ui()->DoDropDown(&InterpolationSelect, Current, apInterpolation, (int)std::size(apInterpolation), s_BestInterpolationState) + 1;
				Ui()->DoToolTip(&s_BestInterpolationState.m_ButtonContainer, &InterpolationSelect, ScLocalize("How the tee moves between ticks: linear, cubic (eases in and out), or smooth (cubic only when moving fast)."));
			}

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScBestInputOthers, &Content, ScLocalize("Also predicts other players ahead with Best input."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScBestInputOthers, ScLocalize("Best input others"), &g_Config.m_ScBestInputOthers, &Content, LineSize);
		}
		else if(InputsMode == SC_INPUTS_SAIKO)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoTickAmountSlider(&g_Config.m_ScSaikoInputAmount, &Button, ScLocalize("Prediction offset"), 0, 500);
			Ui()->DoToolTip(&g_Config.m_ScSaikoInputAmount, &Button, ScLocalize("Prediction offset in ticks (1.00 = 20 ms)."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScSaikoInputOthers, &Content, ScLocalize("Also predicts other players ahead with Saiko input."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSaikoInputOthers, ScLocalize("Saiko input others"), &g_Config.m_ScSaikoInputOthers, &Content, LineSize);
		}
		else if(InputsMode == SC_INPUTS_F)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoTickAmountSlider(&g_Config.m_ScFInputAmount, &Button, ScLocalize("Prediction offset"), 0, 5000, 1000);
			Ui()->DoToolTip(&g_Config.m_ScFInputAmount, &Button, ScLocalize("Prediction offset in ticks (1.00 = 20 ms)."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScFInputOthers, &Content, ScLocalize("Also predicts other players ahead with F input."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFInputOthers, ScLocalize("F input others"), &g_Config.m_ScFInputOthers, &Content, LineSize);
		}
		else if(InputsMode == SC_INPUTS_CLOUD)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoTickAmountSlider(&g_Config.m_ScCloudInputAmount, &Button, ScLocalize("Prediction offset"), 0, 500);
			Ui()->DoToolTip(&g_Config.m_ScCloudInputAmount, &Button, ScLocalize("Prediction offset in ticks (1.00 = 20 ms)."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScCloudInputOthers, &Content, ScLocalize("Also shows other players one tick ahead."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCloudInputOthers, ScLocalize("Cloud input others"), &g_Config.m_ScCloudInputOthers, &Content, LineSize);
		}
		else if(InputsMode == SC_INPUTS_MEOW)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoTickAmountSlider(&g_Config.m_ScMeowInputAmount, &Button, ScLocalize("Prediction offset"), 0, 5000000, 1000000);
			Ui()->DoToolTip(&g_Config.m_ScMeowInputAmount, &Button, ScLocalize("Prediction offset in ticks (1.00 = 20 ms)."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScMeowInputOthers, &Content, ScLocalize("Also predicts other players ahead with Meow input."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMeowInputOthers, ScLocalize("Apply to other tees"), &g_Config.m_ScMeowInputOthers, &Content, LineSize);
		}
		else if(InputsMode == SC_INPUTS_NEXT)
		{
			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Button, &InputsBlock);
			DoTickAmountSlider(&g_Config.m_ScNextInputAmount, &Button, ScLocalize("Prediction offset"), 0, 500);
			Ui()->DoToolTip(&g_Config.m_ScNextInputAmount, &Button, ScLocalize("Prediction offset in ticks (1.00 = 20 ms)."));

			InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
			InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
			Ui()->DoToolTip(&g_Config.m_ScNextInputOthers, &Content, ScLocalize("Also predicts other players ahead with Next input."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScNextInputOthers, ScLocalize("Apply to other tees"), &g_Config.m_ScNextInputOthers, &Content, LineSize);
		}

		Ui()->ClipDisable();
	}

	InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
	InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
	Ui()->DoToolTip(&g_Config.m_ClSubTickAiming, &Content, ScLocalize("Sends your exact mouse position between ticks, so hook and fire aim where the cursor was when you clicked."));
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClSubTickAiming, ScLocalize("Sub-Tick aiming"), &g_Config.m_ClSubTickAiming, &Content, LineSize);

	if(!g_Config.m_ClSubTickAiming)
	{
		InputsBlock.HSplitTop(MarginSmall, nullptr, &InputsBlock);
		InputsBlock.HSplitTop(LineSize, &Content, &InputsBlock);
		Ui()->DoToolTip(&g_Config.m_TcFastInputRepredictHook, &Content, ScLocalize("Repredicts when you change the hook direction in the middle of a tick. Hooks are more accurate, but it can cost FPS."));
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_TcFastInputRepredictHook, ScLocalize("Repredict on mid-tick hook direction change (may lag)"), &g_Config.m_TcFastInputRepredictHook, &Content, LineSize);
	}

	// 667client: the Responsive input profile, its options apply while it is on and your own values come back when it is off.
	// Input Debounce lives here too: it is the profile's way of keeping short presses, so it has one switch.
	{
		const bool ProfileOn = g_Config.m_ScResponsiveInput != 0;
		const float DescriptionH = LineSize;
		const float DebounceH = MarginSmall + LineSize + (InputDebounceBlocked ? MarginSmall + LineSize : 0.0f);
		const float OptionsTarget = 2.0f * (MarginSmall + LineSize);
		const float OptionsH = SC_MODULE_REVEAL(ProfileOn, OptionsTarget, Client()->RenderFrameTime());
		CUIRect ProfileBlock = NextGameplayBlock(LineSize + MarginSmall + LineSize + MarginSmall + DescriptionH + DebounceH + OptionsH);
		CUIRect ProfileBg = ProfileBlock;
		ProfileBg.w += BlockPadding;
		ProfileBg.h += BlockPadding;
		ProfileBg.x -= BlockPadding * 0.5f;
		ProfileBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&ProfileBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScResponsiveInput, &ProfileBg);

		ProfileBlock.HSplitTop(LineSize, &Label, &ProfileBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("Responsive input profile"), HeadlineFontSize);
		ProfileBlock.HSplitTop(MarginSmall, nullptr, &ProfileBlock);
		ProfileBlock.HSplitTop(LineSize, &Content, &ProfileBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScResponsiveInput, (g_Config.m_ScResponsiveInput ? ScLocalize("Enabled") : ScLocalize("Disabled")), &g_Config.m_ScResponsiveInput, &Content, LineSize);
		ProfileBlock.HSplitTop(MarginSmall, nullptr, &ProfileBlock);
		ProfileBlock.HSplitTop(DescriptionH, &Label, &ProfileBlock);
		{
			SLabelProperties Props;
			Props.m_MaxWidth = Label.w;
			Props.m_EllipsisAtEnd = true;
			TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
			Ui()->DoLabel(&Label, ScLocalize("Custom response profile; turning it off restores your saved base settings."), FontSize * 0.85f, TEXTALIGN_ML, Props);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
		ProfileBlock.HSplitTop(MarginSmall, nullptr, &ProfileBlock);
		ProfileBlock.HSplitTop(LineSize, &Content, &ProfileBlock);
		Ui()->DoToolTip(&g_Config.m_ScInputDebounce, &Content, ScLocalize("Keeps key presses shorter than one game tick (20 ms), so very fast taps of A, D, jump or hook are never lost."));
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScInputDebounce, ScLocalize("Input Debounce"), &g_Config.m_ScInputDebounce, &Content, LineSize);
		if(InputDebounceBlocked)
		{
			ProfileBlock.HSplitTop(MarginSmall, nullptr, &ProfileBlock);
			ProfileBlock.HSplitTop(LineSize, &Label, &ProfileBlock);
			TextRender()->TextColor(1.0f, 0.4f, 0.4f, 1.0f);
			Ui()->DoLabel(&Label, ScLocalize("Looks like you're on a server where this feature is forbidden"), FontSize * 0.85f, TEXTALIGN_ML);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
		if(OptionsH > 0.5f)
		{
			CUIRect Visible = ProfileBlock;
			Visible.h = OptionsH;
			Ui()->ClipEnable(&Visible);
			ProfileBlock.HSplitTop(MarginSmall, nullptr, &ProfileBlock);
			ProfileBlock.HSplitTop(LineSize, &Content, &ProfileBlock);
			Ui()->DoToolTip(&g_Config.m_ScResponsiveLinear, &Content, ScLocalize("Draws your tee with straight blending between ticks, without the easing curves of 667 input (jump ease) and Best input."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScResponsiveLinear, ScLocalize("Linear visual interpolation"), &g_Config.m_ScResponsiveLinear, &Content, LineSize);
			ProfileBlock.HSplitTop(MarginSmall, nullptr, &ProfileBlock);
			ProfileBlock.HSplitTop(LineSize, &Content, &ProfileBlock);
			Ui()->DoToolTip(&g_Config.m_ScResponsiveSmooth, &Content, ScLocalize("When the server moves your tee a little against the prediction, the difference fades out over about 45 ms instead of snapping. Big corrections still snap. 667 input uses its own correction smoothing."));
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScResponsiveSmooth, ScLocalize("Smooth small prediction corrections (experimental)"), &g_Config.m_ScResponsiveSmooth, &Content, LineSize);
			Ui()->ClipDisable();
		}
	}

	const bool AutoMarginExpanded = g_Config.m_ScAutoMargin != 0;
	const float AutoMarginHeaderHeight = LineSize + MarginSmall + LineSize;
	const float AutoMarginExpandedTargetHeight = 3.0f * (MarginSmall + LineSize);
	const float AutoMarginExpandedHeight = SC_MODULE_REVEAL(AutoMarginExpanded, AutoMarginExpandedTargetHeight, Client()->RenderFrameTime());
	const float AutoMarginBlockHeight = AutoMarginHeaderHeight + AutoMarginExpandedHeight;

	CUIRect AutoMarginBlock = NextGameplayBlock(AutoMarginBlockHeight);

	CUIRect AutoMarginBlockBg = AutoMarginBlock;
	AutoMarginBlockBg.w += BlockPadding;
	AutoMarginBlockBg.h += BlockPadding;
	AutoMarginBlockBg.x -= BlockPadding * 0.5f;
	AutoMarginBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&AutoMarginBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScAutoMargin, &AutoMarginBlockBg);

	AutoMarginBlock.HSplitTop(LineSize, &Label, &AutoMarginBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Auto margin"), HeadlineFontSize);
	AutoMarginBlock.HSplitTop(MarginSmall, nullptr, &AutoMarginBlock);

	AutoMarginBlock.HSplitTop(LineSize, &Content, &AutoMarginBlock);
	Ui()->DoToolTip(&g_Config.m_ScAutoMargin, &Content, ScLocalize("Sets the DDNet prediction margin from your connection: the server tells the client how early each input arrived, and the margin follows how much that changes. It rises at once when your connection gets worse and comes down slowly when it is stable again. Your old margin comes back when you turn it off."));
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScAutoMargin, (g_Config.m_ScAutoMargin ? ScLocalize("Enabled") : ScLocalize("Disabled")), &g_Config.m_ScAutoMargin, &Content, LineSize);

	if(AutoMarginExpandedHeight > 0.5f)
	{
		CUIRect Visible = AutoMarginBlock;
		Visible.h = AutoMarginExpandedHeight;
		Ui()->ClipEnable(&Visible);

		AutoMarginBlock.HSplitTop(MarginSmall, nullptr, &AutoMarginBlock);
		AutoMarginBlock.HSplitTop(LineSize, &Button, &AutoMarginBlock);
		Ui()->DoScrollbarOption(&g_Config.m_ScAutoMarginMin, &g_Config.m_ScAutoMarginMin, &Button, ScLocalize("Lowest margin"), 1, 50, &CUi::ms_LinearScrollbarScale, 0, "ms");
		Ui()->DoToolTip(&g_Config.m_ScAutoMarginMin, &Button, ScLocalize("Auto margin never goes below this. Lower adds less delay on a clean connection."));

		AutoMarginBlock.HSplitTop(MarginSmall, nullptr, &AutoMarginBlock);
		AutoMarginBlock.HSplitTop(LineSize, &Button, &AutoMarginBlock);
		Ui()->DoScrollbarOption(&g_Config.m_ScAutoMarginMax, &g_Config.m_ScAutoMarginMax, &Button, ScLocalize("Highest margin"), 10, 150, &CUi::ms_LinearScrollbarScale, 0, "ms");
		Ui()->DoToolTip(&g_Config.m_ScAutoMarginMax, &Button, ScLocalize("Auto margin never goes above this, even when the connection is very unstable."));

		AutoMarginBlock.HSplitTop(MarginSmall, nullptr, &AutoMarginBlock);
		AutoMarginBlock.HSplitTop(LineSize, &Label, &AutoMarginBlock);
		char aStatus[128];
		ColorRGBA StatusColor(1.0f, 1.0f, 1.0f, 0.6f);
		const CBcAutoMargin &AutoMargin = GameClient()->m_ScAutoMargin;
		if(Client()->State() != IClient::STATE_ONLINE)
			str_copy(aStatus, ScLocalize("Starts measuring once you join a server"));
		else if(!Client()->CustomPredictionMarginSupported())
		{
			str_copy(aStatus, ScLocalize("This server uses a fixed 10 ms margin"));
			StatusColor = ColorRGBA(1.0f, 0.6f, 0.4f, 0.9f);
		}
		else if(!AutoMargin.HasData())
			str_copy(aStatus, ScLocalize("Measuring your connection..."));
		else
			str_format(aStatus, sizeof(aStatus), "%s: %d ms  ·  %s: %d ms  ·  %s: %.1f%%", ScLocalize("Margin"), g_Config.m_ClPredictionMargin, ScLocalize("Jitter"), AutoMargin.Jitter(), ScLocalize("Late inputs"), AutoMargin.LatePercent());
		TextRender()->TextColor(StatusColor);
		Ui()->DoLabel(&Label, aStatus, FontSize * 0.85f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());

		Ui()->ClipDisable();
	}

	const bool SnapTapBlocked = GameClient()->m_SnapTap.IsBlockedByCommunity();
	const bool SnapTapExpanded = g_Config.m_ScSnapTap != 0;
	const float SnapTapHeaderHeight = LineSize + MarginSmall + LineSize;
	const float SnapTapExpandedTargetHeight = MarginSmall + LineSize;
	const float SnapTapExpandedHeight = SC_MODULE_REVEAL(SnapTapExpanded, SnapTapExpandedTargetHeight, Client()->RenderFrameTime());
	const float SnapTapBlockedHintHeight = SnapTapBlocked ? (MarginSmall + LineSize) : 0.0f;
	const float SnapTapBlockHeight = SnapTapHeaderHeight + SnapTapExpandedHeight + SnapTapBlockedHintHeight;

	CUIRect SnapTapBlock = NextGameplayBlock(SnapTapBlockHeight);

	CUIRect SnapTapBlockBg = SnapTapBlock;
	SnapTapBlockBg.w += BlockPadding;
	SnapTapBlockBg.h += BlockPadding;
	SnapTapBlockBg.x -= BlockPadding * 0.5f;
	SnapTapBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&SnapTapBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScSnapTap, &SnapTapBlockBg);

	SnapTapBlock.HSplitTop(LineSize, &Label, &SnapTapBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Snap Tap"), HeadlineFontSize);
	SnapTapBlock.HSplitTop(MarginSmall, nullptr, &SnapTapBlock);

	SnapTapBlock.HSplitTop(LineSize, &Content, &SnapTapBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScSnapTap, (g_Config.m_ScSnapTap ? ScLocalize("Enabled") : ScLocalize("Disabled")), &g_Config.m_ScSnapTap, &Content, LineSize);

	if(SnapTapExpandedHeight > 0.5f)
	{
		CUIRect Visible = SnapTapBlock;
		Visible.h = SnapTapExpandedHeight;
		Ui()->ClipEnable(&Visible);

		SnapTapBlock.HSplitTop(MarginSmall, nullptr, &SnapTapBlock);
		SnapTapBlock.HSplitTop(LineSize, &Button, &SnapTapBlock);

		const int Min = 0;
		const int Max = 200;
		int Value = std::clamp(g_Config.m_ScSnapTapDelay, Min, Max);
		const int Increment = std::max(1, (Max - Min) / 35);
		if(Input()->ModifierIsPressed() && Input()->KeyPress(KEY_MOUSE_WHEEL_UP) && Ui()->MouseInside(&Button))
			Value = std::clamp(Value + Increment, Min, Max);
		if(Input()->ModifierIsPressed() && Input()->KeyPress(KEY_MOUSE_WHEEL_DOWN) && Ui()->MouseInside(&Button))
			Value = std::clamp(Value - Increment, Min, Max);

		char aBuf[256];
		if(Value == 0)
			str_format(aBuf, sizeof(aBuf), "%s: %s", ScLocalize("Delay"), ScLocalize("Off"));
		else
			str_format(aBuf, sizeof(aBuf), "%s: %dms", ScLocalize("Delay"), Value);
		CUIRect DelayLabel, ScrollBar;
		Button.VSplitMid(&DelayLabel, &ScrollBar, std::min(10.0f, Button.w * 0.05f));
		Ui()->DoLabel(&DelayLabel, aBuf, std::min(DelayLabel.h, 22.0f) * CUi::ms_FontmodHeight * 0.8f, TEXTALIGN_ML);

		const float Rel = (Value - Min) / (float)(Max - Min);
		const float NewRel = Ui()->DoScrollbarH(&g_Config.m_ScSnapTapDelay, &ScrollBar, Rel, nullptr, nullptr);
		Value = (int)(Min + NewRel * (Max - Min) + 0.5f);
		g_Config.m_ScSnapTapDelay = std::clamp(Value, Min, Max);

		Ui()->ClipDisable();
	}

	if(SnapTapBlocked)
	{
		SnapTapBlock.HSplitTop(MarginSmall, nullptr, &SnapTapBlock);
		SnapTapBlock.HSplitTop(LineSize, &Label, &SnapTapBlock);
		TextRender()->TextColor(1.0f, 0.4f, 0.4f, 1.0f);
		Ui()->DoLabel(&Label, ScLocalize("Looks like you're on a server where this feature is forbidden"), FontSize, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	// 667client: zero delay, off where Snap Tap is forbidden too
	{
		CUIRect ZeroDelayBlock = NextGameplayBlock(LineSize + MarginSmall + LineSize + MarginSmall + LineSize + (SnapTapBlocked ? MarginSmall + LineSize : 0.0f));
		CUIRect ZeroDelayBg = ZeroDelayBlock;
		ZeroDelayBg.w += BlockPadding;
		ZeroDelayBg.h += BlockPadding;
		ZeroDelayBg.x -= BlockPadding * 0.5f;
		ZeroDelayBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&ZeroDelayBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScZeroDelay, &ZeroDelayBg);

		ZeroDelayBlock.HSplitTop(LineSize, &Label, &ZeroDelayBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("Zero delay"), HeadlineFontSize);
		ZeroDelayBlock.HSplitTop(MarginSmall, nullptr, &ZeroDelayBlock);
		ZeroDelayBlock.HSplitTop(LineSize, &Content, &ZeroDelayBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScZeroDelay, (g_Config.m_ScZeroDelay ? ScLocalize("Enabled") : ScLocalize("Disabled")), &g_Config.m_ScZeroDelay, &Content, LineSize);
		ZeroDelayBlock.HSplitTop(MarginSmall, nullptr, &ZeroDelayBlock);
		ZeroDelayBlock.HSplitTop(LineSize, &Label, &ZeroDelayBlock);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
		Ui()->DoLabel(&Label, ScLocalize("Moves, jumps, hooks and shots go to the server the moment you press, not with the next tick"), FontSize * 0.85f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
		if(SnapTapBlocked)
		{
			ZeroDelayBlock.HSplitTop(MarginSmall, nullptr, &ZeroDelayBlock);
			ZeroDelayBlock.HSplitTop(LineSize, &Label, &ZeroDelayBlock);
			TextRender()->TextColor(1.0f, 0.4f, 0.4f, 1.0f);
			Ui()->DoLabel(&Label, ScLocalize("Looks like you're on a server where this feature is forbidden"), FontSize, TEXTALIGN_ML);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
	}

	// 667client: hook visual response, with a preview of the real hook (grey) and the one you see
	{
		const float PreviewH = 22.0f;
		CUIRect HookBlock = NextGameplayBlock(LineSize + MarginSmall + LineSize + MarginSmall + PreviewH + MarginSmall + LineSize);
		CUIRect HookBg = HookBlock;
		HookBg.w += BlockPadding;
		HookBg.h += BlockPadding;
		HookBg.x -= BlockPadding * 0.5f;
		HookBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&HookBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScHookVisualResponse, &HookBg);

		HookBlock.HSplitTop(LineSize, &Label, &HookBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("Hook visual response"), HeadlineFontSize);
		HookBlock.HSplitTop(MarginSmall, nullptr, &HookBlock);
		HookBlock.HSplitTop(LineSize, &Button, &HookBlock);
		Ui()->DoScrollbarOption(&g_Config.m_ScHookVisualResponse, &g_Config.m_ScHookVisualResponse, &Button, ScLocalize("Scale"), 100, 300, &CUi::ms_LinearScrollbarScale, 0u, "%");
		Ui()->DoToolTip(&g_Config.m_ScHookVisualResponse, &Button, ScLocalize("Your flying hook is drawn this much further along its way, never past the first wall. Only what you see changes: the hook still grabs when the server says so. 100% is off."));

		CUIRect Preview;
		HookBlock.HSplitTop(MarginSmall, nullptr, &HookBlock);
		HookBlock.HSplitTop(PreviewH, &Preview, &HookBlock);
		Preview.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.22f), IGraphics::CORNER_ALL, 6.0f);
		Preview.Margin(9.0f, &Preview);
		Preview.HMargin((Preview.h - 4.0f) / 2.0f, &Preview);
		Preview.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.08f), IGraphics::CORNER_ALL, 2.0f);
		// one throw slowed down: it flies out, stays a moment and starts again
		const float Cycle = std::fmod(Client()->LocalTime(), 1.6f);
		const float Real = std::clamp(Cycle / 0.9f, 0.0f, 1.0f);
		const float Shown = std::min(1.0f, Real * g_Config.m_ScHookVisualResponse / 100.0f);
		const CUIRect ShownBar = {Preview.x, Preview.y, Preview.w * Shown, Preview.h};
		ShownBar.Draw(SixClientUiTheme::CecenUiAccent(0.85f), IGraphics::CORNER_ALL, 2.0f);
		const CUIRect RealMark = {Preview.x + Preview.w * Real - 1.0f, Preview.y - 3.0f, 2.0f, Preview.h + 6.0f};
		RealMark.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.75f), IGraphics::CORNER_ALL, 1.0f);

		HookBlock.HSplitTop(MarginSmall, nullptr, &HookBlock);
		HookBlock.HSplitTop(LineSize, &Label, &HookBlock);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
		Ui()->DoLabel(&Label, ScLocalize("Bar: the hook you see, line: where it really is"), FontSize * 0.85f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	// the TClient anti latency options live here since they are about how inputs are predicted
	const char *apLatencyTitles[] = {TCLocalize("Anti Latency Tools")};
	const void *apLatencyIds[] = {&g_Config.m_TcRemoveAnti};
	for(int LatencyBlock = 0; LatencyBlock < 1; ++LatencyBlock)
	{
		CUIRect Block = NextGameplayBlock(LineSize + MarginSmall + TClientAntiLatencyHeight(LatencyBlock));
		CUIRect BlockBg = Block;
		BlockBg.w += BlockPadding;
		BlockBg.h += BlockPadding;
		BlockBg.x -= BlockPadding * 0.5f;
		BlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&BlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(apLatencyIds[LatencyBlock], &BlockBg);

		Block.HSplitTop(LineSize, &Label, &Block);
		DoSettingsBlockTitle(&Label, apLatencyTitles[LatencyBlock], HeadlineFontSize);
		Block.HSplitTop(MarginSmall, nullptr, &Block);
		RenderTClientAntiLatency(LatencyBlock, Block);
	}

	// 667client: AntiPing smoothing, DDNet's smoothing of other tees or TClient's newer one
	{
		const bool SmoothOn = g_Config.m_ClAntiPingSmooth || g_Config.m_TcAntiPingImproved;
		const bool Improved = g_Config.m_TcAntiPingImproved != 0;
		const float DescriptionH = 2.0f * FontSize * 0.85f * 1.35f;
		const float OptionsTarget = (MarginSmall + LineSize) + (Improved ? 3.0f * (MarginSmall + LineSize) : 0.0f);
		const float OptionsH = SC_MODULE_REVEAL(SmoothOn, OptionsTarget, Client()->RenderFrameTime());
		CUIRect SmoothBlock = NextGameplayBlock(LineSize + MarginSmall + LineSize + MarginSmall + DescriptionH + OptionsH);
		CUIRect SmoothBg = SmoothBlock;
		SmoothBg.w += BlockPadding;
		SmoothBg.h += BlockPadding;
		SmoothBg.x -= BlockPadding * 0.5f;
		SmoothBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&SmoothBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_TcAntiPingImproved, &SmoothBg);

		SmoothBlock.HSplitTop(LineSize, &Label, &SmoothBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("AntiPing smoothing"), HeadlineFontSize);
		SmoothBlock.HSplitTop(MarginSmall, nullptr, &SmoothBlock);
		SmoothBlock.HSplitTop(LineSize, &Content, &SmoothBlock);
		static CButtonContainer s_AntiPingSmoothButton;
		if(DoButton_CheckBox(&s_AntiPingSmoothButton, (SmoothOn ? ScLocalize("Enabled") : ScLocalize("Disabled")), SmoothOn, &Content))
		{
			if(SmoothOn)
			{
				g_Config.m_ClAntiPingSmooth = 0;
				g_Config.m_TcAntiPingImproved = 0;
			}
			else
			{
				// smoothing works on predicted tees, so antiping comes on with it
				g_Config.m_ClAntiPingSmooth = 1;
				g_Config.m_ClAntiPing = 1;
			}
		}
		Ui()->DoToolTip(&s_AntiPingSmoothButton, &Content, ScLocalize("Also turns on antiping (cl_antiping), which it needs."));
		SmoothBlock.HSplitTop(MarginSmall, nullptr, &SmoothBlock);
		SmoothBlock.HSplitTop(DescriptionH, &Label, &SmoothBlock);
		{
			SLabelProperties Props;
			Props.m_MaxWidth = Label.w;
			TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
			Ui()->DoLabel(&Label, ScLocalize("High ping makes remote tees arrive in delayed position updates. Their movement can look like short jumps, which makes close touches and precise positioning harder to read."), FontSize * 0.85f, TEXTALIGN_TL, Props);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
		if(OptionsH > 0.5f)
		{
			CUIRect Visible = SmoothBlock;
			Visible.h = OptionsH;
			Ui()->ClipEnable(&Visible);
			SmoothBlock.HSplitTop(MarginSmall, nullptr, &SmoothBlock);
			SmoothBlock.HSplitTop(LineSize, &Content, &SmoothBlock);
			static CButtonContainer s_ImprovedButton;
			if(DoButton_CheckBox(&s_ImprovedButton, TCLocalize("Use new smoothing algorithm"), Improved, &Content))
			{
				// the two algorithms don't work together
				g_Config.m_TcAntiPingImproved = Improved ? 0 : 1;
				g_Config.m_ClAntiPingSmooth = Improved ? 1 : 0;
			}
			if(Improved)
			{
				SmoothBlock.HSplitTop(MarginSmall, nullptr, &SmoothBlock);
				SmoothBlock.HSplitTop(LineSize, &Content, &SmoothBlock);
				DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_TcAntiPingStableDirection, TCLocalize("Optimistic prediction in stable direction"), &g_Config.m_TcAntiPingStableDirection, &Content, LineSize);
				SmoothBlock.HSplitTop(MarginSmall, nullptr, &SmoothBlock);
				SmoothBlock.HSplitTop(LineSize, &Content, &SmoothBlock);
				DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_TcAntiPingNegativeBuffer, TCLocalize("Remember instability for longer"), &g_Config.m_TcAntiPingNegativeBuffer, &Content, LineSize);
				SmoothBlock.HSplitTop(MarginSmall, nullptr, &SmoothBlock);
				SmoothBlock.HSplitTop(LineSize, &Button, &SmoothBlock);
				Ui()->DoScrollbarOption(&g_Config.m_TcAntiPingUncertaintyScale, &g_Config.m_TcAntiPingUncertaintyScale, &Button, TCLocalize("Uncertainty duration"), 50, 400, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_NOCLAMPVALUE, "%");
			}
			Ui()->ClipDisable();
		}
	}

	const float LeftColumnEndY = LeftColumn.y;
	const float RightColumnEndY = RightColumn.y;
	CUIRect GameplayScrollContentRect;
	GameplayScrollContentRect.x = GameplayScrollContentX;
	GameplayScrollContentRect.y = std::max(LeftColumnEndY, RightColumnEndY) + MarginSmall * 2.0f;
	GameplayScrollContentRect.w = GameplayScrollContentW;
	GameplayScrollContentRect.h = 0.0f;
	s_InputsScrollRegion.AddRect(GameplayScrollContentRect);
	EndSettingsBlock();
	s_InputsScrollRegion.End();
}

namespace
{
	// live frame statistics of the performance page, in memory only. In game they come from the frames
	// played with the menu closed, so the menu's own frame rate does not show up in them.
	class CPerformanceStats
	{
	public:
		static constexpr int NUM_FRAMES = 180;
		static constexpr int NUM_BUCKETS = 20;
		static constexpr float BUCKET_SECONDS = 0.25f;

		void Sample(float FrameTime)
		{
			const int64_t Now = time_get();
			if(m_LastSample == 0 || Now - m_LastSample > time_freq())
				*this = CPerformanceStats();
			m_LastSample = Now;
			FrameTime = std::max(FrameTime, 0.00001f);
			m_aFrameTimes[m_FrameIndex] = FrameTime;
			m_FrameIndex = (m_FrameIndex + 1) % NUM_FRAMES;
			m_NumFrames = std::min(m_NumFrames + 1, NUM_FRAMES);
			m_Smoothed = m_Smoothed <= 0.0f ? FrameTime : m_Smoothed * 0.92f + FrameTime * 0.08f;
			m_BucketTime += FrameTime;
			++m_BucketFrames;
			if(m_BucketTime >= BUCKET_SECONDS)
			{
				m_aBucketTime[m_BucketIndex] = m_BucketTime;
				m_aBucketFrames[m_BucketIndex] = m_BucketFrames;
				m_BucketIndex = (m_BucketIndex + 1) % NUM_BUCKETS;
				m_NumBuckets = std::min(m_NumBuckets + 1, NUM_BUCKETS);
				m_BucketTime = 0.0f;
				m_BucketFrames = 0;
			}
		}

		float Fps() const { return m_Smoothed > 0.0f ? 1.0f / m_Smoothed : 0.0f; }
		float FrameTimeMs() const { return m_Smoothed * 1000.0f; }
		bool HasWindow() const { return m_NumBuckets > 0; }
		float AverageFps() const
		{
			float Time = 0.0f;
			int Frames = 0;
			for(int i = 0; i < m_NumBuckets; ++i)
			{
				Time += m_aBucketTime[i];
				Frames += m_aBucketFrames[i];
			}
			return Time > 0.0f ? Frames / Time : Fps();
		}
		float MaxFps() const
		{
			float Max = 0.0f;
			for(int i = 0; i < m_NumBuckets; ++i)
				Max = std::max(Max, m_aBucketFrames[i] / m_aBucketTime[i]);
			return m_NumBuckets > 0 ? Max : Fps();
		}
		float MinFps() const
		{
			float Min = 0.0f;
			for(int i = 0; i < m_NumBuckets; ++i)
			{
				const float BucketFps = m_aBucketFrames[i] / m_aBucketTime[i];
				Min = i == 0 ? BucketFps : std::min(Min, BucketFps);
			}
			return m_NumBuckets > 0 ? Min : Fps();
		}
		int NumFrames() const { return m_NumFrames; }
		// 0 is the oldest of the kept frames
		float FrameTime(int Index) const { return m_aFrameTimes[(m_FrameIndex - m_NumFrames + Index + NUM_FRAMES * 2) % NUM_FRAMES]; }

	private:
		float m_aFrameTimes[NUM_FRAMES] = {};
		int m_FrameIndex = 0;
		int m_NumFrames = 0;
		float m_aBucketTime[NUM_BUCKETS] = {};
		int m_aBucketFrames[NUM_BUCKETS] = {};
		int m_BucketIndex = 0;
		int m_NumBuckets = 0;
		float m_BucketTime = 0.0f;
		int m_BucketFrames = 0;
		float m_Smoothed = 0.0f;
		int64_t m_LastSample = 0;
	};

	CPerformanceStats gs_PerformanceStats;

	ColorRGBA PerformanceFpsColor(float Fps)
	{
		if(Fps >= 144.0f)
			return ColorRGBA(0.45f, 0.92f, 0.56f, 1.0f);
		if(Fps >= 60.0f)
			return ColorRGBA(0.98f, 0.82f, 0.4f, 1.0f);
		return ColorRGBA(1.0f, 0.46f, 0.46f, 1.0f);
	}

	ColorRGBA PerformancePingColor(int Ping)
	{
		if(Ping < 50)
			return ColorRGBA(0.45f, 0.92f, 0.56f, 1.0f);
		if(Ping < 100)
			return ColorRGBA(0.98f, 0.82f, 0.4f, 1.0f);
		return ColorRGBA(1.0f, 0.46f, 0.46f, 1.0f);
	}
}

// 667client: every frame is sampled, with the menu open too, so the page's numbers stay live
static bool PerformanceStatsInGame(IClient *pClient)
{
	return pClient->State() == IClient::STATE_ONLINE || pClient->State() == IClient::STATE_DEMOPLAYBACK;
}

void CMenus::SamplePerformanceStats()
{
	if(!GameClient()->m_AimTrainer.IsActive())
		gs_PerformanceStats.Sample(Client()->RenderFrameTime());
}

// 667client: live frame rate, frame time, ping and latency, with the presets under them
void CMenus::RenderSettingsSixClientPerformanceStats(CUIRect Block, float BlockPadding, float TileHeight, float GraphHeight)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;

	CUIRect Bg = Block;
	Bg.w += BlockPadding;
	Bg.h += BlockPadding;
	Bg.x -= BlockPadding * 0.5f;
	Bg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&Bg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ClShowfps, &Bg);

	CUIRect Header, Note;
	Block.HSplitTop(LineSize, &Header, &Block);
	Header.VSplitRight(340.0f, &Header, &Note);
	DoSettingsBlockTitle(&Header, ScLocalize("Live stats"), HeadlineFontSize);
	TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.5f);
	const bool InGame = PerformanceStatsInGame(Client());
	Ui()->DoLabel(&Note, InGame ? ScLocalize("Live, with the menu's own frames") : ScLocalize("Menu frames; join a server for the in-game numbers"), 11.0f, TEXTALIGN_MR);
	TextRender()->TextColor(TextRender()->DefaultTextColor());

	const CPerformanceStats &Stats = gs_PerformanceStats;
	const bool Online = Client()->State() == IClient::STATE_ONLINE;
	const int Ping = Online && GameClient()->m_Snap.m_pLocalInfo ? std::max(0, GameClient()->m_Snap.m_pLocalInfo->m_Latency) : -1;
	const int Latency = Online ? Client()->GetPredictionTime() : -1;

	struct STile
	{
		const char *m_pLabel;
		char m_aValue[32];
		ColorRGBA m_Color;
	};
	const ColorRGBA Neutral(1.0f, 1.0f, 1.0f, 0.95f);
	STile aTiles[7] = {
		{ScLocalize("FPS"), "", PerformanceFpsColor(Stats.Fps())},
		{ScLocalize("Average FPS"), "", PerformanceFpsColor(Stats.AverageFps())},
		{ScLocalize("Max FPS"), "", PerformanceFpsColor(Stats.MaxFps())},
		{ScLocalize("Min FPS"), "", PerformanceFpsColor(Stats.MinFps())},
		{ScLocalize("Frame time"), "", Neutral},
		{ScLocalize("Ping"), "", Ping >= 0 ? PerformancePingColor(Ping) : Neutral},
		{ScLocalize("Latency"), "", Latency >= 0 ? PerformancePingColor(Latency) : Neutral},
	};
	str_format(aTiles[0].m_aValue, sizeof(aTiles[0].m_aValue), "%d", round_to_int(Stats.Fps()));
	str_format(aTiles[1].m_aValue, sizeof(aTiles[1].m_aValue), "%d", round_to_int(Stats.AverageFps()));
	str_format(aTiles[2].m_aValue, sizeof(aTiles[2].m_aValue), "%d", round_to_int(Stats.MaxFps()));
	str_format(aTiles[3].m_aValue, sizeof(aTiles[3].m_aValue), "%d", round_to_int(Stats.MinFps()));
	str_format(aTiles[4].m_aValue, sizeof(aTiles[4].m_aValue), "%.2f ms", Stats.FrameTimeMs());
	if(Ping >= 0)
		str_format(aTiles[5].m_aValue, sizeof(aTiles[5].m_aValue), "%d ms", Ping);
	else
		str_copy(aTiles[5].m_aValue, "-");
	if(Latency >= 0)
		str_format(aTiles[6].m_aValue, sizeof(aTiles[6].m_aValue), "%d ms", Latency);
	else
		str_copy(aTiles[6].m_aValue, "-");

	CUIRect Tiles;
	Block.HSplitTop(MarginSmall * 2.0f, nullptr, &Block);
	Block.HSplitTop(TileHeight, &Tiles, &Block);
	const float TileGap = 6.0f;
	const int NumTiles = (int)std::size(aTiles);
	const float TileWidth = (Tiles.w - TileGap * (NumTiles - 1)) / NumTiles;
	for(int i = 0; i < NumTiles; ++i)
	{
		CUIRect Tile;
		Tiles.VSplitLeft(TileWidth, &Tile, &Tiles);
		Tiles.VSplitLeft(TileGap, nullptr, &Tiles);
		Tile.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.05f), IGraphics::CORNER_ALL, 8.0f);
		Tile.Margin(vec2(8.0f, 6.0f), &Tile);
		CUIRect Value, Caption;
		Tile.HSplitBottom(12.0f, &Value, &Caption);
		TextRender()->TextColor(aTiles[i].m_Color);
		Ui()->DoLabel(&Value, aTiles[i].m_aValue, 19.0f, TEXTALIGN_ML);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
		Ui()->DoLabel(&Caption, aTiles[i].m_pLabel, 10.5f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	// frame time graph: one bar per frame, colored by the frame rate it stands for
	CUIRect Graph;
	Block.HSplitTop(MarginSmall * 2.0f, nullptr, &Block);
	Block.HSplitTop(GraphHeight, &Graph, &Block);
	Graph.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.2f), IGraphics::CORNER_ALL, 8.0f);
	const int NumFrames = Stats.NumFrames();
	if(NumFrames > 1)
	{
		// scaled to the usual frames so one hitch does not flatten the rest; hitches reach the top
		float aSorted[CPerformanceStats::NUM_FRAMES];
		float Peak = 0.0f;
		for(int i = 0; i < NumFrames; ++i)
		{
			aSorted[i] = Stats.FrameTime(i);
			Peak = std::max(Peak, aSorted[i]);
		}
		std::nth_element(aSorted, aSorted + NumFrames * 9 / 10, aSorted + NumFrames);
		const float Scale = std::max(aSorted[NumFrames * 9 / 10] * 1.8f, 0.0005f);
		CUIRect Bars;
		Graph.Margin(vec2(8.0f, 6.0f), &Bars);
		const float BarWidth = Bars.w / CPerformanceStats::NUM_FRAMES;
		Graphics()->TextureClear();
		Graphics()->QuadsBegin();
		for(int i = 0; i < NumFrames; ++i)
		{
			const float FrameTime = Stats.FrameTime(i);
			const float Height = std::max(1.0f, std::clamp(FrameTime / Scale, 0.0f, 1.0f) * Bars.h);
			const ColorRGBA Color = PerformanceFpsColor(1.0f / FrameTime);
			Graphics()->SetColor(Color.r, Color.g, Color.b, 0.8f);
			const IGraphics::CQuadItem Bar(Bars.x + (CPerformanceStats::NUM_FRAMES - NumFrames + i) * BarWidth, Bars.y + Bars.h - Height, std::max(1.0f, BarWidth - 1.0f), Height);
			Graphics()->QuadsDrawTL(&Bar, 1);
		}
		Graphics()->QuadsEnd();

		char aPeak[64];
		str_format(aPeak, sizeof(aPeak), "%s %.2f ms", ScLocalize("Slowest frame"), Peak * 1000.0f);
		CUIRect PeakLabel;
		Graph.Margin(vec2(10.0f, 4.0f), &PeakLabel);
		PeakLabel.h = 12.0f;
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.6f);
		Ui()->DoLabel(&PeakLabel, aPeak, 10.5f, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	// presets
	const bool OptimizerVisuals = !(g_Config.m_ScOptimizer && (g_Config.m_ScOptimizerDisableParticles || g_Config.m_ScOptimizerDisableQuads || g_Config.m_ScOptimizerDisableHighDetail));
	const bool NoWorkload = !g_Config.m_ScPerfHideTrails && !g_Config.m_ScPerfReduceSparkles && !g_Config.m_ScPerfHideExplosions && !g_Config.m_ScPerfHideFreezeFlakes && !g_Config.m_ScPerfReduceGeneral;
	const bool MaxFpsActive = g_Config.m_ScOptimizer && g_Config.m_ScOptimizerDisableParticles && g_Config.m_ScOptimizerDisableHighDetail && g_Config.m_GfxRefreshRate == 0;
	const bool BalancedActive = OptimizerVisuals && !g_Config.m_ScPerfHideTrails && g_Config.m_ScPerfReduceSparkles && !g_Config.m_ScPerfHideExplosions && g_Config.m_ScPerfHideFreezeFlakes && g_Config.m_ScPerfReduceGeneral;
	const bool DefaultActive = OptimizerVisuals && NoWorkload && g_Config.m_GfxHighDetail && g_Config.m_ClShowQuads;
	const auto ResetOptimizerVisuals = [&]() {
		g_Config.m_ScOptimizerDisableParticles = 0;
		g_Config.m_ScOptimizerDisableQuads = 0;
		if(g_Config.m_ScOptimizerDisableHighDetail)
		{
			g_Config.m_ScOptimizerDisableHighDetail = 0;
			GameClient()->m_Optimizer.OnOptimizerDisableHighDetailToggled();
		}
	};

	CUIRect Presets, MaxFpsButton, BalancedButton, DefaultButton;
	Block.HSplitTop(MarginSmall * 2.0f, nullptr, &Block);
	Block.HSplitTop(LineSize, &Presets, &Block);
	Presets.VSplitLeft((Presets.w - 2.0f * MarginSmall) / 3.0f, &MaxFpsButton, &Presets);
	Presets.VSplitLeft(MarginSmall, nullptr, &Presets);
	Presets.VSplitMid(&BalancedButton, &DefaultButton, MarginSmall);

	static CButtonContainer s_MaxFpsPresetButton;
	if(DoButton_Menu(&s_MaxFpsPresetButton, ScLocalize("Max FPS"), MaxFpsActive, &MaxFpsButton))
	{
		GameClient()->m_SystemTuning.ApplyMaxFpsPreset();
		if(g_Config.m_GfxFsaaSamples > 0)
		{
			uint32_t MultiSamplingCount = 0;
			if(!Graphics()->SetMultiSampling(0, MultiSamplingCount))
				m_NeedRestartGraphics = true;
			g_Config.m_GfxFsaaSamples = 0;
		}
	}
	Ui()->DoToolTip(&s_MaxFpsPresetButton, &MaxFpsButton, ScLocalize("Low latency preset plus no FPS limit, no FSAA, no high detail, no particles and no frozen tee HUD"));

	static CButtonContainer s_BalancedPresetButton;
	if(DoButton_Menu(&s_BalancedPresetButton, ScLocalize("Balanced"), BalancedActive, &BalancedButton))
	{
		GameClient()->m_SystemTuning.ApplyLowLatencyPreset();
		ResetOptimizerVisuals();
		g_Config.m_ScPerfHideTrails = 0;
		g_Config.m_ScPerfReduceSparkles = 1;
		g_Config.m_ScPerfHideExplosions = 0;
		g_Config.m_ScPerfHideFreezeFlakes = 1;
		g_Config.m_ScPerfReduceGeneral = 1;
	}
	Ui()->DoToolTip(&s_BalancedPresetButton, &BalancedButton, ScLocalize("Low latency preset, the map as it is and fewer small particles"));

	static CButtonContainer s_DefaultPresetButton;
	if(DoButton_Menu(&s_DefaultPresetButton, ScLocalize("Default visuals"), DefaultActive, &DefaultButton))
	{
		ResetOptimizerVisuals();
		g_Config.m_ScPerfHideTrails = 0;
		g_Config.m_ScPerfReduceSparkles = 0;
		g_Config.m_ScPerfHideExplosions = 0;
		g_Config.m_ScPerfHideFreezeFlakes = 0;
		g_Config.m_ScPerfReduceGeneral = 0;
		g_Config.m_GfxHighDetail = 1;
		g_Config.m_ClShowQuads = 1;
	}
	Ui()->DoToolTip(&s_DefaultPresetButton, &DefaultButton, ScLocalize("Every particle, high detail layers and background quads back on"));
}

// 667client: moved out of the Gameplay page into a tab of its own
void CMenus::RenderSettingsSixClientPerformance(CUIRect MainView)
{
	[[maybe_unused]] const float LineSize = SixClientSettingsColumns::RowHeight();
	[[maybe_unused]] const float MarginSmall = 3.5f;
	[[maybe_unused]] const float HeadlineFontSize = 18.0f;
	[[maybe_unused]] const float FontSize = 13.0f;
	[[maybe_unused]] const float EditBoxFontSize = 11.0f;
	[[maybe_unused]] const float MarginBetweenViews = 20.0f;
	[[maybe_unused]] const float BlockPadding = MarginBetweenViews * 0.5f;
	[[maybe_unused]] const float WheelPreviewHeight = 84.0f;

	static CScrollRegion s_PerformanceScrollRegion;
	CScrollRegionParams GameplayScrollParams;
	GameplayScrollParams.m_ScrollUnit = 60.0f;
	GameplayScrollParams.m_ScrollbarMargin = 5.0f;
	s_PerformanceScrollRegion.Begin(&MainView, &GameplayScrollParams);
	MainView.VSplitRight(5.0f, &MainView, nullptr);
	MainView.VSplitLeft(5.0f, nullptr, &MainView);
	const float GameplayScrollContentX = MainView.x;
	const float GameplayScrollContentW = MainView.w;

	[[maybe_unused]] CUIRect Content, Label, Button;
	CUIRect LeftView, RightView;

	// live stats over the whole width, sampled every frame in CMenus::OnRender
	const float StatsTileHeight = 50.0f;
	const float StatsGraphHeight = 50.0f;
	const float StatsBlockHeight = LineSize + MarginSmall * 2.0f + StatsTileHeight + MarginSmall * 2.0f + StatsGraphHeight + MarginSmall * 2.0f + LineSize;
	{
		CUIRect StatsBlock;
		MainView.HSplitTop(10.0f, nullptr, &MainView);
		MainView.HSplitTop(StatsBlockHeight, &StatsBlock, &MainView);
		MainView.HSplitTop(MarginBetweenViews - 10.0f, nullptr, &MainView);
		StatsBlock.VMargin(MarginSmall, &StatsBlock);
		RenderSettingsSixClientPerformanceStats(StatsBlock, BlockPadding, StatsTileHeight, StatsGraphHeight);
	}

	SixClientSettingsColumns::Split(MainView, &LeftView, &RightView, MarginBetweenViews);
	LeftView.VSplitLeft(MarginSmall, nullptr, &LeftView);
	RightView.VSplitRight(MarginSmall, &RightView, nullptr);

	CUIRect LeftColumn = LeftView;
	LeftColumn.HSplitTop(10.0f, nullptr, &LeftColumn);
	CUIRect RightColumn = RightView;
	RightColumn.HSplitTop(10.0f, nullptr, &RightColumn);
	const float LeftColumnStartY = LeftColumn.y;
	const float RightColumnStartY = RightColumn.y;

	static CSixClientColumnSplit s_PerformanceColumns;
	s_PerformanceColumns.Begin(5, 3, MarginBetweenViews);
	int GameplayBlockIndex = 0;
	const auto NextGameplayBlock = [&](float Height) {
		const int Index = GameplayBlockIndex++;
		const bool Left = s_PerformanceColumns.IsLeft(Index);
		CUIRect &Column = Left ? LeftColumn : RightColumn;
		if(Column.y > (Left ? LeftColumnStartY : RightColumnStartY))
			Column.HSplitTop(MarginBetweenViews, nullptr, &Column);
		const float Shown = BeginSettingsBlock(&s_PerformanceColumns, Height);
		CUIRect Block;
		Column.HSplitTop(Shown, &Block, &Column);
		s_PerformanceColumns.Record(Index, Shown);
		return Block;
	};

	const bool OptimizerExpanded = g_Config.m_ScOptimizer != 0;
	const bool OptimizerFpsFogExpanded = OptimizerExpanded && g_Config.m_ScOptimizerFpsFog != 0;
	const float OptimizerHeaderHeight = LineSize + MarginSmall + LineSize;
	const float OptimizerFpsFogTargetHeight = 4.0f * (MarginSmall + LineSize);
	const float OptimizerFpsFogExpandedHeight = SC_MODULE_REVEAL_DUR(OptimizerFpsFogExpanded, OptimizerFpsFogTargetHeight, Client()->RenderFrameTime(), 0.16f);
	const float OptimizerExpandedTargetHeight = 4.0f * (MarginSmall + LineSize);
	const float OptimizerExpandedHeight = SC_MODULE_REVEAL(OptimizerExpanded, OptimizerExpandedTargetHeight, Client()->RenderFrameTime()) + OptimizerFpsFogExpandedHeight;
	const float OptimizerBlockHeight = OptimizerHeaderHeight + OptimizerExpandedHeight;

	CUIRect OptimizerBlock = NextGameplayBlock(OptimizerBlockHeight);

	CUIRect OptimizerBlockBg = OptimizerBlock;
	OptimizerBlockBg.w += BlockPadding;
	OptimizerBlockBg.h += BlockPadding;
	OptimizerBlockBg.x -= BlockPadding * 0.5f;
	OptimizerBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&OptimizerBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScOptimizer, &OptimizerBlockBg);

	CUIRect MainLeft = OptimizerBlock;
	MainLeft.HSplitTop(LineSize, &Label, &MainLeft);
	DoSettingsBlockTitle(&Label, ScLocalize("Optimizer"), HeadlineFontSize);
	MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);

	MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScOptimizer, ScLocalize("Enable optimizer"), &g_Config.m_ScOptimizer, &Content, LineSize);

	if(OptimizerExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainLeft;
		Visible.h = OptimizerExpandedHeight;
		Ui()->ClipEnable(&Visible);

		MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
		MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScOptimizerDisableParticles, ScLocalize("Disable all particles render"), &g_Config.m_ScOptimizerDisableParticles, &Content, LineSize);

		MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
		MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScOptimizerDisableQuads, ScLocalize("Disable map quads render"), &g_Config.m_ScOptimizerDisableQuads, &Content, LineSize);

		MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
		MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
		if(DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScOptimizerDisableHighDetail, ScLocalize("Disable high detail"), &g_Config.m_ScOptimizerDisableHighDetail, &Content, LineSize))
			GameClient()->m_Optimizer.OnOptimizerDisableHighDetailToggled();

		MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
		MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScOptimizerFpsFog, ScLocalize("FPS fog (cull outside limit)"), &g_Config.m_ScOptimizerFpsFog, &Content, LineSize);

		if(OptimizerFpsFogExpandedHeight > 0.5f)
		{
			CUIRect FogVisible = MainLeft;
			FogVisible.h = OptimizerFpsFogExpandedHeight;
			Ui()->ClipEnable(&FogVisible);

			MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
			MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScOptimizerFpsFogRenderRect, ScLocalize("Render FPS fog rectangle"), &g_Config.m_ScOptimizerFpsFogRenderRect, &Content, LineSize);

			MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
			MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScOptimizerFpsFogCullMapTiles, ScLocalize("Cull map tiles outside FPS fog"), &g_Config.m_ScOptimizerFpsFogCullMapTiles, &Content, LineSize);

			MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
			MainLeft.HSplitTop(LineSize, &Button, &MainLeft);
			static CButtonContainer s_OptimizerFogModeRadius;
			static CButtonContainer s_OptimizerFogModeZoom;
			CUIRect RadiusButton, ZoomButton;
			Button.VSplitMid(&RadiusButton, &ZoomButton, 2.0f);
			RadiusButton.HMargin(2.0f, &RadiusButton);
			ZoomButton.HMargin(2.0f, &ZoomButton);
			if(DoButton_Menu(&s_OptimizerFogModeRadius, ScLocalize("Radius"), g_Config.m_ScOptimizerFpsFogMode == 0, &RadiusButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
				g_Config.m_ScOptimizerFpsFogMode = 0;
			if(DoButton_Menu(&s_OptimizerFogModeZoom, ScLocalize("Zoom %"), g_Config.m_ScOptimizerFpsFogMode == 1, &ZoomButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
				g_Config.m_ScOptimizerFpsFogMode = 1;

			MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
			MainLeft.HSplitTop(LineSize, &Button, &MainLeft);
			if(g_Config.m_ScOptimizerFpsFogMode == 0)
				Ui()->DoScrollbarOption(&g_Config.m_ScOptimizerFpsFogRadiusTiles, &g_Config.m_ScOptimizerFpsFogRadiusTiles, &Button, ScLocalize("Radius (tiles)"), 5, 300);
			else
				Ui()->DoScrollbarOption(&g_Config.m_ScOptimizerFpsFogZoomPercent, &g_Config.m_ScOptimizerFpsFogZoomPercent, &Button, ScLocalize("Visible area (%)"), 10, 120, &CUi::ms_LinearScrollbarScale, 0u, "%");

			Ui()->ClipDisable();
		}

		Ui()->ClipDisable();
	}

	const auto DrawBlockBg = [&](const CUIRect &Block, const void *pHighlightId) {
		CUIRect Bg = Block;
		Bg.w += BlockPadding;
		Bg.h += BlockPadding;
		Bg.x -= BlockPadding * 0.5f;
		Bg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&Bg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(pHighlightId, &Bg);
	};
	const auto NextRow = [&](CUIRect &Block) {
		CUIRect Row;
		Block.HSplitTop(MarginSmall, nullptr, &Block);
		Block.HSplitTop(LineSize, &Row, &Block);
		return Row;
	};
	char aHz[16];
	str_copy(aHz, " ");
	str_append(aHz, Localize("Hz", "Hertz"));
	const unsigned RateFlags = CUi::SCROLLBAR_OPTION_INFINITE | CUi::SCROLLBAR_OPTION_NOCLAMPVALUE | CUi::SCROLLBAR_OPTION_DELAYUPDATE;

	// particle workload: hide or thin out the particle groups
	const float WorkloadHintSize = 11.0f;
	CUIRect WorkloadBlock = NextGameplayBlock(LineSize + 5.0f * (MarginSmall + LineSize) + MarginSmall + WorkloadHintSize + 3.0f);
	DrawBlockBg(WorkloadBlock, &g_Config.m_ScPerfHideTrails);
	WorkloadBlock.HSplitTop(LineSize, &Label, &WorkloadBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Particle workload"), HeadlineFontSize);
	Button = NextRow(WorkloadBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScPerfHideTrails, ScLocalize("Hide grenade and bullet trails"), &g_Config.m_ScPerfHideTrails, &Button, LineSize);
	Button = NextRow(WorkloadBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScPerfReduceSparkles, ScLocalize("Reduce sparkle trails"), &g_Config.m_ScPerfReduceSparkles, &Button, LineSize);
	Button = NextRow(WorkloadBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScPerfHideExplosions, ScLocalize("Hide explosion smoke"), &g_Config.m_ScPerfHideExplosions, &Button, LineSize);
	Button = NextRow(WorkloadBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScPerfHideFreezeFlakes, ScLocalize("Hide freeze snowflakes"), &g_Config.m_ScPerfHideFreezeFlakes, &Button, LineSize);
	Button = NextRow(WorkloadBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScPerfReduceGeneral, ScLocalize("Reduce jump, hit, spawn and death particles"), &g_Config.m_ScPerfReduceGeneral, &Button, LineSize);
	WorkloadBlock.HSplitTop(MarginSmall, nullptr, &WorkloadBlock);
	WorkloadBlock.HSplitTop(WorkloadHintSize + 3.0f, &Label, &WorkloadBlock);
	TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
	const bool AllParticlesOff = g_Config.m_ScOptimizer && g_Config.m_ScOptimizerDisableParticles;
	Ui()->DoLabel(&Label, AllParticlesOff ? ScLocalize("All particles are off in the optimizer") : ScLocalize("Reduce keeps every second particle"), WorkloadHintSize, TEXTALIGN_ML);
	TextRender()->TextColor(TextRender()->DefaultTextColor());

	// scene: map and player details that cost draw calls
	CUIRect SceneBlock = NextGameplayBlock(LineSize + 4.0f * (MarginSmall + LineSize));
	DrawBlockBg(SceneBlock, &g_Config.m_ClTextEntities);
	SceneBlock.HSplitTop(LineSize, &Label, &SceneBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Scene"), HeadlineFontSize);
	Button = NextRow(SceneBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClShowQuads, ScLocalize("Show background quads"), &g_Config.m_ClShowQuads, &Button, LineSize);
	Button = NextRow(SceneBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClTextEntities, ScLocalize("Show numbers on entity tiles"), &g_Config.m_ClTextEntities, &Button, LineSize);
	Button = NextRow(SceneBlock);
	if(DoButton_CheckBox(&g_Config.m_ClShowHookCollOther, ScLocalize("Show hook lines of other players"), g_Config.m_ClShowHookCollOther != 0, &Button))
		g_Config.m_ClShowHookCollOther = g_Config.m_ClShowHookCollOther ? 0 : 1;
	Button = NextRow(SceneBlock);
	{
		CUIRect OthersLabel, OffButton, AllButton, TeamButton;
		Button.VSplitLeft(Button.w * 0.36f, &OthersLabel, &Button);
		Ui()->DoLabel(&OthersLabel, ScLocalize("Other teams"), FontSize, TEXTALIGN_ML);
		Button.VSplitLeft(Button.w / 3.0f, &OffButton, &Button);
		Button.VSplitMid(&AllButton, &TeamButton);
		static CButtonContainer s_OthersOff, s_OthersAll, s_OthersTeam;
		if(DoButton_Menu(&s_OthersOff, ScLocalize("Hide"), g_Config.m_ClShowOthers == 0, &OffButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
			g_Config.m_ClShowOthers = 0;
		if(DoButton_Menu(&s_OthersAll, ScLocalize("Show"), g_Config.m_ClShowOthers == 1, &AllButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_NONE))
			g_Config.m_ClShowOthers = 1;
		if(DoButton_Menu(&s_OthersTeam, ScLocalize("Own team"), g_Config.m_ClShowOthers == 2, &TeamButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
			g_Config.m_ClShowOthers = 2;
	}

	// rendering: frame and update rates and how frames are presented
	CUIRect RenderingBlock = NextGameplayBlock(LineSize + 8.0f * (MarginSmall + LineSize));
	DrawBlockBg(RenderingBlock, &g_Config.m_GfxRefreshRate);
	RenderingBlock.HSplitTop(LineSize, &Label, &RenderingBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Rendering"), HeadlineFontSize);
	Button = NextRow(RenderingBlock);
	Ui()->DoScrollbarOption(&g_Config.m_GfxRefreshRate, &g_Config.m_GfxRefreshRate, &Button, ScLocalize("FPS limit"), 10, 1000, &CUi::ms_LinearScrollbarScale, RateFlags, aHz);
	Button = NextRow(RenderingBlock);
	Ui()->DoScrollbarOption(&g_Config.m_ClRefreshRate, &g_Config.m_ClRefreshRate, &Button, ScLocalize("Game update rate"), 10, 1000, &CUi::ms_LinearScrollbarScale, RateFlags, aHz);
	Button = NextRow(RenderingBlock);
	Ui()->DoScrollbarOption(&g_Config.m_ClRefreshRateInactive, &g_Config.m_ClRefreshRateInactive, &Button, ScLocalize("Tabbed out"), 10, 1000, &CUi::ms_LinearScrollbarScale, RateFlags, aHz);
	Button = NextRow(RenderingBlock);
	if(DoButton_CheckBox(&g_Config.m_GfxVsync, ScLocalize("V-Sync (adds input delay)"), g_Config.m_GfxVsync, &Button))
		Graphics()->SetVSync(!g_Config.m_GfxVsync);
	Button = NextRow(RenderingBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_GfxAsyncRenderOld, ScLocalize("Skip a frame instead of waiting for the GPU"), &g_Config.m_GfxAsyncRenderOld, &Button, LineSize);
	Button = NextRow(RenderingBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_GfxBackgroundRender, ScLocalize("Render while the window is in the background"), &g_Config.m_GfxBackgroundRender, &Button, LineSize);
	Button = NextRow(RenderingBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClShowfps, ScLocalize("Show FPS counter in game"), &g_Config.m_ClShowfps, &Button, LineSize);
	Button = NextRow(RenderingBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScFpsStyle, ScLocalize("Show frame time next to the FPS"), &g_Config.m_ScFpsStyle, &Button, LineSize);

#if defined(CONF_FAMILY_WINDOWS)
	const float PerformanceOptionRows = 4.0f;
#else
	const float PerformanceOptionRows = 1.0f;
#endif
	const float PerformanceHintSize = 11.0f;
	const float PerformanceBlockHeight = LineSize + PerformanceOptionRows * (MarginSmall + LineSize) + MarginSmall + 3.0f * (PerformanceHintSize + 3.0f) + MarginSmall + LineSize;
	CUIRect PerformanceBlock = NextGameplayBlock(PerformanceBlockHeight);

	CUIRect PerformanceBlockBg = PerformanceBlock;
	PerformanceBlockBg.w += BlockPadding;
	PerformanceBlockBg.h += BlockPadding;
	PerformanceBlockBg.x -= BlockPadding * 0.5f;
	PerformanceBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&PerformanceBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScLowLatencyTimers, &PerformanceBlockBg);

	MainLeft = PerformanceBlock;
	MainLeft.HSplitTop(LineSize, &Label, &MainLeft);
	DoSettingsBlockTitle(&Label, ScLocalize("Performance"), HeadlineFontSize);

#if defined(CONF_FAMILY_WINDOWS)
	MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
	MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
	if(DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScHighProcessPriority, ScLocalize("High process priority"), &g_Config.m_ScHighProcessPriority, &Content, LineSize))
		GameClient()->m_SystemTuning.SetDDNetProcessPriority(g_Config.m_ScHighProcessPriority);

	MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
	MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScLowLatencyTimers, ScLocalize("Low latency timers (1 ms, no power throttling)"), &g_Config.m_ScLowLatencyTimers, &Content, LineSize);

	MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
	MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMmcss, ScLocalize("Game thread scheduling (MMCSS)"), &g_Config.m_ScMmcss, &Content, LineSize);

	MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
	MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
	if(DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScDiscordNormalProcessPriority, ScLocalize("Lower Discord process priority"), &g_Config.m_ScDiscordNormalProcessPriority, &Content, LineSize))
	{
		if(g_Config.m_ScDiscordNormalProcessPriority)
			GameClient()->m_SystemTuning.StartDiscordPriorityThread();
	}
#else
	MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
	MainLeft.HSplitTop(LineSize, &Content, &MainLeft);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScLowLatencyTimers, ScLocalize("Low latency timers (no App Nap or timer coalescing)"), &g_Config.m_ScLowLatencyTimers, &Content, LineSize);
#endif

	{
		char aStatus[256];
		CUIRect StatusLine;
		MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.65f);

		char aFpsLimit[32];
		if(g_Config.m_GfxRefreshRate > 0)
			str_format(aFpsLimit, sizeof(aFpsLimit), "%d", g_Config.m_GfxRefreshRate);
		else
			str_copy(aFpsLimit, ScLocalize("unlimited"));
		char aUpdateRate[32];
		if(g_Config.m_ClRefreshRate > 0)
			str_format(aUpdateRate, sizeof(aUpdateRate), "%d Hz", g_Config.m_ClRefreshRate);
		else
			str_copy(aUpdateRate, ScLocalize("unlimited"));
		str_format(aStatus, sizeof(aStatus), "%s: %s  ·  %s: %s  ·  %s: %s", ScLocalize("V-Sync"), g_Config.m_GfxVsync ? ScLocalize("on") : ScLocalize("off"), ScLocalize("FPS limit"), aFpsLimit, ScLocalize("Update rate"), aUpdateRate);
		MainLeft.HSplitTop(PerformanceHintSize + 3.0f, &StatusLine, &MainLeft);
		Ui()->DoLabel(&StatusLine, aStatus, PerformanceHintSize, TEXTALIGN_ML);

		const char *pTimerState = GameClient()->m_SystemTuning.LowLatencyTimersActive() ? ScLocalize("active") : ScLocalize("inactive");
		str_format(aStatus, sizeof(aStatus), "%s: %s  ·  %s: %s  ·  FSAA: %dx", ScLocalize("Backend"), g_Config.m_GfxBackend, ScLocalize("Low latency timers"), pTimerState, g_Config.m_GfxFsaaSamples);
		MainLeft.HSplitTop(PerformanceHintSize + 3.0f, &StatusLine, &MainLeft);
		Ui()->DoLabel(&StatusLine, aStatus, PerformanceHintSize, TEXTALIGN_ML);

#if defined(CONF_PLATFORM_MACOS)
		const char *pHint = g_Config.m_GfxFullscreen ? ScLocalize("Fullscreen: macOS Game Mode can turn on automatically") : ScLocalize("Windowed: switch to fullscreen to allow macOS Game Mode");
#else
		const char *pHint = g_Config.m_GfxVsync || g_Config.m_GfxFsaaSamples > 0 ? ScLocalize("V-Sync and FSAA add input delay") : ScLocalize("No delay adding graphics options are active");
#endif
		MainLeft.HSplitTop(PerformanceHintSize + 3.0f, &StatusLine, &MainLeft);
		Ui()->DoLabel(&StatusLine, pHint, PerformanceHintSize, TEXTALIGN_ML);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	MainLeft.HSplitTop(MarginSmall, nullptr, &MainLeft);
	MainLeft.HSplitTop(LineSize, &Button, &MainLeft);
	static CButtonContainer s_LowLatencyPresetButton;
	if(DoButton_Menu(&s_LowLatencyPresetButton, ScLocalize("Apply low latency preset"), 0, &Button))
		GameClient()->m_SystemTuning.ApplyLowLatencyPreset();
	Ui()->DoToolTip(&s_LowLatencyPresetButton, &Button, ScLocalize("Turns off V-Sync, removes the update rate limit and enables the low latency options above"));

	const float LeftColumnEndY = LeftColumn.y;
	const float RightColumnEndY = RightColumn.y;
	CUIRect GameplayScrollContentRect;
	GameplayScrollContentRect.x = GameplayScrollContentX;
	GameplayScrollContentRect.y = std::max(LeftColumnEndY, RightColumnEndY) + MarginSmall * 2.0f;
	GameplayScrollContentRect.w = GameplayScrollContentW;
	GameplayScrollContentRect.h = 0.0f;
	s_PerformanceScrollRegion.AddRect(GameplayScrollContentRect);
	EndSettingsBlock();
	s_PerformanceScrollRegion.End();
}

// 667client: a tab whose settings are still to come
void CMenus::RenderSettingsSixClientPlaceholder(CUIRect MainView, const char *pIcon, const char *pTitle, const char *pDescription)
{
	CUIRect Card;
	MainView.HSplitTop(10.0f, nullptr, &MainView);
	MainView.HSplitTop(150.0f, &Card, nullptr);
	Card.VMargin(std::max(0.0f, (Card.w - 460.0f) * 0.5f), &Card);
	SixClientUiTheme::DrawUiBlock(&Card, IGraphics::CORNER_ALL, 14.0f);

	CUIRect Icon, Title, Badge;
	Card.Margin(20.0f, &Card);
	Card.HSplitTop(44.0f, &Icon, &Card);
	Icon.VSplitLeft(44.0f, &Icon, &Title);
	Icon.Draw(SixClientUiTheme::CecenUiAccent(0.9f), IGraphics::CORNER_ALL, 12.0f);
	SixClientUiTheme::SetIconFont(TextRender());
	Ui()->DoLabel(&Icon, pIcon, 18.0f, TEXTALIGN_MC);
	SixClientUiTheme::ResetIconFont(TextRender());
	Title.VSplitLeft(14.0f, nullptr, &Title);
	Title.VSplitRight(96.0f, &Title, &Badge);
	Ui()->DoLabel(&Title, pTitle, 20.0f, TEXTALIGN_ML);
	Badge.HMargin(11.0f, &Badge);
	Badge.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.1f), IGraphics::CORNER_ALL, Badge.h * 0.5f);
	TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.75f);
	Ui()->DoLabel(&Badge, ScLocalize("Coming soon"), 10.5f, TEXTALIGN_MC);

	Card.HSplitTop(16.0f, nullptr, &Card);
	SLabelProperties Props;
	Props.m_MaxWidth = Card.w;
	TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.6f);
	Ui()->DoLabel(&Card, pDescription, 12.5f, TEXTALIGN_TL, Props);
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CMenus::RenderSettingsSixClientOthers(CUIRect MainView)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float EditBoxFontSize = 11.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;

	static CScrollRegion s_OthersScrollRegion;
	CScrollRegionParams OthersScrollParams;
	OthersScrollParams.m_ScrollUnit = 60.0f;
	OthersScrollParams.m_ScrollbarMargin = 5.0f;
	s_OthersScrollRegion.Begin(&MainView, &OthersScrollParams);
	MainView.VSplitRight(5.0f, &MainView, nullptr);
	MainView.VSplitLeft(5.0f, nullptr, &MainView);
	const float OthersScrollContentX = MainView.x;
	const float OthersScrollContentW = MainView.w;

	CUIRect Content, Label, Button, LeftView, RightView, Column;

	SixClientSettingsColumns::Split(MainView, &LeftView, &RightView, MarginBetweenViews);
	LeftView.VSplitLeft(MarginSmall, nullptr, &LeftView);
	RightView.VSplitRight(MarginSmall, &RightView, nullptr);

	Column = LeftView;
	CUIRect RightColumn = RightView;
	Column.HSplitTop(10.0f, nullptr, &Column);
	RightColumn.HSplitTop(10.0f, nullptr, &RightColumn);
	const float LeftColumnStartY = Column.y;
	const float RightColumnStartY = RightColumn.y;

	static CSixClientColumnSplit s_OthersColumns;
	s_OthersColumns.Begin(5, 5, MarginBetweenViews);
	int OthersBlockIndex = 0;
	const auto NextOthersBlock = [&](float Height) {
		const int Index = OthersBlockIndex++;
		const bool Left = s_OthersColumns.IsLeft(Index);
		CUIRect &Target = Left ? Column : RightColumn;
		if(Target.y > (Left ? LeftColumnStartY : RightColumnStartY))
			Target.HSplitTop(MarginBetweenViews, nullptr, &Target);
		const float Shown = BeginSettingsBlock(&s_OthersColumns, Height);
		CUIRect Block;
		Target.HSplitTop(Shown, &Block, &Target);
		s_OthersColumns.Record(Index, Shown);
		return Block;
	};

	{
		CUIRect BetaBlock = NextOthersBlock(LineSize + MarginSmall + LineSize);
		CUIRect BetaBlockBg = BetaBlock;
		BetaBlockBg.w += BlockPadding;
		BetaBlockBg.h += BlockPadding;
		BetaBlockBg.x -= BlockPadding * 0.5f;
		BetaBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&BetaBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScBetaReports, &BetaBlockBg);

		BetaBlock.HSplitTop(LineSize, &Label, &BetaBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("Beta"), HeadlineFontSize);
		BetaBlock.HSplitTop(MarginSmall, nullptr, &BetaBlock);
		CUIRect BetaRow;
		BetaBlock.HSplitTop(LineSize, &BetaRow, &BetaBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScBetaReports, ScLocalize("Send crash, freeze and stutter reports"), &g_Config.m_ScBetaReports, &BetaRow, LineSize);
		Ui()->DoToolTip(&g_Config.m_ScBetaReports, &BetaRow, ScLocalize("While Cecen Client is in beta, crashes, freezes, stutters and lag are sent to the Cecen team with your name, the server, the map, your system and a few settings, so they can be fixed"));
	}

	const float ChatQoLBlockHeight = LineSize + MarginSmall + 4.0f * LineSize;
	CUIRect ChatQoLBlock = NextOthersBlock(ChatQoLBlockHeight);

	CUIRect ChatQoLBlockBg = ChatQoLBlock;
	ChatQoLBlockBg.w += BlockPadding;
	ChatQoLBlockBg.h += BlockPadding;
	ChatQoLBlockBg.x -= BlockPadding * 0.5f;
	ChatQoLBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&ChatQoLBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ClChatReset, &ChatQoLBlockBg);

	ChatQoLBlock.HSplitTop(LineSize, &Label, &ChatQoLBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Chat QoL"), HeadlineFontSize);
	ChatQoLBlock.HSplitTop(MarginSmall, nullptr, &ChatQoLBlock);

	{
		CUIRect SaveDraftRow;
		ChatQoLBlock.HSplitTop(LineSize, &SaveDraftRow, &ChatQoLBlock);
		if(DoButton_CheckBox(&g_Config.m_ClChatReset, ScLocalize("Save unsent messages"), g_Config.m_ClChatReset == 0, &SaveDraftRow))
			g_Config.m_ClChatReset ^= 1;
	}
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatAltCommandLayout, ScLocalize("Commands in other layout"), &g_Config.m_ScChatAltCommandLayout, &ChatQoLBlock, LineSize);
	{
		CUIRect MessageActionsRow;
		ChatQoLBlock.HSplitTop(LineSize, &MessageActionsRow, &ChatQoLBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScChatMessageActions, ScLocalize("Reply/copy message menu"), &g_Config.m_ScChatMessageActions, &MessageActionsRow, LineSize);
	}
	{
		CUIRect NotifySavesRow;
		ChatQoLBlock.HSplitTop(LineSize, &NotifySavesRow, &ChatQoLBlock);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScNotifySavesOnMap, ScLocalize("Notify about saves on map"), &g_Config.m_ScNotifySavesOnMap, &NotifySavesRow, LineSize);
	}

	// 667client: names whose join messages are left out of the chat, against join spam
	{
		CUIRect JoinBlock = NextOthersBlock(LineSize + MarginSmall + LineSize + MarginSmall + LineSize);
		CUIRect JoinBlockBg = JoinBlock;
		JoinBlockBg.w += BlockPadding;
		JoinBlockBg.h += BlockPadding;
		JoinBlockBg.x -= BlockPadding * 0.5f;
		JoinBlockBg.y -= BlockPadding * 0.5f;
		SixClientUiTheme::DrawUiBlock(&JoinBlockBg, IGraphics::CORNER_ALL, 10.0f);
		SixClientSettingsSearch::DrawBlockHighlight(g_Config.m_ScHideJoinNames, &JoinBlockBg);

		JoinBlock.HSplitTop(LineSize, &Label, &JoinBlock);
		DoSettingsBlockTitle(&Label, ScLocalize("Join messages"), HeadlineFontSize);
		JoinBlock.HSplitTop(MarginSmall, nullptr, &JoinBlock);
		CUIRect Row, RowLabel;
		JoinBlock.HSplitTop(LineSize, &Row, &JoinBlock);
		Row.VSplitLeft(std::min(150.0f, Row.w * 0.4f), &RowLabel, &Row);
		Ui()->DoLabel(&RowLabel, ScLocalize("Hide join messages of"), EditBoxFontSize, TEXTALIGN_ML);
		static CLineInput s_HideJoinInput(g_Config.m_ScHideJoinNames, sizeof(g_Config.m_ScHideJoinNames));
		s_HideJoinInput.SetEmptyText(ScLocalize("name1, name2"));
		Ui()->DoEditBox(&s_HideJoinInput, &Row, EditBoxFontSize);
		JoinBlock.HSplitTop(MarginSmall, nullptr, &JoinBlock);
		JoinBlock.HSplitTop(LineSize, &Row, &JoinBlock);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
		SLabelProperties Props;
		Props.m_MaxWidth = Row.w;
		Props.m_EllipsisAtEnd = true;
		Ui()->DoLabel(&Row, ScLocalize("Separate names with commas. Their join and leave lines are not shown in chat."), EditBoxFontSize * 0.9f, TEXTALIGN_ML, Props);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	const float BrowserUtilsBlockHeight = 5.0f * LineSize + 4.0f * MarginSmall;

	CUIRect BrowserUtilsBlock = NextOthersBlock(BrowserUtilsBlockHeight);

	CUIRect BrowserUtilsBlockBg = BrowserUtilsBlock;
	BrowserUtilsBlockBg.w += BlockPadding;
	BrowserUtilsBlockBg.h += BlockPadding;
	BrowserUtilsBlockBg.x -= BlockPadding * 0.5f;
	BrowserUtilsBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&BrowserUtilsBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScAutoServerListRefresh, &BrowserUtilsBlockBg);

	BrowserUtilsBlock.HSplitTop(LineSize, &Label, &BrowserUtilsBlock);
	DoSettingsBlockTitle(&Label, ScLocalize("Browser Utils"), HeadlineFontSize);
	BrowserUtilsBlock.HSplitTop(MarginSmall, nullptr, &BrowserUtilsBlock);

	BrowserUtilsBlock.HSplitTop(LineSize, &Content, &BrowserUtilsBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScAutoServerListRefresh, ScLocalize("Auto server list refresh"), &g_Config.m_ScAutoServerListRefresh, &Content, LineSize);

	BrowserUtilsBlock.HSplitTop(MarginSmall, nullptr, &BrowserUtilsBlock);
	BrowserUtilsBlock.HSplitTop(LineSize, &Button, &BrowserUtilsBlock);
	Ui()->DoScrollbarOption(&g_Config.m_ScAutoServerListRefreshSeconds, &g_Config.m_ScAutoServerListRefreshSeconds, &Button, ScLocalize("Seconds"), 1, 300, &CUi::ms_LinearScrollbarScale, CUi::SCROLLBAR_OPTION_DELAYUPDATE, " s");

	BrowserUtilsBlock.HSplitTop(MarginSmall, nullptr, &BrowserUtilsBlock);
	BrowserUtilsBlock.HSplitTop(LineSize, &Content, &BrowserUtilsBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScUseShortKogServerName, ScLocalize("Short EGO/KoG server name"), &g_Config.m_ScUseShortKogServerName, &Content, LineSize);

	BrowserUtilsBlock.HSplitTop(MarginSmall, nullptr, &BrowserUtilsBlock);
	BrowserUtilsBlock.HSplitTop(LineSize, &Content, &BrowserUtilsBlock);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScShowFinishedMapOnEgo, ScLocalize("Show finished map on EGO"), &g_Config.m_ScShowFinishedMapOnEgo, &Content, LineSize);

	const bool FocusModeEnabled = g_Config.m_ClFocusMode != 0;
	const bool FocusModeAutoReplyEnabled = g_Config.m_ClFocusModeAutoReply != 0;
	const float FocusModeHeaderHeight = LineSize + MarginSmall + LineSize;
	const float FocusModeExpandedTargetHeight = (9.0f + (FocusModeAutoReplyEnabled ? 1.0f : 0.0f)) * (MarginSmall + LineSize);
	const float FocusModeExpandedHeight = SC_MODULE_REVEAL(FocusModeEnabled, FocusModeExpandedTargetHeight, Client()->RenderFrameTime());
	const float FocusModeBlockHeight = FocusModeHeaderHeight + FocusModeExpandedHeight;

	CUIRect FocusModeBlock = NextOthersBlock(FocusModeBlockHeight);

	CUIRect FocusModeBlockBg = FocusModeBlock;
	FocusModeBlockBg.w += BlockPadding;
	FocusModeBlockBg.h += BlockPadding;
	FocusModeBlockBg.x -= BlockPadding * 0.5f;
	FocusModeBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&FocusModeBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ClFocusMode, &FocusModeBlockBg);

	{
		CUIRect FocusMain = FocusModeBlock;
		FocusMain.HSplitTop(LineSize, &Label, &FocusMain);
		DoSettingsBlockTitle(&Label, ScLocalize("Focus Mode"), HeadlineFontSize);
		FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);

		FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusMode, ScLocalize("Enable Focus Mode"), &g_Config.m_ClFocusMode, &Content, LineSize);

		if(FocusModeExpandedHeight > 0.5f)
		{
			CUIRect Visible = FocusMain;
			Visible.h = FocusModeExpandedHeight;
			Ui()->ClipEnable(&Visible);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeHideNames, ScLocalize("Hide Player Names"), &g_Config.m_ClFocusModeHideNames, &Content, LineSize);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeHideEffects, ScLocalize("Hide Visual Effects"), &g_Config.m_ClFocusModeHideEffects, &Content, LineSize);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeHideHud, ScLocalize("Hide HUD"), &g_Config.m_ClFocusModeHideHud, &Content, LineSize);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeHideSongPlayer, ScLocalize("Hide Song Player"), &g_Config.m_ClFocusModeHideSongPlayer, &Content, LineSize);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeHideUI, ScLocalize("Hide Unnecessary UI"), &g_Config.m_ClFocusModeHideUI, &Content, LineSize);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeHideChat, ScLocalize("Hide Chat"), &g_Config.m_ClFocusModeHideChat, &Content, LineSize);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeHideScoreboard, ScLocalize("Hide Scoreboard"), &g_Config.m_ClFocusModeHideScoreboard, &Content, LineSize);

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ClFocusModeAutoReply, ScLocalize("Auto reply when chat is hidden"), &g_Config.m_ClFocusModeAutoReply, &Content, LineSize);

			if(FocusModeAutoReplyEnabled)
			{
				FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
				FocusMain.HSplitTop(LineSize, &Content, &FocusMain);
				static CLineInput s_FocusModeAutoReplyMessage(g_Config.m_ClFocusModeAutoReplyMessage, sizeof(g_Config.m_ClFocusModeAutoReplyMessage));
				s_FocusModeAutoReplyMessage.SetEmptyText("my chat is hidden");
				Ui()->DoEditBox(&s_FocusModeAutoReplyMessage, &Content, EditBoxFontSize);
			}

			FocusMain.HSplitTop(MarginSmall, nullptr, &FocusMain);
			FocusMain.HSplitTop(LineSize, &Label, &FocusMain);
			static CButtonContainer s_FocusModeBindReader;
			static CButtonContainer s_FocusModeBindClear;
			DoLine_KeyReader(Label, s_FocusModeBindReader, s_FocusModeBindClear, ScLocalize("Focus mode bind"), "toggle p_focus_mode 0 1");

			Ui()->ClipDisable();
		}
	}

	CUIRect OthersScrollContentRect;
	OthersScrollContentRect.x = OthersScrollContentX;
	OthersScrollContentRect.y = std::max(Column.y, RightColumn.y) + MarginSmall * 2.0f;
	OthersScrollContentRect.w = OthersScrollContentW;
	OthersScrollContentRect.h = 0.0f;
	s_OthersScrollRegion.AddRect(OthersScrollContentRect);
	EndSettingsBlock();
	s_OthersScrollRegion.End();
}

void CMenus::RenderSettingsSixClientInfo(CUIRect MainView)
{
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float MarginBetweenViews = 20.0f;
	const float HeadlineFontSize = 18.0f;
	const float HeadlineHeight = HeadlineFontSize;

	CUIRect LeftView, RightView, Button, Label, LowerLeftView;
	CUIRect GamesButton;
	MainView.HSplitTop(24.0f, &GamesButton, &MainView);
	static CButtonContainer s_GamesButton;
	if(DoButton_MenuTab(&s_GamesButton, ScLocalize("Mini games"), 0, &GamesButton, IGraphics::CORNER_ALL, nullptr, nullptr, nullptr, nullptr, 4.0f))
		OpenSixClientFun();
	MainView.HSplitTop(10.0f, nullptr, &MainView);
	MainView.HSplitTop(20.0f, nullptr, &MainView);

	MainView.VSplitMid(&LeftView, &RightView, MarginBetweenViews);
	LeftView.VSplitLeft(MarginSmall, nullptr, &LeftView);
	RightView.VSplitRight(MarginSmall, &RightView, nullptr);
	LeftView.HSplitMid(&LeftView, &LowerLeftView, 0.0f);

	LeftView.HSplitTop(HeadlineHeight, &Label, &LeftView);
	DoSettingsBlockTitle(&Label, ScLocalize("Cecen Client Links"), HeadlineFontSize);
	LeftView.HSplitTop(MarginSmall, nullptr, &LeftView);

	static CButtonContainer s_DiscordButton, s_WebsiteButton;
	CUIRect ButtonLeft, ButtonRight;

	LeftView.HSplitTop(LineSize * 2.0f, &Button, &LeftView);
	Button.VSplitMid(&ButtonLeft, &ButtonRight, MarginSmall);
	if(DoButtonLineSize_Menu(&s_DiscordButton, ScLocalize("Discord"), 0, &ButtonLeft, LineSize, false, nullptr, IGraphics::CORNER_ALL, 5.0f, 0.0f, ColorRGBA(0.0f, 0.0f, 0.0f, 0.25f)))
		Client()->ViewLink("https://discord.gg/667");
	if(DoButtonLineSize_Menu(&s_WebsiteButton, ScLocalize("Website"), 0, &ButtonRight, LineSize, false, nullptr, IGraphics::CORNER_ALL, 5.0f, 0.0f, ColorRGBA(0.0f, 0.0f, 0.0f, 0.25f)))
		Client()->ViewLink("https://www.revo667.com");

	LeftView.HSplitTop(MarginSmall, nullptr, &LeftView);
	LeftView.HSplitTop(LineSize, &Label, &LeftView);
	TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.55f);
	Ui()->DoLabel(&Label, "© 2026 667.wtf · discord.gg/667 · contact@revo667.com", 11.0f, TEXTALIGN_ML);
	TextRender()->TextColor(TextRender()->DefaultTextColor());

#if defined(CONF_AUTOUPDATE)
	LeftView.HSplitTop(MarginSmall, nullptr, &LeftView);
	LeftView.HSplitTop(LineSize * 2.0f, &Button, &LeftView);
	Button.VSplitMid(&ButtonLeft, &ButtonRight, MarginSmall);
	static CButtonContainer s_CheckUpdateButton;
	if(DoButtonLineSize_Menu(&s_CheckUpdateButton, ScLocalize("Check update"), 0, &ButtonLeft, LineSize, false, nullptr, IGraphics::CORNER_ALL, 5.0f, 0.0f, ColorRGBA(0.0f, 0.0f, 0.0f, 0.25f)))
		Updater()->CheckForUpdate();
#endif

	LeftView = LowerLeftView;
	LeftView.HSplitBottom(LineSize * 2.0f + MarginSmall * 2.0f + HeadlineFontSize, nullptr, &LeftView);
	LeftView.HSplitTop(HeadlineHeight, &Label, &LeftView);
	DoSettingsBlockTitle(&Label, ScLocalize("Config Files"), HeadlineFontSize);
	LeftView.HSplitTop(MarginSmall, nullptr, &LeftView);

	char aBuf[128 + IO_MAX_PATH_LENGTH];
	CUIRect SixClientConfig;
	LeftView.HSplitTop(LineSize * 2.0f, &Button, &LeftView);
	SixClientConfig = Button;

	static CButtonContainer s_Config;
	if(DoButtonLineSize_Menu(&s_Config, ScLocalize("Cecen Client Settings"), 0, &SixClientConfig, LineSize, false, nullptr, IGraphics::CORNER_ALL, 5.0f, 0.0f, ColorRGBA(0.0f, 0.0f, 0.0f, 0.25f)))
	{
		Storage()->GetCompletePath(IStorage::TYPE_SAVE, s_aConfigDomains[ConfigDomain::SIXCLIENT].m_aConfigPath, aBuf, sizeof(aBuf));
		Client()->ViewFile(aBuf);
	}

	RightView.HSplitTop(HeadlineHeight, &Label, &RightView);
	DoSettingsBlockTitle(&Label, ScLocalize("Cecen Client Developers"), HeadlineFontSize);
	RightView.HSplitTop(MarginSmall, nullptr, &RightView);
	RightView.HSplitTop(MarginSmall, nullptr, &RightView);

	const float TeeSize = 64.0f;
	const float DevNameFontSize = 24.0f;
	const float CardSize = TeeSize + MarginSmall * 2.0f;
	CUIRect TeeRect, DevCardRect;
	static CButtonContainer s_LinkButton1;
	{
		RightView.HSplitTop(CardSize, &DevCardRect, &RightView);
		DevCardRect.VSplitLeft(CardSize, &TeeRect, &Label);
		Label.VSplitLeft(TextRender()->TextWidth(DevNameFontSize, "revo667"), &Label, &Button);
		Button.VSplitLeft(MarginSmall, nullptr, &Button);
		Button.w = DevNameFontSize;
		Button.h = DevNameFontSize;
		Button.y = Label.y + (Label.h / 2.0f - Button.h / 2.0f);
		Ui()->DoLabel(&Label, "revo667", DevNameFontSize, TEXTALIGN_ML);
		if(Ui()->DoButton_FontIcon(&s_LinkButton1, FontIcon::ARROW_UP_RIGHT_FROM_SQUARE, 0, &Button, IGraphics::CORNER_ALL))
			Client()->ViewLink("https://github.com/revo667");
		RenderDevSkin(TeeRect.Center(), TeeSize, "greyfox", "default", true, 364436, 14931191, 0, false, true);
	}
	{
		RightView.HSplitTop(CardSize, &DevCardRect, &RightView);
		DevCardRect.VSplitLeft(CardSize, &TeeRect, &Label);
		Ui()->DoLabel(&Label, "rain cakir", DevNameFontSize, TEXTALIGN_ML);
		RenderDevSkin(TeeRect.Center(), TeeSize, "kir4i", "default", false, 0, 0, 0, false, true);
	}

	RightView.HSplitTop(MarginSmall, nullptr, &RightView);
	RightView.HSplitTop(HeadlineHeight, &Label, &RightView);
	DoSettingsBlockTitle(&Label, ScLocalize("Hide Settings Tabs"), HeadlineFontSize);
	RightView.HSplitTop(MarginSmall, nullptr, &RightView);

	const char *apTabNames[NUM_SIXCLIENT_TABS] = {
		ScLocalize("Visuals"),
		ScLocalize("Gameplay"),
		ScLocalize("Others"),
		ScLocalize("Cosmetics"),
		ScLocalize("Sensitivity"),
		ScLocalize("Assets Editor"),
		ScLocalize("Configs"),
		ScLocalize("Info"),
		ScLocalize("Assets Market"),
		ScLocalize("UI"),
		ScLocalize("Inputs"),
		ScLocalize("Performance"),
		ScLocalize("Badges"),
		ScLocalize("User Customization"),
		ScLocalize("Visual & HUD"),
		ScLocalize("Anti Latency"),
		ScLocalize("Automation"),
		ScLocalize("Bind Wheel"),
		ScLocalize("Chat Binds"),
		ScLocalize("War List"),
		ScLocalize("Status Bar"),
		ScLocalize("TClient"),
	};
	const int aTabOrder[NUM_SIXCLIENT_TABS] = {
		SIXCLIENT_TAB_VISUALS,
		SIXCLIENT_TAB_UI,
		SIXCLIENT_TAB_COSMETICS,
		SIXCLIENT_TAB_TC_VISUAL,
		SIXCLIENT_TAB_TC_STATUSBAR,
		SIXCLIENT_TAB_GAMEPLAY,
		SIXCLIENT_TAB_INPUTS,
		SIXCLIENT_TAB_SENSITIVITY,
		SIXCLIENT_TAB_TC_BINDWHEEL,
		SIXCLIENT_TAB_TC_CHATBINDS,
		SIXCLIENT_TAB_PERFORMANCE,
		SIXCLIENT_TAB_TC_AUTOMATION,
		SIXCLIENT_TAB_BADGES,
		SIXCLIENT_TAB_USER_CUSTOMIZATION,
		SIXCLIENT_TAB_TC_WARLIST,
		SIXCLIENT_TAB_ASSETS,
		SIXCLIENT_TAB_ASSETS_MARKET,
		SIXCLIENT_TAB_OTHERS,
		SIXCLIENT_TAB_CONFIGS,
		SIXCLIENT_TAB_INFO,
	};

	CUIRect LeftSettings, RightSettings;
	RightView.VSplitMid(&LeftSettings, &RightSettings, MarginSmall);

	static CButtonContainer s_aShowTabButtons[NUM_SIXCLIENT_TABS] = {};
	int HideableTabCount = 0;
	int HideableVisibleIndex = 0;
	for(const int Tab : aTabOrder)
	{
		if(Tab == SIXCLIENT_TAB_INFO || Tab == SIXCLIENT_TAB_UI)
			continue;

		++HideableTabCount;
		int Hidden = IsSixClientTabFlagSet(g_Config.m_ScSixClientSettingsTabs, Tab);
		CUIRect *pColumn = HideableVisibleIndex % 2 == 0 ? &LeftSettings : &RightSettings;
		DoButton_CheckBoxAutoVMarginAndSet(&s_aShowTabButtons[Tab], apTabNames[Tab], &Hidden, pColumn, LineSize);
		SetSixClientTabFlag(g_Config.m_ScSixClientSettingsTabs, Tab, Hidden);
		++HideableVisibleIndex;
	}
	const int HideableRows = (HideableTabCount + 1) / 2;
	RightView.HSplitTop(LineSize * (HideableRows + 0.5f), nullptr, &RightView);
}

void CMenus::RenderSettingsSixClientConfigPresets(CUIRect MainView)
{
	const float FontSize = 13.0f;
	const float EditBoxFontSize = 11.0f;
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;

	CScConfigPresets &Presets = GameClient()->m_ScConfigPresets;
	static int s_Selected = -1;
	static CLineInputBuffered<CScConfigPresets::MAX_NAME_LENGTH> s_NameInput;
	if(s_Selected >= (int)Presets.m_vPresets.size())
		s_Selected = (int)Presets.m_vPresets.size() - 1;

	CUIRect Label, Button;
	const bool HasSelection = s_Selected >= 0 && s_Selected < (int)Presets.m_vPresets.size();
	{
		CUIRect Top, NameColumn, Actions;
		MainView.HSplitTop(30.0f + MarginSmall + 30.0f, &Top, &MainView);
		Top.VSplitLeft(300.0f, &NameColumn, &Actions);
		CUIRect NameCard;
		NameColumn.HSplitTop(60.0f, &NameCard, &NameColumn);
		NameCard.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.25f), IGraphics::CORNER_ALL, 5.0f);
		NameCard.Margin(5.0f, &NameCard);
		{
			CUIRect Icon, Text, NameRow;
			NameCard.VSplitLeft(50.0f, &Icon, &Text);
			RenderFontIcon(Icon, FontIcon::FILE, 28.0f, TEXTALIGN_MC);
			Text.VSplitLeft(5.0f, nullptr, &Text);
			const float RowHeight = Text.h / 2.0f;
			Text.HSplitTop(RowHeight, &NameRow, &Text);
			NameRow.VMargin(2.0f, &NameRow);
			Ui()->DoEditBox(&s_NameInput, &NameRow, EditBoxFontSize);
			s_NameInput.SetEmptyText(ScLocalize("Name"));
			char aTime[64];
			str_timestamp_ex(time_timestamp(), aTime, sizeof(aTime), "%d.%m.%Y %H:%M");
			Ui()->DoLabel(&Text, aTime, RowHeight * 0.55f, TEXTALIGN_ML);
		}

		Actions.VSplitLeft(20.0f, nullptr, &Actions);
		CUIRect Row, LeftButton, RightButton;
		Actions.HSplitTop(30.0f, &Row, &Actions);
		Row.VSplitMid(&LeftButton, &RightButton, MarginSmall);
		static CButtonContainer s_LoadButton;
		if(DoButton_Menu(&s_LoadButton, ScLocalize("Load"), 0, &LeftButton) && HasSelection)
			Presets.Load(Presets.m_vPresets[s_Selected].m_aName);
		static CButtonContainer s_SaveButton;
		if(DoButton_Menu(&s_SaveButton, ScLocalize("Save"), 0, &RightButton))
		{
			const char *pName = s_NameInput.GetString();
			if(Presets.SaveNew(pName))
			{
				for(int i = 0; i < (int)Presets.m_vPresets.size(); ++i)
				{
					if(str_comp(Presets.m_vPresets[i].m_aName, pName) == 0)
						s_Selected = i;
				}
				s_NameInput.Clear();
			}
		}
		Actions.HSplitTop(MarginSmall, nullptr, &Actions);
		Actions.HSplitTop(30.0f, &Row, &Actions);
		Row.VSplitMid(&LeftButton, &RightButton, MarginSmall);
		static CButtonContainer s_DeleteButton;
		if(DoButton_Menu(&s_DeleteButton, ScLocalize("Delete"), 0, &LeftButton) && HasSelection)
		{
			Presets.Delete(Presets.m_vPresets[s_Selected].m_aName);
			if(s_Selected >= (int)Presets.m_vPresets.size())
				s_Selected = (int)Presets.m_vPresets.size() - 1;
		}
		static CButtonContainer s_OverrideButton;
		if(DoButton_Menu(&s_OverrideButton, ScLocalize("Override"), 0, &RightButton) && HasSelection)
			Presets.Override(Presets.m_vPresets[s_Selected].m_aName);
	}

	{
		CUIRect Bottom, Saved;
		MainView.HSplitBottom(LineSize + MarginSmall, &MainView, &Bottom);
		Bottom.HSplitTop(MarginSmall, nullptr, &Bottom);
		Bottom.VSplitLeft(170.0f, &Button, &Bottom);
		static CButtonContainer s_FolderButton;
		char aFolder[64];
		str_format(aFolder, sizeof(aFolder), "%s %s", ScLocalize("Configs"), ScLocalize("Folder"));
		if(DoButton_Menu(&s_FolderButton, aFolder, 0, &Button))
			Presets.OpenFolder();
		Bottom.VSplitRight(120.0f, nullptr, &Saved);
		char aBuf[64];
		str_format(aBuf, sizeof(aBuf), ScLocalize("Saved: %d"), (int)Presets.m_vPresets.size());
		Ui()->DoLabel(&Saved, aBuf, FontSize, TEXTALIGN_MR);
	}

	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	static CListBox s_ListBox;
	s_ListBox.DoStart(64.0f, Presets.m_vPresets.size(), MainView.w / 220.0f, 3, s_Selected, &MainView, true, IGraphics::CORNER_ALL, true);
	static std::vector<int> s_Ids;
	if(s_Ids.size() < Presets.m_vPresets.size())
		s_Ids.resize(Presets.m_vPresets.size());
	for(int i = 0; i < (int)Presets.m_vPresets.size(); ++i)
	{
		const CListboxItem Item = s_ListBox.DoNextItem(&s_Ids[i], s_Selected == i);
		if(!Item.m_Visible)
			continue;

		CUIRect Icon, Text;
		Item.m_Rect.VSplitLeft(50.0f, &Icon, &Text);
		Text.VSplitLeft(5.0f, nullptr, &Text);
		RenderFontIcon(Icon, FontIcon::FILE, 28.0f, TEXTALIGN_MC);

		char aTime[64];
		str_timestamp_ex(Presets.m_vPresets[i].m_Time, aTime, sizeof(aTime), "%d.%m.%Y %H:%M");
		char aChanges[64];
		str_format(aChanges, sizeof(aChanges), ScLocalize("Changes: %d"), Presets.m_vPresets[i].m_Changes);
		const float RowHeight = Text.h / 3.0f;
		Text.HSplitTop(RowHeight, &Label, &Text);
		Ui()->DoLabel(&Label, Presets.m_vPresets[i].m_aName, RowHeight * 0.8f, TEXTALIGN_ML);
		Text.HSplitTop(RowHeight, &Label, &Text);
		Ui()->DoLabel(&Label, aTime, RowHeight * 0.7f, TEXTALIGN_ML);
		Ui()->DoLabel(&Text, aChanges, RowHeight * 0.7f, TEXTALIGN_ML);
	}
	s_Selected = s_ListBox.DoEnd();
}

void CMenus::RenderSettingsSixClientWeaponGlow(CUIRect &Column)
{
	constexpr float LineSize = 19.0f;
	constexpr float MarginSmall = 3.5f;
	constexpr float PreviewHeight = 92.0f;
	static int s_Weapon = 0;
	static CButtonContainer s_aWeaponButtons[3];
	static CButtonContainer s_aModeButtons[4];
	static CButtonContainer s_aResetColor[3];
	static CButtonContainer s_ResetButton;
	const char *apTitles[] = {ScLocalize("Laser Glow"), ScLocalize("Shotgun Glow"), ScLocalize("Rocket Glow")};
	const char *apWeapons[] = {ScLocalize("Laser"), ScLocalize("Shotgun"), ScLocalize("Rocket")};
	const char *apModes[] = {ScLocalize("Classic"), ScLocalize("Prism"), ScLocalize("Pulse"), ScLocalize("Crystal")};
	int *apEnabled[] = {&g_Config.m_ScLaserGlow, &g_Config.m_ScShotgunGlow, &g_Config.m_ScRocketGlow};
	int *apPower[] = {&g_Config.m_ScLaserGlowPower, &g_Config.m_ScShotgunGlowPower, &g_Config.m_ScRocketGlowPower};
	int *apMode[] = {&g_Config.m_ScLaserGlowMode, &g_Config.m_ScShotgunGlowMode, &g_Config.m_ScRocketGlowMode};
	unsigned *apColor[] = {&g_Config.m_ScLaserGlowColor, &g_Config.m_ScShotgunGlowColor, &g_Config.m_ScRocketGlowColor};
	const unsigned aDefaultColors[] = {DefaultConfig::ScLaserGlowColor, DefaultConfig::ScShotgunGlowColor, DefaultConfig::ScRocketGlowColor};
	const float NukeHeight = s_Weapon == 2 ? (g_Config.m_ScMemeNukeExplosion ? 4 : 2) * (LineSize + MarginSmall) : 0.0f;
	const float Height = 6 * (LineSize + MarginSmall) + PreviewHeight + MarginSmall + NukeHeight;
	CUIRect Block;
	Column.HSplitTop(Height, &Block, &Column);
	CUIRect Background = Block;
	Background.Margin(-10.0f, &Background);
	SixClientUiTheme::DrawUiBlock(&Background, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScLaserGlow, &Background);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScShotgunGlow, &Background);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScRocketGlow, &Background);
	CUIRect Row, Button;
	Block.HSplitTop(LineSize, &Row, &Block);
	CUIRect ResetButton;
	Row.VSplitRight(LineSize + 8.0f, &Row, &ResetButton);
	const bool ResetClicked = Ui()->DoButton_FontIcon(&s_ResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &ResetButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_ResetButton, &ResetButton, ScLocalize("Reset to defaults"));
	Ui()->DoLabel(&Row, apTitles[s_Weapon], 20.0f, TEXTALIGN_ML);
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Row, &Block);
	const float WeaponWidth = Row.w / 3.0f;
	int NextWeapon = s_Weapon;
	for(int i = 0; i < 3; ++i)
	{
		Row.VSplitLeft(WeaponWidth, &Button, &Row);
		Button.HMargin(2.0f, &Button);
		const int Corners = i == 0 ? IGraphics::CORNER_L : (i == 2 ? IGraphics::CORNER_R : IGraphics::CORNER_NONE);
		if(DoButton_Menu(&s_aWeaponButtons[i], apWeapons[i], s_Weapon == i, &Button, BUTTONFLAG_LEFT, nullptr, Corners))
			NextWeapon = i;
	}
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Row, &Block);
	DoButton_CheckBoxAutoVMarginAndSet(apEnabled[s_Weapon], (*(apEnabled[s_Weapon]) ? ScLocalize("Enabled") : ScLocalize("Disabled")), apEnabled[s_Weapon], &Row, LineSize);
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Row, &Block);
	Ui()->DoScrollbarOption(apPower[s_Weapon], apPower[s_Weapon], &Row, ScLocalize("Power"), 0, 100, &CUi::ms_LinearScrollbarScale, 0u, "%");
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	DoLine_ColorPicker(&s_aResetColor[s_Weapon], LineSize, 15.0f, MarginSmall, &Block, ScLocalize("Color"), apColor[s_Weapon],
		color_cast<ColorRGBA>(ColorHSLA(aDefaultColors[s_Weapon])), false, nullptr, false);
	CUIRect Preview;
	Block.HSplitTop(PreviewHeight, &Preview, &Block);
	Ui()->ClipEnable(&Preview);
	if(s_Weapon == 0)
		DoLaserPreview(&Preview, ColorHSLA(g_Config.m_ClLaserRifleOutlineColor), ColorHSLA(g_Config.m_ClLaserRifleInnerColor), LASERTYPE_RIFLE);
	else if(s_Weapon == 1)
		DoLaserPreview(&Preview, ColorHSLA(g_Config.m_ClLaserShotgunOutlineColor), ColorHSLA(g_Config.m_ClLaserShotgunInnerColor), LASERTYPE_SHOTGUN);
	else
		DoRocketPreview(&Preview);
	Ui()->ClipDisable();
	Block.HSplitTop(MarginSmall, nullptr, &Block);
	Block.HSplitTop(LineSize, &Row, &Block);
	const float ModeWidth = Row.w / 4.0f;
	for(int i = 0; i < 4; ++i)
	{
		Row.VSplitLeft(ModeWidth, &Button, &Row);
		Button.HMargin(2.0f, &Button);
		const int Corners = i == 0 ? IGraphics::CORNER_L : (i == 3 ? IGraphics::CORNER_R : IGraphics::CORNER_NONE);
		if(DoButton_Menu(&s_aModeButtons[i], apModes[i], *apMode[s_Weapon] == i, &Button, BUTTONFLAG_LEFT, nullptr, Corners))
			*apMode[s_Weapon] = i;
	}
	if(s_Weapon == 2)
	{
		Block.HSplitTop(MarginSmall, nullptr, &Block);
		Block.HSplitTop(LineSize, &Row, &Block);
		Ui()->DoLabel(&Row, ScLocalize("Nuke effects"), 16.0f, TEXTALIGN_ML);
		Block.HSplitTop(MarginSmall, nullptr, &Block);
		Block.HSplitTop(LineSize, &Row, &Block);
		const bool NukeExpanded = g_Config.m_ScMemeNukeExplosion != 0;
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScMemeNukeExplosion, ScLocalize("Enable Nuke effects"), &g_Config.m_ScMemeNukeExplosion, &Row, LineSize);
		if(NukeExpanded)
		{
			Block.HSplitTop(MarginSmall, nullptr, &Block);
			Block.HSplitTop(LineSize, &Row, &Block);
			Ui()->DoScrollbarOption(&g_Config.m_ScMemeNukeShake, &g_Config.m_ScMemeNukeShake, &Row, ScLocalize("Screen shake"), 0, 200, &CUi::ms_LinearScrollbarScale, 0u, "%");
			Block.HSplitTop(MarginSmall, nullptr, &Block);
			Block.HSplitTop(LineSize, &Row, &Block);
			Ui()->DoScrollbarOption(&g_Config.m_ScMemeNukeScale, &g_Config.m_ScMemeNukeScale, &Row, ScLocalize("Nuke size"), 20, 300, &CUi::ms_LinearScrollbarScale, 0u, "%");
		}
	}
	if(ResetClicked)
	{
		const int aDefaultEnabled[] = {DefaultConfig::ScLaserGlow, DefaultConfig::ScShotgunGlow, DefaultConfig::ScRocketGlow};
		const int aDefaultPower[] = {DefaultConfig::ScLaserGlowPower, DefaultConfig::ScShotgunGlowPower, DefaultConfig::ScRocketGlowPower};
		const int aDefaultModes[] = {DefaultConfig::ScLaserGlowMode, DefaultConfig::ScShotgunGlowMode, DefaultConfig::ScRocketGlowMode};
		*apEnabled[s_Weapon] = aDefaultEnabled[s_Weapon];
		*apPower[s_Weapon] = aDefaultPower[s_Weapon];
		*apMode[s_Weapon] = aDefaultModes[s_Weapon];
		*apColor[s_Weapon] = aDefaultColors[s_Weapon];
		if(s_Weapon == 2)
		{
			g_Config.m_ScMemeNukeExplosion = DefaultConfig::ScMemeNukeExplosion;
			g_Config.m_ScMemeNukeShake = DefaultConfig::ScMemeNukeShake;
			g_Config.m_ScMemeNukeScale = DefaultConfig::ScMemeNukeScale;
		}
	}
	s_Weapon = NextWeapon;
}

void CMenus::DoRocketPreview(const CUIRect *pRect)
{
	CUIRect Section = *pRect;

	const vec2 From = vec2(Section.x + 36.0f, Section.y + Section.h * 0.5f);
	const vec2 Pos = vec2(Section.x + Section.w - 36.0f, Section.y + Section.h * 0.5f);

	if(g_Config.m_ScRocketGlow)
	{
		const float Power = (float)g_Config.m_ScRocketGlowPower;
		const int Mode = std::clamp(g_Config.m_ScRocketGlowMode, 0, 3);
		const int NumPoints = 16;
		vec2 aPoints[16];
		float aAlphas[16];
		const float GlobalTime = Client()->GlobalTime();

		for(int i = 0; i < NumPoints; ++i)
		{
			float t = (float)i / (float)(NumPoints - 1);
			float Arc = std::sin(t * pi) * 10.0f * std::sin(GlobalTime * 3.0f + t * 2.0f);
			aPoints[i] = mix(Pos, From, t) + vec2(0.0f, Arc);
			aAlphas[i] = 1.0f;
		}
		GameClient()->m_WeaponVfx.RenderRocketTrajectory(aPoints, aAlphas, NumPoints, Mode, Power);
	}

	Graphics()->TextureSet(GameClient()->m_GameSkin.m_SpriteWeaponGrenade);
	Graphics()->SelectSprite(SPRITE_WEAPON_GRENADE_BODY);
	Graphics()->QuadsBegin();
	Graphics()->QuadsSetSubset(0, 0, 1, 1);
	Graphics()->DrawSprite(From.x, From.y, 48.0f);
	Graphics()->QuadsEnd();

	if(GameClient()->m_GameSkin.m_aSpriteWeaponProjectiles[WEAPON_GRENADE].IsValid())
	{
		Graphics()->TextureSet(GameClient()->m_GameSkin.m_aSpriteWeaponProjectiles[WEAPON_GRENADE]);
		Graphics()->SelectSprite(SPRITE_WEAPON_GRENADE_PROJ);
		Graphics()->QuadsBegin();
		Graphics()->QuadsSetSubset(0, 0, 1, 1);
		Graphics()->DrawSprite(Pos.x, Pos.y, 24.0f);
		Graphics()->QuadsEnd();
	}
}

void CMenus::RenderSettingsSixClientParticles3D(CUIRect &Column)
{
	CUIRect MainView;
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;
	CUIRect Content, Label, Button;

	const float Particles3DColorPickerLineSize = 22.0f;
	const float Particles3DColorPickerLabelSize = 12.0f;
	const float Particles3DColorPickerSpacing = 3.5f;
	const bool Particles3DEnabled = g_Config.m_Bc3dParticles != 0;
	const bool Particles3DShowCustomColor = Particles3DEnabled && g_Config.m_Bc3dParticlesColorMode == 1;
	const float Particles3DExpandedTargetHeight =
		(MarginSmall + LineSize) * 5.0f + (Particles3DShowCustomColor ? MarginSmall + Particles3DColorPickerLineSize + Particles3DColorPickerSpacing : 0.0f);
	const float Particles3DExpandedHeight = SC_MODULE_REVEAL(Particles3DEnabled, Particles3DExpandedTargetHeight, Client()->RenderFrameTime());
	const float Particles3DContentHeight = LineSize + MarginSmall + LineSize + Particles3DExpandedHeight;

	CUIRect Particles3DBlock;
	Column.HSplitTop(Particles3DContentHeight, &Particles3DBlock, &Column);

	CUIRect Particles3DBlockBg = Particles3DBlock;
	Particles3DBlockBg.w += BlockPadding;
	Particles3DBlockBg.h += BlockPadding;
	Particles3DBlockBg.x -= BlockPadding * 0.5f;
	Particles3DBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&Particles3DBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_Bc3dParticles, &Particles3DBlockBg);

	MainView = Particles3DBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	CUIRect Particles3DTitleLabel, Particles3DResetButton;
	Label.VSplitRight(LineSize + 8.0f, &Particles3DTitleLabel, &Particles3DResetButton);
	static CButtonContainer s_3DParticlesResetButton;
	if(Ui()->DoButton_FontIcon(&s_3DParticlesResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &Particles3DResetButton, BUTTONFLAG_LEFT))
	{
		g_Config.m_Bc3dParticlesType = DefaultConfig::Bc3dParticlesType;
		g_Config.m_Bc3dParticlesDensity = DefaultConfig::Bc3dParticlesDensity;
		g_Config.m_Bc3dParticlesSizeMax = DefaultConfig::Bc3dParticlesSizeMax;
		g_Config.m_Bc3dParticlesSpeed = DefaultConfig::Bc3dParticlesSpeed;
		g_Config.m_Bc3dParticlesDepth = DefaultConfig::Bc3dParticlesDepth;
		g_Config.m_Bc3dParticlesAlpha = DefaultConfig::Bc3dParticlesAlpha;
		g_Config.m_Bc3dParticlesPushRadius = DefaultConfig::Bc3dParticlesPushRadius;
		g_Config.m_Bc3dParticlesPushStrength = DefaultConfig::Bc3dParticlesPushStrength;
		g_Config.m_Bc3dParticlesCollide = DefaultConfig::Bc3dParticlesCollide;
		g_Config.m_Bc3dParticlesViewMargin = DefaultConfig::Bc3dParticlesViewMargin;
		g_Config.m_Bc3dParticlesColorMode = DefaultConfig::Bc3dParticlesColorMode;
		g_Config.m_Bc3dParticlesColor = DefaultConfig::Bc3dParticlesColor;
		g_Config.m_Bc3dParticlesGlow = DefaultConfig::Bc3dParticlesGlow;
	}
	Ui()->DoToolTip(&s_3DParticlesResetButton, &Particles3DResetButton, ScLocalize("Reset to defaults"));
	DoSettingsBlockTitle(&Particles3DTitleLabel, ScLocalize("3D Particles"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	MainView.HSplitTop(LineSize, &Content, &MainView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_Bc3dParticles, ScLocalize("Enable 3D Particles"), &g_Config.m_Bc3dParticles, &Content, LineSize);

	if(Particles3DExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = Particles3DExpandedHeight;
		Ui()->ClipEnable(&Visible);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_Bc3dParticlesDensity, &g_Config.m_Bc3dParticlesDensity, &Button, ScLocalize("Density"), 1, 600);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		CUIRect Particles3DTypeLabel, Particles3DTypeSelect;
		Button.VSplitLeft(150.0f, &Particles3DTypeLabel, &Particles3DTypeSelect);
		Ui()->DoLabel(&Particles3DTypeLabel, ScLocalize("Particle type"), 14.0f, TEXTALIGN_ML);

		static CUi::SDropDownState s_3DParticlesTypeState;
		static CScrollRegion s_3DParticlesTypeScrollRegion;
		s_3DParticlesTypeState.m_SelectionPopupContext.m_pScrollRegion = &s_3DParticlesTypeScrollRegion;
		const char *Ap3DParticleTypes[3] = {
			ScLocalize("Cube"),
			ScLocalize("Heart"),
			ScLocalize("Mixed"),
		};
		g_Config.m_Bc3dParticlesType = Ui()->DoDropDown(&Particles3DTypeSelect, g_Config.m_Bc3dParticlesType - 1, Ap3DParticleTypes, (int)std::size(Ap3DParticleTypes), s_3DParticlesTypeState) + 1;

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_Bc3dParticlesSizeMax, &g_Config.m_Bc3dParticlesSizeMax, &Button, ScLocalize("Size"), 2, 200);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		CUIRect Particles3DColorModeLabel, Particles3DColorModeSelect;
		Button.VSplitLeft(150.0f, &Particles3DColorModeLabel, &Particles3DColorModeSelect);
		Ui()->DoLabel(&Particles3DColorModeLabel, ScLocalize("Color mode"), 14.0f, TEXTALIGN_ML);

		static CUi::SDropDownState s_3DParticlesColorModeState;
		static CScrollRegion s_3DParticlesColorModeScrollRegion;
		s_3DParticlesColorModeState.m_SelectionPopupContext.m_pScrollRegion = &s_3DParticlesColorModeScrollRegion;
		const char *Ap3DParticleColorModes[2] = {
			ScLocalize("Custom"),
			ScLocalize("Random"),
		};
		g_Config.m_Bc3dParticlesColorMode = Ui()->DoDropDown(&Particles3DColorModeSelect, g_Config.m_Bc3dParticlesColorMode - 1, Ap3DParticleColorModes, (int)std::size(Ap3DParticleColorModes), s_3DParticlesColorModeState) + 1;

		if(Particles3DShowCustomColor)
		{
			static CButtonContainer s_3DParticlesColorButton;
			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			DoLine_ColorPicker(&s_3DParticlesColorButton, Particles3DColorPickerLineSize, Particles3DColorPickerLabelSize, Particles3DColorPickerSpacing, &MainView, ScLocalize("Color"), &g_Config.m_Bc3dParticlesColor, ColorRGBA(1.0f, 1.0f, 1.0f), false);
		}

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_Bc3dParticlesGlow, ScLocalize("Glow"), &g_Config.m_Bc3dParticlesGlow, &Content, LineSize);

		Ui()->ClipDisable();
	}
}

void CMenus::RenderSettingsSixClientCursorTrail(CUIRect &Column)
{
	CUIRect MainView;
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;
	CUIRect Content, Label, Button;

	const bool CursorTrailExpanded = g_Config.m_ScCursorTrail != 0;
	const bool CursorTrailCustom = CursorTrailExpanded && g_Config.m_ScCursorTrailMode == 1;
	const float CursorTrailTargetHeight = 6.0f * (MarginSmall + LineSize) + (CursorTrailCustom ? MarginSmall + LineSize : 0.0f);
	const float CursorTrailExpandedHeight = SC_MODULE_REVEAL(CursorTrailExpanded, CursorTrailTargetHeight, Client()->RenderFrameTime());
	const float CursorTrailBlockHeight = 2.0f * LineSize + MarginSmall + CursorTrailExpandedHeight;
	CUIRect CursorTrailBlock;
	Column.HSplitTop(CursorTrailBlockHeight, &CursorTrailBlock, &Column);
	CUIRect CursorTrailBlockBg = CursorTrailBlock;
	CursorTrailBlockBg.w += BlockPadding;
	CursorTrailBlockBg.h += BlockPadding;
	CursorTrailBlockBg.x -= BlockPadding * 0.5f;
	CursorTrailBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&CursorTrailBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScCursorTrail, &CursorTrailBlockBg);
	MainView = CursorTrailBlock;
	MainView.HSplitTop(LineSize, &Label, &MainView);
	CUIRect CursorTrailTitleLabel, CursorTrailResetButton;
	Label.VSplitRight(LineSize + 8.0f, &CursorTrailTitleLabel, &CursorTrailResetButton);
	static CButtonContainer s_CursorTrailResetButton;
	if(Ui()->DoButton_FontIcon(&s_CursorTrailResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &CursorTrailResetButton, BUTTONFLAG_LEFT))
	{
		g_Config.m_ScCursorTrailMode = DefaultConfig::ScCursorTrailMode;
		g_Config.m_ScCursorTrailTrailImage[0] = '\0';
		g_Config.m_ScCursorTrailTrailSize = DefaultConfig::ScCursorTrailTrailSize;
		g_Config.m_ScCursorTrailNumberOfFrames = DefaultConfig::ScCursorTrailNumberOfFrames;
		g_Config.m_ScCursorTrailOpacity = DefaultConfig::ScCursorTrailOpacity;
		g_Config.m_ScCursorTrailSamplingFps = DefaultConfig::ScCursorTrailSamplingFps;
		g_Config.m_ScCursorTrailDisableMovement = DefaultConfig::ScCursorTrailDisableMovement;
		GameClient()->m_CursorTrail.Reload();
	}
	DoSettingsBlockTitle(&CursorTrailTitleLabel, ScLocalize("Cursor Trail"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);
	MainView.HSplitTop(LineSize, &Content, &MainView);
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCursorTrail, (g_Config.m_ScCursorTrail ? ScLocalize("Enabled") : ScLocalize("Disabled")), &g_Config.m_ScCursorTrail, &Content, LineSize);

	if(CursorTrailExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = CursorTrailExpandedHeight;
		Ui()->ClipEnable(&Visible);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		static CUi::SDropDownState s_CursorTrailModeState;
		static CScrollRegion s_CursorTrailModeScrollRegion;
		s_CursorTrailModeState.m_SelectionPopupContext.m_pScrollRegion = &s_CursorTrailModeScrollRegion;
		const char *apCursorTrailModes[] = {ScLocalize("Cursor"), ScLocalize("Custom")};
		CUIRect ModeLabel, ModeRow;
		Content.VSplitLeft(110.0f, &ModeLabel, &ModeRow);
		Ui()->DoLabel(&ModeLabel, ScLocalize("Mode"), 12.0f, TEXTALIGN_ML);
		g_Config.m_ScCursorTrailMode = Ui()->DoDropDown(&ModeRow, g_Config.m_ScCursorTrailMode, apCursorTrailModes, std::size(apCursorTrailModes), s_CursorTrailModeState);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScCursorTrailTrailSize, &g_Config.m_ScCursorTrailTrailSize, &Button, ScLocalize("Trail size"), 10, 100, &CUi::ms_LinearScrollbarScale, 0u, "%");
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScCursorTrailNumberOfFrames, &g_Config.m_ScCursorTrailNumberOfFrames, &Button, ScLocalize("Number of frames"), 1, 10);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScCursorTrailOpacity, &g_Config.m_ScCursorTrailOpacity, &Button, ScLocalize("Opacity"), 0, 100, &CUi::ms_LinearScrollbarScale, 0u, "%");
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScCursorTrailSamplingFps, &g_Config.m_ScCursorTrailSamplingFps, &Button, ScLocalize("Sampling FPS"), 24, 120);
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScCursorTrailDisableMovement, ScLocalize("Disable movement"), &g_Config.m_ScCursorTrailDisableMovement, &Content, LineSize);
		if(CursorTrailCustom)
		{
			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			struct SCursorTrailFileListContext
			{
				std::vector<std::string> *m_pLabels;
				std::vector<std::string> *m_pPaths;
			};
			auto CursorTrailFileListScan = [](const char *pName, int IsDir, int StorageType, void *pUser) {
				(void)StorageType;
				if(IsDir)
					return 0;
				const std::string Ext = MediaDecoder::ExtractExtensionLower(pName);
				if(Ext != "png" && Ext != "jpg" && Ext != "jpeg" && Ext != "webp" && Ext != "bmp" && Ext != "avif")
					return 0;
				auto *pContext = static_cast<SCursorTrailFileListContext *>(pUser);
				pContext->m_pLabels->emplace_back(pName);
				pContext->m_pPaths->emplace_back(std::string("667Client/CTrails/") + pName);
				return 0;
			};
			Storage()->CreateFolder("667Client", IStorage::TYPE_SAVE);
			Storage()->CreateFolder("667Client/CTrails", IStorage::TYPE_SAVE);
			static std::vector<std::string> s_vCursorTrailFileLabels, s_vCursorTrailFilePaths;
			s_vCursorTrailFileLabels.clear();
			s_vCursorTrailFilePaths.clear();
			SCursorTrailFileListContext CursorTrailFileContext{&s_vCursorTrailFileLabels, &s_vCursorTrailFilePaths};
			Storage()->ListDirectory(IStorage::TYPE_SAVE, "667Client/CTrails", CursorTrailFileListScan, &CursorTrailFileContext);
			std::vector<int> vSortedCursorTrailIndices(s_vCursorTrailFileLabels.size());
			for(size_t i = 0; i < vSortedCursorTrailIndices.size(); ++i)
				vSortedCursorTrailIndices[i] = (int)i;
			std::sort(vSortedCursorTrailIndices.begin(), vSortedCursorTrailIndices.end(), [&](int Left, int Right) {
				return str_comp_nocase(s_vCursorTrailFileLabels[Left].c_str(), s_vCursorTrailFileLabels[Right].c_str()) < 0;
			});
			static std::vector<std::string> s_vCursorTrailDropDownLabels;
			static std::vector<const char *> s_vCursorTrailDropDownLabelPtrs;
			s_vCursorTrailDropDownLabels.clear();
			s_vCursorTrailDropDownLabelPtrs.clear();
			for(int Index : vSortedCursorTrailIndices)
				s_vCursorTrailDropDownLabels.push_back(s_vCursorTrailFileLabels[Index]);
			for(const std::string &LabelString : s_vCursorTrailDropDownLabels)
				s_vCursorTrailDropDownLabelPtrs.push_back(LabelString.c_str());
			int SelectedCursorTrailFile = -1;
			for(size_t i = 0; i < vSortedCursorTrailIndices.size(); ++i)
				if(str_comp(g_Config.m_ScCursorTrailTrailImage, s_vCursorTrailFilePaths[vSortedCursorTrailIndices[i]].c_str()) == 0)
					SelectedCursorTrailFile = (int)i;
			CUIRect CursorTrailPathRow, CursorTrailFolderButton, CursorTrailReloadButton;
			MainView.HSplitTop(LineSize, &CursorTrailPathRow, &MainView);
			CursorTrailPathRow.VSplitRight(20.0f, &CursorTrailPathRow, &CursorTrailFolderButton);
			CursorTrailPathRow.VSplitRight(MarginSmall, &CursorTrailPathRow, nullptr);
			CursorTrailPathRow.VSplitRight(20.0f, &CursorTrailPathRow, &CursorTrailReloadButton);
			CursorTrailPathRow.VSplitRight(MarginSmall, &CursorTrailPathRow, nullptr);
			if(s_vCursorTrailDropDownLabelPtrs.empty())
			{
				static CButtonContainer s_CursorTrailEmptyButton;
				CUIRect CursorTrailPathLabel, CursorTrailEmptyRow;
				CursorTrailPathRow.VSplitLeft(110.0f, &CursorTrailPathLabel, &CursorTrailEmptyRow);
				Ui()->DoLabel(&CursorTrailPathLabel, ScLocalize("Trail image"), 12.0f, TEXTALIGN_ML);
				DoButton_Menu(&s_CursorTrailEmptyButton, ScLocalize("No images in CTrails folder"), -1, &CursorTrailEmptyRow);
			}
			else
			{
				static CUi::SDropDownState s_CursorTrailFileDropDownState;
				static CScrollRegion s_CursorTrailFileDropDownScrollRegion;
				s_CursorTrailFileDropDownState.m_SelectionPopupContext.m_pScrollRegion = &s_CursorTrailFileDropDownScrollRegion;
				CUIRect CursorTrailPathLabel, CursorTrailDropDown;
				CursorTrailPathRow.VSplitLeft(110.0f, &CursorTrailPathLabel, &CursorTrailDropDown);
				Ui()->DoLabel(&CursorTrailPathLabel, ScLocalize("Trail image"), 12.0f, TEXTALIGN_ML);
				const int NewSelectedCursorTrailFile = Ui()->DoDropDown(&CursorTrailDropDown, SelectedCursorTrailFile, s_vCursorTrailDropDownLabelPtrs.data(), s_vCursorTrailDropDownLabelPtrs.size(), s_CursorTrailFileDropDownState);
				if(NewSelectedCursorTrailFile != SelectedCursorTrailFile && NewSelectedCursorTrailFile >= 0 && NewSelectedCursorTrailFile < (int)vSortedCursorTrailIndices.size())
				{
					const int SortedIndex = vSortedCursorTrailIndices[NewSelectedCursorTrailFile];
					str_copy(g_Config.m_ScCursorTrailTrailImage, s_vCursorTrailFilePaths[SortedIndex].c_str(), sizeof(g_Config.m_ScCursorTrailTrailImage));
					GameClient()->m_CursorTrail.Reload();
				}
			}
			static CButtonContainer s_CursorTrailFolderButton, s_CursorTrailReloadButton;
			if(Ui()->DoButton_FontIcon(&s_CursorTrailReloadButton, FontIcon::ARROW_ROTATE_RIGHT, 0, &CursorTrailReloadButton, BUTTONFLAG_LEFT))
				GameClient()->m_CursorTrail.Reload();
			if(Ui()->DoButton_FontIcon(&s_CursorTrailFolderButton, FontIcon::FOLDER, 0, &CursorTrailFolderButton, BUTTONFLAG_LEFT))
			{
				Storage()->CreateFolder("667Client", IStorage::TYPE_SAVE);
				Storage()->CreateFolder("667Client/CTrails", IStorage::TYPE_SAVE);
				char aBuf[IO_MAX_PATH_LENGTH];
				Storage()->GetCompletePath(IStorage::TYPE_SAVE, "667Client/CTrails", aBuf, sizeof(aBuf));
				Client()->ViewFile(aBuf);
			}
		}
		Ui()->ClipDisable();
	}
}

void CMenus::RenderSettingsSixClientKeystrokes(CUIRect &Column)
{
	CUIRect MainView;
	const float LineSize = SixClientSettingsColumns::RowHeight();
	const float MarginSmall = 3.5f;
	const float HeadlineFontSize = 18.0f;
	const float MarginBetweenViews = 20.0f;
	const float BlockPadding = MarginBetweenViews * 0.5f;
	CUIRect Content, Label, Button;
	const auto DoHighFpsIntakeTooltip = [&](const void *pId, const CUIRect &Row) {
		Ui()->DoToolTip(pId, &Row, ScLocalize("high fps intake"));
		Ui()->Tooltips()->SetFadeTime(pId, 0.0f);
		Ui()->Tooltips()->SetTextColor(pId, ColorRGBA(1.0f, 0.55f, 0.16f, 1.0f));
	};

	const bool KeystrokesIsMinecraft = g_Config.m_ScKeystrokesStyle == 1;
	const bool KeystrokesKeyboardExpanded = g_Config.m_ScKeystrokesKeyboard != 0;
	const bool KeystrokesMouseExpanded = !KeystrokesIsMinecraft && g_Config.m_ScKeystrokesMouse != 0;
	const float KeystrokesMcOptionsRows = 2.0f + (g_Config.m_ScKeystrokesMcLayout == 1 ? 3.0f : 0.0f);
	const float KeystrokesClassicPresetHeight = SC_MODULE_REVEAL(!KeystrokesIsMinecraft && KeystrokesKeyboardExpanded, MarginSmall + LineSize, Client()->RenderFrameTime());
	const float KeystrokesMouseExpandedHeight = SC_MODULE_REVEAL(KeystrokesMouseExpanded, MarginSmall + LineSize, Client()->RenderFrameTime());
	const float KeystrokesMinecraftExpandedHeight = SC_MODULE_REVEAL(KeystrokesIsMinecraft && KeystrokesKeyboardExpanded, (MarginSmall + LineSize) * KeystrokesMcOptionsRows, Client()->RenderFrameTime());
	const float KeystrokesClassicBodyHeight = LineSize + KeystrokesClassicPresetHeight + MarginSmall + LineSize + KeystrokesMouseExpandedHeight;
	const float KeystrokesMinecraftBodyHeight = LineSize + KeystrokesMinecraftExpandedHeight;
	const float KeystrokesBodyHeight = KeystrokesIsMinecraft ? KeystrokesMinecraftBodyHeight : KeystrokesClassicBodyHeight;
	const float KeystrokesBlockHeight = LineSize + MarginSmall + LineSize + MarginSmall + KeystrokesBodyHeight;

	CUIRect KeystrokesBlock;
	Column.HSplitTop(KeystrokesBlockHeight, &KeystrokesBlock, &Column);

	CUIRect KeystrokesBlockBg = KeystrokesBlock;
	KeystrokesBlockBg.w += BlockPadding;
	KeystrokesBlockBg.h += BlockPadding;
	KeystrokesBlockBg.x -= BlockPadding * 0.5f;
	KeystrokesBlockBg.y -= BlockPadding * 0.5f;
	SixClientUiTheme::DrawUiBlock(&KeystrokesBlockBg, IGraphics::CORNER_ALL, 10.0f);
	SixClientSettingsSearch::DrawBlockHighlight(&g_Config.m_ScKeystrokesKeyboard, &KeystrokesBlockBg);

	MainView = KeystrokesBlock;

	MainView.HSplitTop(LineSize, &Label, &MainView);
	CUIRect KeystrokesTitleLabel, KeystrokesHudEditorButton, KeystrokesResetButton;
	Label.VSplitRight(LineSize + 8.0f, &Label, &KeystrokesResetButton);
	Label.VSplitRight(MarginSmall, &Label, nullptr);
	Label.VSplitRight(LineSize + 8.0f, &KeystrokesTitleLabel, &KeystrokesHudEditorButton);
	static CButtonContainer s_KeystrokesResetButton;
	if(Ui()->DoButton_FontIcon(&s_KeystrokesResetButton, FontIcon::ARROW_ROTATE_LEFT, 0, &KeystrokesResetButton, BUTTONFLAG_LEFT))
	{
		g_Config.m_ScKeystrokesStyle = DefaultConfig::ScKeystrokesStyle;
		g_Config.m_ScKeystrokesKeyboardPreset = DefaultConfig::ScKeystrokesKeyboardPreset;
		g_Config.m_ScKeystrokesMousePreset = DefaultConfig::ScKeystrokesMousePreset;
		g_Config.m_ScKeystrokesMcLayout = DefaultConfig::ScKeystrokesMcLayout;
		g_Config.m_ScKeystrokesMcShowLmb = DefaultConfig::ScKeystrokesMcShowLmb;
		g_Config.m_ScKeystrokesMcShowRmb = DefaultConfig::ScKeystrokesMcShowRmb;
		g_Config.m_ScKeystrokesMcShowSpace = DefaultConfig::ScKeystrokesMcShowSpace;
		g_Config.m_ScKeystrokesMcPressedOpacity = DefaultConfig::ScKeystrokesMcPressedOpacity;
	}
	Ui()->DoToolTip(&s_KeystrokesResetButton, &KeystrokesResetButton, ScLocalize("Reset to defaults"));
	static CButtonContainer s_KeystrokesHudEditorButton;
	const bool KeystrokesCanOpenHudEditor = Client()->State() == IClient::STATE_ONLINE || Client()->State() == IClient::STATE_DEMOPLAYBACK;
	const bool KeystrokesHudEditorClicked = Ui()->DoButton_FontIcon(&s_KeystrokesHudEditorButton, FontIcon::UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, KeystrokesCanOpenHudEditor ? 0 : -1, &KeystrokesHudEditorButton, BUTTONFLAG_LEFT);
	Ui()->DoToolTip(&s_KeystrokesHudEditorButton, &KeystrokesHudEditorButton, KeystrokesCanOpenHudEditor ? ScLocalize("Open in HUD editor") : ScLocalize("Join a game first"));
	Ui()->Tooltips()->SetFadeTime(&s_KeystrokesHudEditorButton, 0.0f);
	if(KeystrokesHudEditorClicked && KeystrokesCanOpenHudEditor)
	{
		SetActive(false);
		GameClient()->m_HudEditor.Activate();
	}
	DoSettingsBlockTitle(&KeystrokesTitleLabel, ScLocalize("Keystrokes"), HeadlineFontSize);
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	MainView.HSplitTop(LineSize, &Button, &MainView);
	static CButtonContainer s_KeystrokesStyleClassic;
	static CButtonContainer s_KeystrokesStyleMinecraft;
	CUIRect ClassicStyleButton, MinecraftStyleButton;
	Button.VSplitMid(&ClassicStyleButton, &MinecraftStyleButton, 2.0f);
	ClassicStyleButton.HMargin(2.0f, &ClassicStyleButton);
	MinecraftStyleButton.HMargin(2.0f, &MinecraftStyleButton);
	if(DoButton_Menu(&s_KeystrokesStyleClassic, ScLocalize("Classic"), g_Config.m_ScKeystrokesStyle == 0, &ClassicStyleButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
		g_Config.m_ScKeystrokesStyle = 0;
	if(DoButton_Menu(&s_KeystrokesStyleMinecraft, ScLocalize("Minecraft"), g_Config.m_ScKeystrokesStyle == 1, &MinecraftStyleButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
		g_Config.m_ScKeystrokesStyle = 1;
	MainView.HSplitTop(MarginSmall, nullptr, &MainView);

	MainView.HSplitTop(LineSize, &Content, &MainView);
	const CUIRect KeystrokesKeyboardEnableRow = Content;
	DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScKeystrokesKeyboard, ScLocalize("Enable keyboard"), &g_Config.m_ScKeystrokesKeyboard, &Content, LineSize);
	DoHighFpsIntakeTooltip(&g_Config.m_ScKeystrokesKeyboard, KeystrokesKeyboardEnableRow);
	if(g_Config.m_ScKeystrokesKeyboard && !HudLayout::IsEnabled(HudLayout::MODULE_KEYSTROKES_KEYBOARD))
		HudLayout::SetEnabled(HudLayout::MODULE_KEYSTROKES_KEYBOARD, true);

	if(!KeystrokesIsMinecraft && KeystrokesClassicPresetHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = KeystrokesClassicPresetHeight;
		Ui()->ClipEnable(&Visible);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);

		static CButtonContainer s_KeyboardPresetFull;
		static CButtonContainer s_KeyboardPresetMinimal;
		static CButtonContainer s_KeyboardPresetMicro;
		CUIRect FullButton, Rest, MinimalButton, MicroButton;
		const float KeyboardPresetSpacing = 2.0f;
		const float KeyboardPresetButtonWidth = (Button.w - KeyboardPresetSpacing * 2.0f) / 3.0f;
		Button.VSplitLeft(KeyboardPresetButtonWidth, &FullButton, &Rest);
		Rest.VSplitLeft(KeyboardPresetSpacing, nullptr, &Rest);
		Rest.VSplitLeft(KeyboardPresetButtonWidth, &MinimalButton, &Rest);
		Rest.VSplitLeft(KeyboardPresetSpacing, nullptr, &Rest);
		MicroButton = Rest;
		FullButton.HMargin(2.0f, &FullButton);
		MinimalButton.HMargin(2.0f, &MinimalButton);
		MicroButton.HMargin(2.0f, &MicroButton);
		if(DoButton_Menu(&s_KeyboardPresetFull, ScLocalize("Full"), g_Config.m_ScKeystrokesKeyboardPreset == 1, &FullButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
		{
			g_Config.m_ScKeystrokesKeyboardPreset = 1;
			HudLayout::ResetPosition(HudLayout::MODULE_KEYSTROKES_MOUSE);
		}
		if(DoButton_Menu(&s_KeyboardPresetMinimal, ScLocalize("Minimal"), g_Config.m_ScKeystrokesKeyboardPreset == 0, &MinimalButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_NONE))
		{
			g_Config.m_ScKeystrokesKeyboardPreset = 0;
			HudLayout::ResetPosition(HudLayout::MODULE_KEYSTROKES_MOUSE);
		}
		if(DoButton_Menu(&s_KeyboardPresetMicro, ScLocalize("Micro"), g_Config.m_ScKeystrokesKeyboardPreset == 2, &MicroButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
		{
			g_Config.m_ScKeystrokesKeyboardPreset = 2;
			HudLayout::ResetPosition(HudLayout::MODULE_KEYSTROKES_MOUSE);
		}

		Ui()->ClipDisable();
	}

	if(KeystrokesIsMinecraft && KeystrokesMinecraftExpandedHeight > 0.5f)
	{
		CUIRect Visible = MainView;
		Visible.h = KeystrokesMinecraftExpandedHeight;
		Ui()->ClipEnable(&Visible);

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		static CButtonContainer s_McLayoutFull;
		static CButtonContainer s_McLayoutOnlyAd;
		CUIRect McFullButton, McOnlyAdButton;
		Button.VSplitMid(&McFullButton, &McOnlyAdButton, 2.0f);
		McFullButton.HMargin(2.0f, &McFullButton);
		McOnlyAdButton.HMargin(2.0f, &McOnlyAdButton);
		if(DoButton_Menu(&s_McLayoutFull, ScLocalize("Full"), g_Config.m_ScKeystrokesMcLayout == 0, &McFullButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
			g_Config.m_ScKeystrokesMcLayout = 0;
		if(DoButton_Menu(&s_McLayoutOnlyAd, ScLocalize("Only A/D"), g_Config.m_ScKeystrokesMcLayout == 1, &McOnlyAdButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
			g_Config.m_ScKeystrokesMcLayout = 1;

		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Button, &MainView);
		Ui()->DoScrollbarOption(&g_Config.m_ScKeystrokesMcPressedOpacity, &g_Config.m_ScKeystrokesMcPressedOpacity, &Button, ScLocalize("Pressed opacity"), 0, 100, &CUi::ms_LinearScrollbarScale, 0u, "%");

		if(g_Config.m_ScKeystrokesMcLayout == 1)
		{
			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			MainView.HSplitTop(LineSize, &Content, &MainView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScKeystrokesMcShowLmb, ScLocalize("Enable LMB"), &g_Config.m_ScKeystrokesMcShowLmb, &Content, LineSize);

			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			MainView.HSplitTop(LineSize, &Content, &MainView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScKeystrokesMcShowRmb, ScLocalize("Enable RMB"), &g_Config.m_ScKeystrokesMcShowRmb, &Content, LineSize);

			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			MainView.HSplitTop(LineSize, &Content, &MainView);
			DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScKeystrokesMcShowSpace, ScLocalize("Enable Space"), &g_Config.m_ScKeystrokesMcShowSpace, &Content, LineSize);
		}

		Ui()->ClipDisable();
	}

	if(!KeystrokesIsMinecraft)
	{
		MainView.HSplitTop(MarginSmall, nullptr, &MainView);
		MainView.HSplitTop(LineSize, &Content, &MainView);
		const CUIRect KeystrokesMouseEnableRow = Content;
		DoButton_CheckBoxAutoVMarginAndSet(&g_Config.m_ScKeystrokesMouse, ScLocalize("Enable mouse"), &g_Config.m_ScKeystrokesMouse, &Content, LineSize);
		DoHighFpsIntakeTooltip(&g_Config.m_ScKeystrokesMouse, KeystrokesMouseEnableRow);
		if(g_Config.m_ScKeystrokesMouse && !HudLayout::IsEnabled(HudLayout::MODULE_KEYSTROKES_MOUSE))
			HudLayout::SetEnabled(HudLayout::MODULE_KEYSTROKES_MOUSE, true);

		if(KeystrokesMouseExpandedHeight > 0.5f)
		{
			CUIRect Visible = MainView;
			Visible.h = KeystrokesMouseExpandedHeight;
			Ui()->ClipEnable(&Visible);

			MainView.HSplitTop(MarginSmall, nullptr, &MainView);
			MainView.HSplitTop(LineSize, &Button, &MainView);

			static CButtonContainer s_MousePresetArrow;
			static CButtonContainer s_MousePresetDotDot;
			static CButtonContainer s_MousePresetNothing;
			CUIRect ArrowButton, Rest, DotDotButton, NothingButton;
			const float MousePresetSpacing = 2.0f;
			const float MousePresetButtonWidth = (Button.w - MousePresetSpacing * 2.0f) / 3.0f;
			Button.VSplitLeft(MousePresetButtonWidth, &ArrowButton, &Rest);
			Rest.VSplitLeft(MousePresetSpacing, nullptr, &Rest);
			Rest.VSplitLeft(MousePresetButtonWidth, &DotDotButton, &Rest);
			Rest.VSplitLeft(MousePresetSpacing, nullptr, &Rest);
			NothingButton = Rest;
			ArrowButton.HMargin(2.0f, &ArrowButton);
			DotDotButton.HMargin(2.0f, &DotDotButton);
			NothingButton.HMargin(2.0f, &NothingButton);
			if(DoButton_Menu(&s_MousePresetArrow, ScLocalize("Arrow"), g_Config.m_ScKeystrokesMousePreset == 1, &ArrowButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_L))
				g_Config.m_ScKeystrokesMousePreset = 1;
			if(DoButton_Menu(&s_MousePresetDotDot, ScLocalize("Dot Dot"), g_Config.m_ScKeystrokesMousePreset == 2, &DotDotButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_NONE))
				g_Config.m_ScKeystrokesMousePreset = 2;
			if(DoButton_Menu(&s_MousePresetNothing, ScLocalize("Nothing"), g_Config.m_ScKeystrokesMousePreset == 3, &NothingButton, BUTTONFLAG_LEFT, nullptr, IGraphics::CORNER_R))
				g_Config.m_ScKeystrokesMousePreset = 3;

			Ui()->ClipDisable();
		}
	}
}
