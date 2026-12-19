/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "scoreboard.h"

#include <base/dbg.h>
#include <base/time.h>

#include <engine/console.h>
#include <engine/demo.h>
#include <engine/font_icons.h>
#include <engine/graphics.h>
#include <engine/http.h>
#include <engine/input.h>
#include <engine/shared/config.h>
#include <engine/textrender.h>

#include <generated/client_data7.h>
#include <generated/protocol.h>

#include <game/client/animstate.h>
#include <game/client/components/countryflags.h>
#include <game/client/components/motd.h>
#include <game/client/components/sixclient/sixclient.h> // sixclient
#include <game/client/components/sixclient/social_card.h> // 667client
#include <game/client/components/statboard.h>
#include <game/client/gameclient.h>
#include <game/client/ui.h>
#include <game/localization.h>

#include <cmath>

static constexpr float POPUP_WIDTH = 280.0f; // 667client

// Horizontal spacing of the scoreboard contents, both to its edges and between columns
static constexpr float MARGIN = 10.0f;
static constexpr float ROUNDING = 7.5f;
static constexpr ColorRGBA BACKGROUND_COLOR(0.0f, 0.0f, 0.0f, 0.5f);

static constexpr ColorRGBA TEAM_RED_TITLE_COLOR(0.975f, 0.17f, 0.17f);
static constexpr ColorRGBA TEAM_BLUE_TITLE_COLOR(0.17f, 0.46f, 0.975f);

static constexpr const char *TIME_WIDTH_TEXT = "00:00:00";

CScoreboard::CScoreboard()
{
	CScoreboard::OnReset();
}

void CScoreboard::SetUiMousePos(vec2 Pos)
{
	const vec2 WindowSize = vec2(Graphics()->WindowWidth(), Graphics()->WindowHeight());
	const CUIRect *pScreen = Ui()->Screen();

	const vec2 UpdatedMousePos = Ui()->UpdatedMousePos();
	Pos = Pos / vec2(pScreen->w, pScreen->h) * WindowSize;
	Ui()->OnCursorMove(Pos.x - UpdatedMousePos.x, Pos.y - UpdatedMousePos.y);
}

void CScoreboard::LockMouse()
{
	Ui()->ClosePopupMenus();
	m_MouseUnlocked = false;
	SetUiMousePos(m_LastMousePos.value());
	m_LastMousePos = Ui()->MousePos();
}

void CScoreboard::ConKeyScoreboard(IConsole::IResult *pResult, void *pUserData)
{
	CScoreboard *pSelf = static_cast<CScoreboard *>(pUserData);

	pSelf->GameClient()->m_Spectator.OnRelease();
	pSelf->GameClient()->m_Emoticon.OnRelease();

	pSelf->m_Active = pResult->GetInteger(0) != 0;

	if(!pSelf->IsActive() && pSelf->m_MouseUnlocked)
	{
		pSelf->LockMouse();
	}
}

void CScoreboard::ConToggleScoreboardCursor(IConsole::IResult *pResult, void *pUserData)
{
	CScoreboard *pSelf = static_cast<CScoreboard *>(pUserData);

	if(!pSelf->IsActive() ||
		pSelf->GameClient()->m_Menus.IsActive() ||
		pSelf->GameClient()->m_Chat.IsActive() ||
		pSelf->Client()->State() == IClient::STATE_DEMOPLAYBACK)
	{
		return;
	}

	pSelf->m_MouseUnlocked = !pSelf->m_MouseUnlocked;

	if(!pSelf->m_MouseUnlocked)
	{
		pSelf->Ui()->ClosePopupMenus();
	}

	vec2 OldMousePos = pSelf->Ui()->MousePos();

	if(pSelf->m_LastMousePos == std::nullopt)
	{
		pSelf->SetUiMousePos(pSelf->Ui()->Screen()->Center());
	}
	else
	{
		pSelf->SetUiMousePos(pSelf->m_LastMousePos.value());
	}

	// save pos, so moving the mouse in esc menu doesn't change the position
	pSelf->m_LastMousePos = OldMousePos;
}

void CScoreboard::OnConsoleInit()
{
	Console()->Register("+scoreboard", "", CFGFLAG_CLIENT, ConKeyScoreboard, this, "Show scoreboard");
	Console()->Register("toggle_scoreboard_cursor", "", CFGFLAG_CLIENT, ConToggleScoreboardCursor, this, "Toggle scoreboard cursor");
}

void CScoreboard::OnInit()
{
	m_DeadTeeTexture = Graphics()->LoadTexture("deadtee.png", IStorage::TYPE_ALL);
}

void CScoreboard::OnReset()
{
	m_Active = false;
	m_MouseUnlocked = false;
	m_LastMousePos = std::nullopt;
}

void CScoreboard::ResetTexts()
{
	for(CPlayerElement &Player : m_aPlayers)
	{
		Player.m_Score.Reset(TextRender());
		Player.m_ScoreMillis.Reset(TextRender());
		Player.m_Name.Reset(TextRender());
		Player.m_MuteMark.Reset(TextRender());
		Player.m_FriendMark.Reset(TextRender());
		Player.m_ReadyMark.Reset(TextRender());
		Player.m_Clan.Reset(TextRender());
		Player.m_Ping.Reset(TextRender());
	}
	m_TitleScore.Reset(TextRender());
	m_TitleScoreMillis.Reset(TextRender());
	m_HeadlineScore.Reset(TextRender());
	m_HeadlineName.Reset(TextRender());
	m_HeadlineClan.Reset(TextRender());
	m_HeadlinePing.Reset(TextRender());
}

void CScoreboard::OnShutdown()
{
	ResetTexts();
}

void CScoreboard::OnWindowResize()
{
	ResetTexts();
}

void CScoreboard::OnRelease()
{
	m_Active = false;

	if(m_MouseUnlocked)
	{
		LockMouse();
	}
}

bool CScoreboard::OnCursorMove(float x, float y, IInput::ECursorType CursorType)
{
	if(!IsActive() || !m_MouseUnlocked)
		return false;

	Ui()->ConvertMouseMove(&x, &y, CursorType);
	Ui()->OnCursorMove(x, y);

	return true;
}

bool CScoreboard::OnInput(const IInput::CEvent &Event)
{
	if(m_MouseUnlocked && Event.m_Key == KEY_ESCAPE && (Event.m_Flags & IInput::FLAG_PRESS))
	{
		LockMouse();
		return true;
	}

	return IsActive() && m_MouseUnlocked;
}

void CScoreboard::RenderTitle(CUIRect TitleLabel, int Team, const char *pTitle, float TitleFontSize)
{
	const bool IsMapTitle = !GameClient()->IsTeamPlay();
	if(IsMapTitle && m_MouseUnlocked && GameClient()->m_aMapDescription[0] != '\0')
	{
		const int ButtonResult = Ui()->DoButtonLogic(&m_MapTitleButtonId, 0, &TitleLabel, BUTTONFLAG_LEFT | BUTTONFLAG_RIGHT);
		if(ButtonResult != 0)
		{
			m_MapTitlePopupContext.m_pScoreboard = this;

			m_MapTitlePopupContext.m_FontSize = 12.0f;
			const float MaxWidth = 300.0f;
			const float Margin = 5.0f;
			const char *pDescription = GameClient()->m_aMapDescription;
			const float TextWidth = std::min(std::ceil(TextRender()->TextWidth(m_MapTitlePopupContext.m_FontSize, pDescription) + 0.5f), MaxWidth);
			float TextHeight = 0.0f;
			STextSizeProperties TextSizeProps{};
			TextSizeProps.m_pHeight = &TextHeight;
			TextRender()->TextWidth(m_MapTitlePopupContext.m_FontSize, pDescription, -1, TextWidth, 0, TextSizeProps);

			Ui()->DoPopupMenu(&m_MapTitlePopupContext, Ui()->MouseX(), Ui()->MouseY(), TextWidth + Margin * 2, TextHeight + Margin * 2, &m_MapTitlePopupContext, CMapTitlePopupContext::Render);
		}
		if(Ui()->HotItem() == &m_MapTitleButtonId)
		{
			TitleLabel.Draw(ColorRGBA(0.7f, 0.7f, 0.7f, 0.3f), IGraphics::CORNER_ALL, 5.0f);
		}
	}

	SLabelProperties Props;
	Props.m_MaxWidth = TitleLabel.w;
	Props.m_EllipsisAtEnd = true;
	Ui()->DoLabel(&TitleLabel, pTitle, TitleFontSize, Team == TEAM_RED ? TEXTALIGN_ML : TEXTALIGN_MR, Props);
}

void CScoreboard::RenderTitleScore(CUIRect ScoreLabel, int Team, float TitleFontSize)
{
	// map best
	char aScore[128] = "";
	const CNetObj_GameInfo *pGameInfoObj = GameClient()->m_Snap.m_pGameInfoObj;
	const bool TimeScore = GameClient()->m_GameInfo.m_TimeScore;
	const bool Race7 = Client()->IsSixup() && pGameInfoObj && pGameInfoObj->m_GameFlags & protocol7::GAMEFLAG_RACE;
	if(GameClient()->m_ReceivedDDNetPlayerFinishTimes || TimeScore || Race7)
	{
		if(GameClient()->m_MapBestTimeSeconds != FinishTime::UNSET)
		{
			Ui()->RenderTime(ScoreLabel,
				TitleFontSize,
				GameClient()->m_MapBestTimeSeconds,
				GameClient()->m_MapBestTimeSeconds == FinishTime::NOT_FINISHED_MILLIS,
				GameClient()->m_MapBestTimeMillis,
				GameClient()->m_ReceivedDDNetPlayerFinishTimesMillis,
				m_TitleScore, m_TitleScoreMillis, TextRender()->DefaultTextColor());
			return;
		}
	}
	else if(GameClient()->IsTeamPlay()) // normal score
	{
		const CNetObj_GameData *pGameDataObj = GameClient()->m_Snap.m_pGameDataObj;
		if(pGameDataObj)
		{
			str_format(aScore, sizeof(aScore), "%d", Team == TEAM_RED ? pGameDataObj->m_TeamscoreRed : pGameDataObj->m_TeamscoreBlue);
		}
	}
	else
	{
		if(GameClient()->m_Snap.m_SpecInfo.m_Active &&
			GameClient()->m_Snap.m_SpecInfo.m_SpectatorId != SPEC_FREEVIEW &&
			GameClient()->m_Snap.m_apPlayerInfos[GameClient()->m_Snap.m_SpecInfo.m_SpectatorId])
		{
			str_format(aScore, sizeof(aScore), "%d", GameClient()->m_Snap.m_apPlayerInfos[GameClient()->m_Snap.m_SpecInfo.m_SpectatorId]->m_Score);
		}
		else if(GameClient()->m_Snap.m_pLocalInfo)
		{
			str_format(aScore, sizeof(aScore), "%d", GameClient()->m_Snap.m_pLocalInfo->m_Score);
		}
	}

	const float ScoreTextWidth = aScore[0] != '\0' ? TextRender()->TextWidth(TitleFontSize, aScore, -1, -1.0f, 0) : 0.0f;
	if(ScoreTextWidth != 0.0f)
	{
		Ui()->DoLabel(&ScoreLabel, aScore, TitleFontSize, Team == TEAM_RED ? TEXTALIGN_MR : TEXTALIGN_ML);
	}
}

void CScoreboard::RenderTitleBar(CUIRect TitleBar, int Team, const char *pTitle)
{
	dbg_assert(Team == TEAM_RED || Team == TEAM_BLUE, "Team invalid");

	const float TitleFontSize = 20.0f;
	const float ScoreTextWidth = TextRender()->TextWidth(TitleFontSize, TIME_WIDTH_TEXT);
	const float TitleTextWidth = TextRender()->TextWidth(TitleFontSize, pTitle);

	TitleBar.VMargin(MARGIN, &TitleBar);
	CUIRect TitleLabel, ScoreLabel;
	if(Team == TEAM_RED)
	{
		TitleBar.VSplitRight(ScoreTextWidth, &TitleLabel, &ScoreLabel);
		TitleLabel.VSplitRight(5.0f, &TitleLabel, nullptr);
		TitleLabel.VSplitLeft(std::min(TitleTextWidth + 2.0f, TitleLabel.w), &TitleLabel, nullptr);
	}
	else
	{
		TitleBar.VSplitLeft(ScoreTextWidth, &ScoreLabel, &TitleLabel);
		TitleLabel.VSplitLeft(5.0f, nullptr, &TitleLabel);
		TitleLabel.VSplitRight(std::min(TitleTextWidth + 2.0f, TitleLabel.w), nullptr, &TitleLabel);
	}

	RenderTitle(TitleLabel, Team, pTitle, TitleFontSize);
	RenderTitleScore(ScoreLabel, Team, TitleFontSize);
}

void CScoreboard::RenderGoals(CUIRect Goals)
{
	Goals.Draw(BACKGROUND_COLOR, IGraphics::CORNER_ALL, ROUNDING);
	Goals.VMargin(5.0f, &Goals);

	const float FontSize = 10.0f;
	const CNetObj_GameInfo *pGameInfoObj = GameClient()->m_Snap.m_pGameInfoObj;
	char aBuf[64];

	if(pGameInfoObj->m_ScoreLimit)
	{
		str_format(aBuf, sizeof(aBuf), "%s: %d", Localize("Score limit"), pGameInfoObj->m_ScoreLimit);
		Ui()->DoLabel(&Goals, aBuf, FontSize, TEXTALIGN_ML);
	}

	if(pGameInfoObj->m_TimeLimit)
	{
		str_format(aBuf, sizeof(aBuf), Localize("Time limit: %d min"), pGameInfoObj->m_TimeLimit);
		Ui()->DoLabel(&Goals, aBuf, FontSize, TEXTALIGN_MC);
	}

	if(pGameInfoObj->m_RoundNum && pGameInfoObj->m_RoundCurrent)
	{
		str_format(aBuf, sizeof(aBuf), Localize("Round %d/%d"), pGameInfoObj->m_RoundCurrent, pGameInfoObj->m_RoundNum);
		Ui()->DoLabel(&Goals, aBuf, FontSize, TEXTALIGN_MR);
	}
}

void CScoreboard::RenderSpectators(CUIRect Spectators)
{
	Spectators.Draw(BACKGROUND_COLOR, IGraphics::CORNER_ALL, ROUNDING);
	constexpr float SpectatorCut = 5.0f;
	Spectators.Margin(SpectatorCut, &Spectators);

	CTextCursor Cursor;
	Cursor.SetPosition(Spectators.TopLeft());
	Cursor.m_FontSize = 11.0f;
	Cursor.m_LineWidth = Spectators.w;
	Cursor.m_MaxLines = round_truncate(Spectators.h / Cursor.m_FontSize);

	int RemainingSpectators = 0;
	for(const CNetObj_PlayerInfo *pInfo : GameClient()->m_Snap.m_apInfoByName)
	{
		if(!pInfo || pInfo->m_Team != TEAM_SPECTATORS)
			continue;
		++RemainingSpectators;
	}

	TextRender()->TextEx(&Cursor, Localize("Spectators"));

	if(RemainingSpectators > 0)
	{
		TextRender()->TextEx(&Cursor, ": ");
	}

	bool CommaNeeded = false;
	for(const CNetObj_PlayerInfo *pInfo : GameClient()->m_Snap.m_apInfoByName)
	{
		if(!pInfo || pInfo->m_Team != TEAM_SPECTATORS)
			continue;

		if(CommaNeeded)
		{
			TextRender()->TextEx(&Cursor, ", ");
		}

		if(Cursor.m_LineCount == Cursor.m_MaxLines && RemainingSpectators >= 2)
		{
			// This is less expensive than checking with a separate invisible
			// text cursor though we waste some space at the end of the line.
			char aRemaining[64];
			str_format(aRemaining, sizeof(aRemaining), Localize("%d others…", "Spectators"), RemainingSpectators);
			TextRender()->TextEx(&Cursor, aRemaining);
			break;
		}

		CUIRect SpectatorRect, SpectatorRectLineBreak;
		const float Margin = 1.0f;
		SpectatorRect.x = Cursor.m_X - Margin;
		SpectatorRect.y = Cursor.m_Y;

		// id, clan and name of the spectator, advanced through the given cursor
		const CGameClient::CClientData &ClientData = GameClient()->m_aClients[pInfo->m_ClientId];
		auto RenderEntryText = [&](CTextCursor *pCursor) {
			if(g_Config.m_ClShowIds)
			{
				char aClientId[16];
				GameClient()->FormatClientId(pInfo->m_ClientId, aClientId, EClientIdFormat::NO_INDENT);
				TextRender()->TextEx(pCursor, aClientId);
			}

			{
				const char *pClanName = ClientData.m_aClan;
				if(pClanName[0] != '\0')
				{
					if(GameClient()->m_aLocalIds[g_Config.m_ClDummy] >= 0 && str_comp(pClanName, GameClient()->m_aClients[GameClient()->m_aLocalIds[g_Config.m_ClDummy]].m_aClan) == 0)
					{
						TextRender()->TextColor(color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClSameClanColor)));
					}
					else
					{
						TextRender()->TextColor(ColorRGBA(0.7f, 0.7f, 0.7f));
					}

					TextRender()->TextEx(pCursor, pClanName);
					TextRender()->TextEx(pCursor, " ");

					TextRender()->TextColor(TextRender()->DefaultTextColor());
				}
			}

			if(ClientData.m_AuthLevel)
			{
				TextRender()->TextColor(color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClAuthedPlayerColor)));
			}

			TextRender()->TextEx(pCursor, ClientData.m_aName);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		};

		if(m_MouseUnlocked)
		{
			// measure the entry's extent without rendering, so the highlight can be drawn behind the text
			CTextCursor MeasureCursor = Cursor;
			MeasureCursor.m_Flags &= ~TEXTFLAG_RENDER;
			RenderEntryText(&MeasureCursor);

			bool LineBreakDetected = false;
			SpectatorRect.h = Cursor.m_FontSize;

			// detect line breaks
			if(MeasureCursor.m_Y != SpectatorRect.y)
			{
				LineBreakDetected = true;
				SpectatorRectLineBreak.x = Spectators.x - SpectatorCut;
				SpectatorRectLineBreak.y = MeasureCursor.m_Y;
				SpectatorRectLineBreak.h = Cursor.m_FontSize;
				SpectatorRectLineBreak.w = MeasureCursor.m_X - Spectators.x + SpectatorCut + 2 * Margin;

				SpectatorRect.w = Spectators.x + Spectators.w + SpectatorCut - SpectatorRect.x;
			}
			else
			{
				SpectatorRect.w = MeasureCursor.m_X - SpectatorRect.x + 2 * Margin;
			}

			int ButtonResult = Ui()->DoButtonLogic(&m_aPlayers[pInfo->m_ClientId].m_PlayerButtonId, 0, &SpectatorRect, BUTTONFLAG_LEFT | BUTTONFLAG_RIGHT);

			if(LineBreakDetected && ButtonResult == 0)
			{
				ButtonResult = Ui()->DoButtonLogic(&m_aPlayers[pInfo->m_ClientId].m_SpectatorSecondLineButtonId, 0, &SpectatorRectLineBreak, BUTTONFLAG_LEFT | BUTTONFLAG_RIGHT);
			}
			if(ButtonResult != 0)
			{
				m_ScoreboardPopupContext.m_pScoreboard = this;
				m_ScoreboardPopupContext.m_ClientId = pInfo->m_ClientId;
				m_ScoreboardPopupContext.m_IsLocal = GameClient()->m_aLocalIds[0] == pInfo->m_ClientId ||
								     (Client()->DummyConnected() && GameClient()->m_aLocalIds[1] == pInfo->m_ClientId);
				m_ScoreboardPopupContext.m_IsSpectating = true;

				m_ScoreboardPopupContext.m_LastHeight = CScoreboardPopupContext::Height(GameClient(), m_ScoreboardPopupContext.m_IsLocal, true, m_ScoreboardPopupContext.m_ClientId);
				Ui()->DoPopupMenu(&m_ScoreboardPopupContext, Ui()->MouseX(), Ui()->MouseY(), POPUP_WIDTH,
					m_ScoreboardPopupContext.m_LastHeight, &m_ScoreboardPopupContext, CScoreboardPopupContext::Render);
			}

			if(Ui()->HotItem() == &m_aPlayers[pInfo->m_ClientId].m_PlayerButtonId ||
				Ui()->HotItem() == &m_aPlayers[pInfo->m_ClientId].m_SpectatorSecondLineButtonId ||
				(Ui()->IsPopupOpen(&m_ScoreboardPopupContext) && m_ScoreboardPopupContext.m_ClientId == pInfo->m_ClientId))
			{
				// draw the highlight behind the text
				if(!LineBreakDetected)
				{
					SpectatorRect.Draw(TextRender()->DefaultTextSelectionColor(), IGraphics::CORNER_ALL, 2.5f);
				}
				else
				{
					SpectatorRect.Draw(TextRender()->DefaultTextSelectionColor(), IGraphics::CORNER_L, 2.5f);
					SpectatorRectLineBreak.Draw(TextRender()->DefaultTextSelectionColor(), IGraphics::CORNER_R, 2.5f);
				}
			}
		}

		// render the entry's text on top of the highlight
		RenderEntryText(&Cursor);

		CommaNeeded = true;
		--RemainingSpectators;
	}
}

void CScoreboard::RenderScoreboard(CUIRect Scoreboard, int Team, int CountStart, int CountEnd, CScoreboardRenderState &State, int NumPlayersForSize)
{
	dbg_assert(Team == TEAM_RED || Team == TEAM_BLUE, "Team invalid");

	const CNetObj_GameInfo *pGameInfoObj = GameClient()->m_Snap.m_pGameInfoObj;
	const CNetObj_GameData *pGameDataObj = GameClient()->m_Snap.m_pGameDataObj;
	const bool TimeScore = GameClient()->m_GameInfo.m_TimeScore;
	const bool MillisecondScore = GameClient()->m_ReceivedDDNetPlayerFinishTimes;
	const bool TrueMilliseconds = GameClient()->m_ReceivedDDNetPlayerFinishTimesMillis;
	const int NumPlayers = NumPlayersForSize >= 0 ? NumPlayersForSize : (CountEnd - CountStart);
	const bool LowScoreboardWidth = Scoreboard.w < 350.0f;

	bool Race7 = Client()->IsSixup() && pGameInfoObj && pGameInfoObj->m_GameFlags & protocol7::GAMEFLAG_RACE;

	const bool UseTime = Race7 || TimeScore || MillisecondScore;

	// calculate measurements
	float LineHeight;
	float TeeSizeMod;
	float Spacing;
	float RoundRadius;
	float FontSize;
	if(NumPlayers <= 8)
	{
		LineHeight = 30.0f;
		TeeSizeMod = 0.5f;
		Spacing = 8.0f;
		RoundRadius = 5.0f;
		FontSize = 12.0f;
	}
	else if(NumPlayers <= 12)
	{
		LineHeight = 25.0f;
		TeeSizeMod = 0.45f;
		Spacing = 2.5f;
		RoundRadius = 5.0f;
		FontSize = 12.0f;
	}
	else if(NumPlayers <= 16)
	{
		LineHeight = 20.0f;
		TeeSizeMod = 0.4f;
		Spacing = 0.0f;
		RoundRadius = 2.5f;
		FontSize = 12.0f;
	}
	else if(NumPlayers <= 24)
	{
		LineHeight = 13.5f;
		TeeSizeMod = 0.3f;
		Spacing = 0.0f;
		RoundRadius = 2.5f;
		FontSize = 10.0f;
	}
	else if(NumPlayers <= 32)
	{
		LineHeight = 10.0f;
		TeeSizeMod = 0.2f;
		Spacing = 0.0f;
		RoundRadius = 2.5f;
		FontSize = 8.0f;
	}
	else if(LowScoreboardWidth && NumPlayers <= 48)
	{
		LineHeight = 7.5f;
		TeeSizeMod = 0.125f;
		Spacing = 0.0f;
		RoundRadius = 1.0f;
		FontSize = 7.0f;
	}
	else
	{
		LineHeight = 5.0f;
		TeeSizeMod = 0.1f;
		Spacing = 0.0f;
		RoundRadius = 1.0f;
		FontSize = 5.0f;
	}

	const float ScoreOffset = Scoreboard.x + MARGIN;
	const float ScoreLength = TextRender()->TextWidth(FontSize, UseTime ? TIME_WIDTH_TEXT : "99999");
	// 667client
	const float BadgeHeight = g_Config.m_ScClientIndicator ? std::min(FontSize * 1.8f, LineHeight - Spacing * 0.5f) : 0.0f;
	const float BadgeSlot = BadgeHeight > 0.0f ? GameClient()->m_ClientIndicator.IconWidth(BadgeHeight) + MARGIN * 0.5f : 0.0f;
	const float TeeOffset = ScoreOffset + ScoreLength + MARGIN + BadgeSlot;
	const float TeeLength = 60.0f * TeeSizeMod;
	const float NameOffset = TeeOffset + TeeLength;
	const float CountryFlagSize = TeeSizeMod * 5.0f;
	const float CountryLength = (LineHeight - Spacing - CountryFlagSize) * 2.0f;
	constexpr float PingLength = 27.5f;
	const float PingOffset = Scoreboard.x + Scoreboard.w - PingLength - MARGIN;
	const float CountryOffset = PingOffset - CountryLength;

	float NameLength = (LowScoreboardWidth ? 90.0f : 150.0f) - TeeLength;
	const float MinMiddleGap = 5.0f; // 2.5 before and after clan
	const float AvailableMiddle = CountryOffset - NameOffset;
	if(NameLength + MinMiddleGap > AvailableMiddle)
	{
		const float Shrinkable = AvailableMiddle - MinMiddleGap;
		NameLength = std::max(0.0f, Shrinkable * 0.7f);
	}

	const float ClanOffset = NameOffset + NameLength + 2.5f;
	const float ClanLength = std::max(0.0f, CountryOffset - ClanOffset - 2.5f);

	// render headlines
	constexpr float HeadlineFontsize = 11.0f;
	CUIRect Headline;
	Scoreboard.HSplitTop(HeadlineFontsize * 2.0f, &Headline, &Scoreboard);
	const float HeadlineY = Headline.y + Headline.h / 2.0f - HeadlineFontsize / 2.0f;
	const ColorRGBA HeadlineColor = TextRender()->DefaultTextColor();
	m_HeadlineScore.Update(TextRender(), UseTime ? Localize("Time") : Localize("Score"), HeadlineFontsize);
	m_HeadlineName.Update(TextRender(), Localize("Name"), HeadlineFontsize);
	m_HeadlineClan.Update(TextRender(), Localize("Clan"), HeadlineFontsize);
	m_HeadlinePing.Update(TextRender(), Localize("Ping"), HeadlineFontsize);
	m_HeadlineScore.Render(TextRender(), vec2(ScoreOffset + ScoreLength - m_HeadlineScore.Width(), HeadlineY), HeadlineColor);
	m_HeadlineName.Render(TextRender(), vec2(NameOffset, HeadlineY), HeadlineColor);
	m_HeadlineClan.Render(TextRender(), vec2(ClanOffset + (ClanLength - m_HeadlineClan.Width()) / 2.0f, HeadlineY), HeadlineColor);
	m_HeadlinePing.Render(TextRender(), vec2(PingOffset + PingLength - m_HeadlinePing.Width(), HeadlineY), HeadlineColor);

	// render player entries
	int CountRendered = 0;
	int PrevDDTeam = -1;
	int &CurrentDDTeamSize = State.m_CurrentDDTeamSize;

	char aBuf[64];
	int MaxTeamSize = GameClient()->MaxTeamSize();

	for(int RenderDead = 0; RenderDead < 2; RenderDead++)
	{
		for(int i = 0; i < MAX_CLIENTS; i++)
		{
			// make sure that we render the correct team
			const CNetObj_PlayerInfo *pInfo = GameClient()->m_Snap.m_apInfoByDDTeamScore[i];
			if(!pInfo || pInfo->m_Team != Team)
				continue;
			bool IsDead = Client()->m_TranslationContext.m_aClients[pInfo->m_ClientId].m_PlayerFlags7 & protocol7::PLAYERFLAG_DEAD;
			if(!RenderDead && IsDead)
				continue;
			if(RenderDead && !IsDead)
				continue;
			if(CountRendered++ < CountStart)
				continue;

			int DDTeam = GameClient()->m_Teams.Team(pInfo->m_ClientId);
			int NextDDTeam = 0;

			ColorRGBA TextColor = TextRender()->DefaultTextColor();
			TextColor.a = RenderDead ? 0.5f : 1.0f;
			TextRender()->TextColor(TextColor);

			for(int j = i + 1; j < MAX_CLIENTS; j++)
			{
				const CNetObj_PlayerInfo *pInfoNext = GameClient()->m_Snap.m_apInfoByDDTeamScore[j];
				if(!pInfoNext || pInfoNext->m_Team != Team)
					continue;

				NextDDTeam = GameClient()->m_Teams.Team(pInfoNext->m_ClientId);
				break;
			}

			if(PrevDDTeam == -1)
			{
				for(int j = i - 1; j >= 0; j--)
				{
					const CNetObj_PlayerInfo *pInfoPrev = GameClient()->m_Snap.m_apInfoByDDTeamScore[j];
					if(!pInfoPrev || pInfoPrev->m_Team != Team)
						continue;

					PrevDDTeam = GameClient()->m_Teams.Team(pInfoPrev->m_ClientId);
					break;
				}
			}

			CUIRect RowAndSpacing, Row;
			Scoreboard.HSplitTop(LineHeight + Spacing, &RowAndSpacing, &Scoreboard);
			RowAndSpacing.HSplitTop(LineHeight, &Row, nullptr);
			const float TextY = Row.y + (Row.h - FontSize) / 2.0f;

			// team background
			if(DDTeam != TEAM_FLOCK)
			{
				const ColorRGBA Color = GameClient()->GetDDTeamColor(DDTeam).WithAlpha(0.5f);
				int TeamRectCorners = 0;
				if(PrevDDTeam != DDTeam)
				{
					TeamRectCorners |= IGraphics::CORNER_T;
					State.m_TeamStartX = Row.x;
					State.m_TeamStartY = Row.y;
				}
				if(NextDDTeam != DDTeam)
					TeamRectCorners |= IGraphics::CORNER_B;
				RowAndSpacing.Draw(Color, TeamRectCorners, RoundRadius);

				CurrentDDTeamSize++;

				if(NextDDTeam != DDTeam)
				{
					const float TeamFontSize = FontSize / 1.5f;

					if(NumPlayers > 8)
					{
						if(DDTeam == GameClient()->m_Teams.TeamSuper())
							str_copy(aBuf, Localize("Super"));
						else if(CurrentDDTeamSize <= 1)
							str_format(aBuf, sizeof(aBuf), "%d", DDTeam);
						else
							str_format(aBuf, sizeof(aBuf), Localize("%d\n(%d/%d)", "Team and size"), DDTeam, CurrentDDTeamSize, MaxTeamSize);
						TextRender()->Text(State.m_TeamStartX, std::max(State.m_TeamStartY + Row.h / 2.0f - TeamFontSize, State.m_TeamStartY + 1.5f /* padding top */), TeamFontSize, aBuf);
					}
					else
					{
						if(DDTeam == GameClient()->m_Teams.TeamSuper())
							str_copy(aBuf, Localize("Super"));
						else if(CurrentDDTeamSize > 1)
							str_format(aBuf, sizeof(aBuf), Localize("Team %d (%d/%d)"), DDTeam, CurrentDDTeamSize, MaxTeamSize);
						else
							str_format(aBuf, sizeof(aBuf), Localize("Team %d"), DDTeam);
						TextRender()->Text(Row.x + Row.w / 2.0f - TextRender()->TextWidth(TeamFontSize, aBuf) / 2.0f + 5.0f, Row.y + Row.h, TeamFontSize, aBuf);
					}

					CurrentDDTeamSize = 0;
				}
			}
			PrevDDTeam = DDTeam;

			// background so it's easy to find the local player or the followed one in spectator mode
			if((!GameClient()->m_Snap.m_SpecInfo.m_Active && pInfo->m_Local) ||
				(GameClient()->m_Snap.m_SpecInfo.m_SpectatorId == SPEC_FREEVIEW && pInfo->m_Local) ||
				(GameClient()->m_Snap.m_SpecInfo.m_Active && pInfo->m_ClientId == GameClient()->m_Snap.m_SpecInfo.m_SpectatorId))
			{
				Row.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.25f), IGraphics::CORNER_ALL, RoundRadius);
			}

			const CGameClient::CClientData &ClientData = GameClient()->m_aClients[pInfo->m_ClientId];
			CPlayerElement &Player = m_aPlayers[pInfo->m_ClientId];

			if(m_MouseUnlocked)
			{
				const int ButtonResult = Ui()->DoButtonLogic(&Player.m_PlayerButtonId, 0, &Row, BUTTONFLAG_LEFT | BUTTONFLAG_RIGHT);
				if(ButtonResult != 0)
				{
					m_ScoreboardPopupContext.m_pScoreboard = this;
					m_ScoreboardPopupContext.m_ClientId = pInfo->m_ClientId;
					m_ScoreboardPopupContext.m_IsLocal = GameClient()->m_aLocalIds[0] == pInfo->m_ClientId ||
									     (Client()->DummyConnected() && GameClient()->m_aLocalIds[1] == pInfo->m_ClientId);
					m_ScoreboardPopupContext.m_IsSpectating = false;

					m_ScoreboardPopupContext.m_LastHeight = CScoreboardPopupContext::Height(GameClient(), m_ScoreboardPopupContext.m_IsLocal, false, m_ScoreboardPopupContext.m_ClientId);
					Ui()->DoPopupMenu(&m_ScoreboardPopupContext, Ui()->MouseX(), Ui()->MouseY(), POPUP_WIDTH,
						m_ScoreboardPopupContext.m_LastHeight, &m_ScoreboardPopupContext, CScoreboardPopupContext::Render);
				}

				if(Ui()->HotItem() == &Player.m_PlayerButtonId ||
					Ui()->HotItem() == &Player.m_TimeTooltipId ||
					(Ui()->IsPopupOpen(&m_ScoreboardPopupContext) && m_ScoreboardPopupContext.m_ClientId == pInfo->m_ClientId))
				{
					Row.Draw(ColorRGBA(0.7f, 0.7f, 0.7f, 0.7f), IGraphics::CORNER_ALL, RoundRadius);
				}
			}

			// score
			CUIRect ScorePosition;
			ScorePosition.x = ScoreOffset;
			ScorePosition.w = ScoreLength;
			ScorePosition.y = Row.y;
			ScorePosition.h = Row.h;

			auto DoMillisecondTooltip = [&](const CUIRect *pRect, int64_t TimeInMillis, float WidthHint) {
				if(m_MouseUnlocked && pRect->Inside(Ui()->MousePos()))
				{
					Ui()->SetHotItem(&Player.m_TimeTooltipId);
					str_time(TimeInMillis / 10, ETimeFormat::HOURS_CENTISECS, Player.m_aTimeTooltip, sizeof(Player.m_aTimeTooltip));
					Ui()->DoToolTip({&Player.m_TimeTooltipId,
						*pRect,
						Player.m_aTimeTooltip,
						WidthHint * 1.5f,
						FontSize,
						true});
				}
			};
			constexpr int SecondsPerHour = 60 * 60;

			if(Race7)
			{
				Ui()->RenderTime(ScorePosition, FontSize, pInfo->m_Score / 1000, pInfo->m_Score == protocol7::FinishTime::NOT_FINISHED, pInfo->m_Score % 1000, true,
					Player.m_Score, Player.m_ScoreMillis, TextColor);
				if(pInfo->m_Score / 1000 >= SecondsPerHour)
				{
					DoMillisecondTooltip(&ScorePosition, time_milliseconds_from_seconds(pInfo->m_Score / 1000.0f), Player.m_Score.Width());
				}
			}
			else if(MillisecondScore)
			{
				Ui()->RenderTime(ScorePosition, FontSize, ClientData.m_FinishTimeSeconds, ClientData.m_FinishTimeSeconds == FinishTime::NOT_FINISHED_MILLIS, ClientData.m_FinishTimeMillis, TrueMilliseconds,
					Player.m_Score, Player.m_ScoreMillis, TextColor);
				if(ClientData.m_FinishTimeSeconds >= SecondsPerHour)
				{
					DoMillisecondTooltip(&ScorePosition, static_cast<int64_t>(ClientData.m_FinishTimeSeconds) * 1000 + ClientData.m_FinishTimeMillis, Player.m_Score.Width());
				}
			}
			else if(TimeScore)
			{
				Ui()->RenderTime(ScorePosition, FontSize, pInfo->m_Score, pInfo->m_Score == FinishTime::NOT_FINISHED_TIMESCORE, -1, false,
					Player.m_Score, Player.m_ScoreMillis, TextColor);
			}
			else
			{
				str_format(aBuf, sizeof(aBuf), "%d", std::clamp(pInfo->m_Score, -999, 99999));
				Player.m_Score.Update(TextRender(), aBuf, FontSize);
				Player.m_Score.Render(TextRender(), vec2(ScoreOffset + ScoreLength - Player.m_Score.Width(), TextY), TextColor);
			}

			// 667client
			if(BadgeHeight > 0.0f && GameClient()->m_ClientIndicator.IsUserInGame(pInfo->m_ClientId))
			{
				const bool Rise = GameClient()->m_ClientIndicator.IsRiseInGame(pInfo->m_ClientId);
				const float BadgeWidth = GameClient()->m_ClientIndicator.IconWidth(BadgeHeight, Rise);
				const float GapStart = ScoreOffset + ScoreLength;
				GameClient()->m_ClientIndicator.RenderIcon(GapStart + (TeeOffset - GapStart - BadgeWidth) / 2.0f, Row.y + (Row.h - BadgeHeight) / 2.0f, BadgeHeight, TextColor.a, Rise);
			}
			// 667client

			// CTF flag
			if(pGameInfoObj && (pGameInfoObj->m_GameFlags & GAMEFLAG_FLAGS) &&
				pGameDataObj && (pGameDataObj->m_FlagCarrierRed == pInfo->m_ClientId || pGameDataObj->m_FlagCarrierBlue == pInfo->m_ClientId))
			{
				Graphics()->TextureSet(pGameDataObj->m_FlagCarrierBlue == pInfo->m_ClientId ? GameClient()->m_GameSkin.m_SpriteFlagBlue : GameClient()->m_GameSkin.m_SpriteFlagRed);
				Graphics()->QuadsBegin();
				Graphics()->QuadsSetSubset(1.0f, 0.0f, 0.0f, 1.0f);
				IGraphics::CQuadItem QuadItem(TeeOffset, Row.y - 2.5f - Spacing / 2.0f, Row.h / 2.0f, Row.h);
				Graphics()->QuadsDrawTL(&QuadItem, 1);
				Graphics()->QuadsEnd();
			}

			// skin
			if(RenderDead)
			{
				Graphics()->TextureSet(m_DeadTeeTexture);
				Graphics()->QuadsBegin();
				if(GameClient()->IsTeamPlay())
				{
					Graphics()->SetColor(GameClient()->m_Skins7.GetTeamColor(true, 0, GameClient()->m_aClients[pInfo->m_ClientId].m_Team, protocol7::SKINPART_BODY));
				}
				CTeeRenderInfo TeeInfo = GameClient()->m_aClients[pInfo->m_ClientId].m_RenderInfo;
				TeeInfo.m_Size *= TeeSizeMod;
				IGraphics::CQuadItem QuadItem(TeeOffset, Row.y, TeeInfo.m_Size, TeeInfo.m_Size);
				Graphics()->QuadsDrawTL(&QuadItem, 1);
				Graphics()->QuadsEnd();
			}
			else
			{
				CTeeRenderInfo TeeInfo = ClientData.m_RenderInfo;
				TeeInfo.m_Size *= TeeSizeMod;
				RenderTools()->RenderIdleTeeAtCenter(&TeeInfo, vec2(TeeOffset + TeeLength / 2, Row.y + Row.h / 2.0f));

				if(m_MouseUnlocked)
				{
					const CUIRect SkinRect = {TeeOffset, Row.y, TeeLength, Row.h};
					Ui()->DoToolTip(&m_aPlayers[pInfo->m_ClientId].m_PlayerButtonId, &SkinRect, ClientData.m_aSkinName);
				}
			}

			// name
			{
				if(g_Config.m_ClShowIds)
				{
					char aClientId[16];
					GameClient()->FormatClientId(pInfo->m_ClientId, aClientId, EClientIdFormat::INDENT_AUTO);
					str_copy(aBuf, aClientId);
					str_append(aBuf, ClientData.m_aName);
				}
				else
				{
					str_copy(aBuf, ClientData.m_aName);
				}
				ColorRGBA NameColor = TextColor;
				if(ClientData.m_AuthLevel)
				{
					NameColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClAuthedPlayerColor));
				}
				// TClient
				if(pInfo->m_ClientId >= 0 && g_Config.m_TcWarList && g_Config.m_TcWarListScoreboard && GameClient()->m_WarList.GetAnyWar(pInfo->m_ClientId))
				{
					NameColor = GameClient()->m_WarList.GetNameplateColor(pInfo->m_ClientId);
				}

				float NameTextOffset = NameOffset;
				const bool Muted = pInfo->m_ClientId >= 0 && (GameClient()->m_aClients[pInfo->m_ClientId].m_Foe || GameClient()->m_aClients[pInfo->m_ClientId].m_ChatIgnore);
				if(Muted)
				{
					TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
					Player.m_MuteMark.Update(TextRender(), FontIcon::COMMENT_SLASH, FontSize);
					TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
					Player.m_MuteMark.Render(TextRender(), vec2(NameTextOffset, TextY), NameColor);
					NameTextOffset += Player.m_MuteMark.Width();
				}
				// 667client
				const CClientIndicator::SMusic *pMusic = GameClient()->m_ClientIndicator.MusicInGame(pInfo->m_ClientId);
				const float SpotifySize = FontSize * 1.05f;
				const float SpotifyGap = FontSize * 0.35f;
				const bool Friend = pInfo->m_ClientId >= 0 && GameClient()->m_aClients[pInfo->m_ClientId].m_Friend;
				const float HeartSize = FontSize * 0.7f;
				const float HeartGap = FontSize * 0.3f;
				float FriendRoom = 0.0f;
				if(Friend)
				{
					TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
					Player.m_FriendMark.Update(TextRender(), FontIcon::HEART, HeartSize);
					TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
					FriendRoom = HeartGap + Player.m_FriendMark.Width();
				}
				// the badges the player wears, after the name
				const unsigned WornBadges = GameClient()->m_ClientIndicator.BadgesInGame(pInfo->m_ClientId);
				const float BadgeSize = FontSize * 0.85f;
				const float BadgeGap = FontSize * 0.3f;
				const float BadgesW = WornBadges ? CecenSocial::RenderBadges(Ui(), WornBadges, 0.0f, 0.0f, BadgeSize, true) : 0.0f;
				const float BadgesRoom = BadgesW > 0.0f ? BadgeGap + BadgesW : 0.0f;
				const float NameMaxWidth = std::max(NameLength - (NameTextOffset - NameOffset) - FriendRoom - BadgesRoom - (pMusic ? SpotifySize + SpotifyGap : 0.0f), 0.0f);
				Player.m_Name.Update(TextRender(), aBuf, FontSize, NameMaxWidth, TEXTFLAG_RENDER | TEXTFLAG_ELLIPSIS_AT_END);
				// 667client: a Cecen Client player's title sits under the name in a smaller line
				const SCecenLook *pLook = g_Config.m_ScShowTitles ? GameClient()->m_ClientIndicator.LookInGame(pInfo->m_ClientId) : nullptr;
				const char *pTitleLabel = pLook && !pLook->m_Title.empty() ? CecenLook::TitleLabel(pLook->m_Title.c_str()) : nullptr;
				const float TitleSize = FontSize * 0.55f;
				const float NameShift = pTitleLabel && Row.h >= FontSize * 1.3f ? -TitleSize * 0.5f : 0.0f;
				if(NameShift == 0.0f)
					pTitleLabel = nullptr;
				Player.m_Name.Render(TextRender(), vec2(NameTextOffset, TextY + NameShift), NameColor);
				if(pTitleLabel)
				{
					CecenLook::RenderTitle(Graphics(), TextRender(), pLook->m_Title.c_str(), pLook->m_TitleColor, NameTextOffset, TextY + NameShift + FontSize * 0.98f, TitleSize, 0.9f * TextColor.a, Client()->LocalTime(), NameMaxWidth);
				}
				if(Friend)
					Player.m_FriendMark.Render(TextRender(), vec2(NameTextOffset + Player.m_Name.Width() + HeartGap, TextY + NameShift + (FontSize - HeartSize) * 0.5f), ColorRGBA(1.0f, 0.3f, 0.35f, TextColor.a));
				if(BadgesW > 0.0f)
				{
					const float BadgesX = NameTextOffset + Player.m_Name.Width() + FriendRoom + BadgeGap;
					const float BadgesY = Row.y + (Row.h - BadgeSize) / 2.0f + NameShift;
					CecenSocial::RenderBadges(Ui(), WornBadges, BadgesX, BadgesY, BadgeSize);
					if(m_MouseUnlocked)
						CecenSocial::BadgeTooltips(Ui(), WornBadges, BadgesX, BadgesY, BadgeSize);
				}
				if(pMusic)
				{
					const bool Listening = GameClient()->m_ClientIndicator.IsListeningTo(ClientData.m_aName);
					const CUIRect SpotifyRect = {NameTextOffset + Player.m_Name.Width() + FriendRoom + BadgesRoom + SpotifyGap, Row.y + (Row.h - SpotifySize) / 2.0f, SpotifySize, SpotifySize};
					GameClient()->m_ClientIndicator.RenderSpotifyIcon(SpotifyRect.x, SpotifyRect.y, SpotifyRect.w, (pMusic->m_Playing || Listening ? 1.0f : 0.5f) * TextColor.a);
					if(m_MouseUnlocked)
					{
						const bool Local = GameClient()->m_aLocalIds[0] == pInfo->m_ClientId || (Client()->DummyConnected() && GameClient()->m_aLocalIds[1] == pInfo->m_ClientId);
						char aSong[256];
						CClientIndicator::FormatSong(*pMusic, aSong, sizeof(aSong));
						char aTooltip[384];
						if(Local || !pMusic->Joinable())
							str_format(aTooltip, sizeof(aTooltip), "♪ %s", aSong);
						else
							str_format(aTooltip, sizeof(aTooltip), "♪ %s\n%s", aSong, Listening ? Localize("Click to stop listening along") : Localize("Click to listen along"));
						Ui()->DoToolTip(&Player.m_SpotifyButtonId, &SpotifyRect, aTooltip);
						if(!Local && pMusic->Joinable() && Ui()->DoButtonLogic(&Player.m_SpotifyButtonId, 0, &SpotifyRect, BUTTONFLAG_LEFT))
							GameClient()->m_ClientIndicator.ToggleListening(ClientData.m_aName);
					}
				}
				// 667client

				// ready / watching
				if(Client()->IsSixup() && Client()->m_TranslationContext.m_aClients[pInfo->m_ClientId].m_PlayerFlags7 & protocol7::PLAYERFLAG_READY)
				{
					Player.m_ReadyMark.Update(TextRender(), "✓", FontSize);
					Player.m_ReadyMark.Render(TextRender(), vec2(NameTextOffset + Player.m_Name.Width(), TextY), ColorRGBA(0.1f, 1.0f, 0.1f, TextColor.a));
				}
			}

			// clan
			{
				ColorRGBA ClanColor = TextColor;
				if(GameClient()->m_aLocalIds[g_Config.m_ClDummy] >= 0 && str_comp(ClientData.m_aClan, GameClient()->m_aClients[GameClient()->m_aLocalIds[g_Config.m_ClDummy]].m_aClan) == 0)
				{
					ClanColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClSameClanColor));
				}
				// TClient
				if(pInfo->m_ClientId >= 0 && g_Config.m_TcWarList && g_Config.m_TcWarListScoreboard && GameClient()->m_WarList.GetAnyWar(pInfo->m_ClientId))
				{
					ClanColor = GameClient()->m_WarList.GetClanColor(pInfo->m_ClientId);
				}

				Player.m_Clan.Update(TextRender(), ClientData.m_aClan, FontSize, ClanLength, TEXTFLAG_RENDER | TEXTFLAG_ELLIPSIS_AT_END);
				Player.m_Clan.Render(TextRender(), vec2(ClanOffset + (ClanLength - std::min(Player.m_Clan.Width(), ClanLength)) / 2.0f, TextY), ClanColor);
			}

			// country flag
			GameClient()->m_CountryFlags.Render(ClientData.m_Country, ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f),
				CountryOffset, Row.y + (Spacing + CountryFlagSize) / 2.0f, CountryLength, Row.h - Spacing - CountryFlagSize);

			// ping
			ColorRGBA PingColor = g_Config.m_ClEnablePingColor ? CRenderTools::GetPingTextColor(pInfo->m_Latency) : TextRender()->DefaultTextColor();
			str_format(aBuf, sizeof(aBuf), "%d", std::clamp(pInfo->m_Latency, 0, 999));
			Player.m_Ping.Update(TextRender(), aBuf, FontSize);
			Player.m_Ping.Render(TextRender(), vec2(PingOffset + PingLength - Player.m_Ping.Width(), TextY), PingColor);
			TextRender()->TextColor(TextRender()->DefaultTextColor());

			if(CountRendered == CountEnd)
				break;
		}
		if(CountRendered == CountEnd)
			break;
	}
}

void CScoreboard::RenderRecordingNotification(float x)
{
	char aBuf[512] = "";

	const auto &&AppendRecorderInfo = [&](int Recorder, const char *pName) {
		if(GameClient()->DemoRecorder(Recorder)->IsRecording())
		{
			char aTime[32];
			str_time((int64_t)GameClient()->DemoRecorder(Recorder)->Length() * 100, ETimeFormat::HOURS, aTime, sizeof(aTime));
			str_append(aBuf, pName);
			str_append(aBuf, " ");
			str_append(aBuf, aTime);
			str_append(aBuf, "  ");
		}
	};

	AppendRecorderInfo(RECORDER_MANUAL, Localize("Manual"));
	AppendRecorderInfo(RECORDER_RACE, Localize("Race"));
	AppendRecorderInfo(RECORDER_AUTO, Localize("Auto"));
	AppendRecorderInfo(RECORDER_REPLAYS, Localize("Replay"));

	if(aBuf[0] == '\0')
		return;

	constexpr float FontSize = 10.0f;
	constexpr float CircleSize = 10.0f;
	constexpr float Gap = 5.0f;

	CUIRect Rect = {x, 0.0f, TextRender()->TextWidth(FontSize, aBuf) + 30.0f, 25.0f};
	Rect.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.4f), IGraphics::CORNER_B, ROUNDING);
	Rect.VSplitLeft(CircleSize, nullptr, &Rect);
	Rect.VSplitRight(Gap, &Rect, nullptr);

	CUIRect Circle;
	Rect.VSplitLeft(CircleSize, &Circle, &Rect);
	Circle.HMargin((Circle.h - Circle.w) / 2.0f, &Circle);
	Circle.Draw(ColorRGBA(1.0f, 0.0f, 0.0f, 1.0f), IGraphics::CORNER_ALL, Circle.h / 2.0f);

	Rect.VSplitLeft(Gap, nullptr, &Rect);
	Ui()->DoLabel(&Rect, aBuf, FontSize, TEXTALIGN_ML);
}

void CScoreboard::OnRender()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	if(!IsActive())
	{
		// lock mouse if scoreboard was opened by being dead or game pause
		if(m_MouseUnlocked)
		{
			LockMouse();
		}
		return;
	}

	// 667client
	if(g_Config.m_ClFocusMode && g_Config.m_ClFocusModeHideScoreboard)
	{
		if(m_MouseUnlocked)
			LockMouse();
		return;
	}
	// 667client

	if(!GameClient()->m_Menus.IsActive() && !GameClient()->m_Chat.IsActive())
	{
		Ui()->StartCheck();
		Ui()->Update();
	}

	// 667client
	if(GameClient()->m_MusicDock.IsOpen())
	{
		if(!GameClient()->m_Menus.IsActive() && !GameClient()->m_Chat.IsActive())
			Ui()->FinishCheck();
		return;
	}
	// 667client

	// if the score board is active, then we should clear the motd message as well
	if(GameClient()->m_Motd.IsActive())
		GameClient()->m_Motd.Clear();

	const CUIRect GlobalScreen = *Ui()->Screen(); // 667client
	Ui()->MapScreen();

	const CNetObj_GameInfo *pGameInfoObj = GameClient()->m_Snap.m_pGameInfoObj;
	const bool Teams = GameClient()->IsTeamPlay();
	const auto &aTeamSize = GameClient()->m_Snap.m_aTeamSize;
	const int NumPlayers = Teams ? std::max(aTeamSize[TEAM_RED], aTeamSize[TEAM_BLUE]) : aTeamSize[TEAM_RED];

	const float ScoreboardSmallWidth = 375.0f + 10.0f;
	int NumScoreboardColumns = 1;
	if(Teams || (!Teams && NumPlayers > 16 && NumPlayers <= 64))
		NumScoreboardColumns = 2;
	else if(!Teams && NumPlayers > 64)
		NumScoreboardColumns = 3;
	const float ScoreboardWidthBase = !Teams && NumPlayers <= 16 ? ScoreboardSmallWidth : 750.0f;
	const float ScoreboardWidth = ScoreboardWidthBase;
	const float TitleHeight = 30.0f;

	const float UserScale = std::clamp(g_Config.m_ScScoreboardScale / 100.0f, 0.5f, 1.0f);
	const float HorizontalMargin = 40.0f;
	const float FitScale = ScoreboardWidth > 0.0f ? GlobalScreen.w / (ScoreboardWidth + HorizontalMargin * 2.0f) : UserScale;
	const float ScoreboardScale = std::clamp(std::min(UserScale, FitScale), 0.25f, 1.0f);
	const CUIRect Screen = {0.0f, 0.0f, GlobalScreen.w / ScoreboardScale, GlobalScreen.h / ScoreboardScale};
	Graphics()->MapScreenToSize(Screen.w, Screen.h);
	const vec2 RealMousePos = Ui()->MousePos();
	const vec2 WindowSize = vec2(Graphics()->WindowWidth(), Graphics()->WindowHeight());
	Ui()->SetMousePos(Ui()->UpdatedMousePos() * vec2(Screen.w, Screen.h) / WindowSize);
	// 667client

	CUIRect Scoreboard = {(Screen.w - ScoreboardWidth) / 2.0f, 75.0f, ScoreboardWidth, 355.0f + TitleHeight};
	CScoreboardRenderState RenderState{};

	if(Teams)
	{
		const char *pRedTeamName = GetTeamName(TEAM_RED);
		const char *pBlueTeamName = GetTeamName(TEAM_BLUE);

		// Game over title
		const CNetObj_GameData *pGameDataObj = GameClient()->m_Snap.m_pGameDataObj;
		if((pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER) && pGameDataObj)
		{
			char aTitle[256];
			if(pGameDataObj->m_TeamscoreRed > pGameDataObj->m_TeamscoreBlue)
			{
				TextRender()->TextColor(TEAM_RED_TITLE_COLOR);
				if(pRedTeamName == nullptr)
				{
					str_copy(aTitle, Localize("Red team wins!"));
				}
				else
				{
					str_format(aTitle, sizeof(aTitle), Localize("%s wins!"), pRedTeamName);
				}
			}
			else if(pGameDataObj->m_TeamscoreBlue > pGameDataObj->m_TeamscoreRed)
			{
				TextRender()->TextColor(TEAM_BLUE_TITLE_COLOR);
				if(pBlueTeamName == nullptr)
				{
					str_copy(aTitle, Localize("Blue team wins!"));
				}
				else
				{
					str_format(aTitle, sizeof(aTitle), Localize("%s wins!"), pBlueTeamName);
				}
			}
			else
			{
				TextRender()->TextColor(ColorRGBA(0.91f, 0.78f, 0.33f, 1.0f));
				str_copy(aTitle, Localize("Draw!"));
			}

			const float TitleFontSize = 36.0f;
			CUIRect GameOverTitle = {Scoreboard.x, Scoreboard.y - TitleFontSize - 6.0f, Scoreboard.w, TitleFontSize};
			Ui()->DoLabel(&GameOverTitle, aTitle, TitleFontSize, TEXTALIGN_MC);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}

		CUIRect RedScoreboard, BlueScoreboard, RedTitle, BlueTitle;
		Scoreboard.VSplitMid(&RedScoreboard, &BlueScoreboard, ROUNDING);
		RedScoreboard.HSplitTop(TitleHeight, &RedTitle, &RedScoreboard);
		BlueScoreboard.HSplitTop(TitleHeight, &BlueTitle, &BlueScoreboard);

		RedTitle.Draw(TEAM_RED_TITLE_COLOR.WithAlpha(0.5f), IGraphics::CORNER_T, ROUNDING);
		BlueTitle.Draw(TEAM_BLUE_TITLE_COLOR.WithAlpha(0.5f), IGraphics::CORNER_T, ROUNDING);
		RedScoreboard.Draw(BACKGROUND_COLOR, IGraphics::CORNER_B, ROUNDING);
		BlueScoreboard.Draw(BACKGROUND_COLOR, IGraphics::CORNER_B, ROUNDING);

		RenderTitleBar(RedTitle, TEAM_RED, pRedTeamName == nullptr ? Localize("Red team") : pRedTeamName);
		RenderTitleBar(BlueTitle, TEAM_BLUE, pBlueTeamName == nullptr ? Localize("Blue team") : pBlueTeamName);

		auto RenderTeamScoreboard = [&](CUIRect TeamScoreboard, int Team, int TeamSize) {
			if(TeamSize <= 64)
			{
				RenderScoreboard(TeamScoreboard, Team, 0, TeamSize, RenderState);
			}
			else
			{
				const int FirstColumnSize = 64;
				CUIRect LeftColumn, RightColumn;
				TeamScoreboard.VSplitMid(&LeftColumn, &RightColumn, 2.5f);

				RenderScoreboard(LeftColumn, Team, 0, FirstColumnSize, RenderState, FirstColumnSize);
				RenderScoreboard(RightColumn, Team, FirstColumnSize, TeamSize, RenderState, FirstColumnSize);
			}
		};

		RenderTeamScoreboard(RedScoreboard, TEAM_RED, aTeamSize[TEAM_RED]);
		RenderTeamScoreboard(BlueScoreboard, TEAM_BLUE, aTeamSize[TEAM_BLUE]);
	}
	else
	{
		Scoreboard.Draw(BACKGROUND_COLOR, IGraphics::CORNER_ALL, ROUNDING);

		const char *pTitle;
		if(pGameInfoObj && (pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER))
		{
			pTitle = Localize("Game over");
		}
		else
		{
			pTitle = GameClient()->Map()->BaseName();
		}

		CUIRect Title;
		Scoreboard.HSplitTop(TitleHeight, &Title, &Scoreboard);
		RenderTitleBar(Title, TEAM_GAME, pTitle);

		if(NumPlayers <= 16)
		{
			RenderScoreboard(Scoreboard, TEAM_GAME, 0, NumPlayers, RenderState);
		}
		else if(NumPlayers <= 64)
		{
			int PlayersPerSide;
			if(NumPlayers <= 24)
				PlayersPerSide = 12;
			else if(NumPlayers <= 32)
				PlayersPerSide = 16;
			else if(NumPlayers <= 48)
				PlayersPerSide = 24;
			else
				PlayersPerSide = 32;

			CUIRect LeftScoreboard, RightScoreboard;
			Scoreboard.VSplitMid(&LeftScoreboard, &RightScoreboard);
			RenderScoreboard(LeftScoreboard, TEAM_GAME, 0, PlayersPerSide, RenderState);
			RenderScoreboard(RightScoreboard, TEAM_GAME, PlayersPerSide, 2 * PlayersPerSide, RenderState);
		}
		else
		{
			const int NumColumns = 3;
			const int PlayersPerColumn = std::ceil(128.0f / NumColumns);
			CUIRect RemainingScoreboard = Scoreboard;
			for(int i = 0; i < NumColumns; ++i)
			{
				CUIRect Column;
				RemainingScoreboard.VSplitLeft(Scoreboard.w / NumColumns, &Column, &RemainingScoreboard);
				RenderScoreboard(Column, TEAM_GAME, i * PlayersPerColumn, (i + 1) * PlayersPerColumn, RenderState);
			}
		}
	}

	CUIRect Spectators = {(Screen.w - ScoreboardSmallWidth) / 2.0f, Scoreboard.y + Scoreboard.h + 5.0f, ScoreboardSmallWidth, 100.0f};
	if(pGameInfoObj && (pGameInfoObj->m_ScoreLimit || pGameInfoObj->m_TimeLimit || (pGameInfoObj->m_RoundNum && pGameInfoObj->m_RoundCurrent)))
	{
		CUIRect Goals;
		Spectators.HSplitTop(25.0f, &Goals, &Spectators);
		Spectators.HSplitTop(5.0f, nullptr, &Spectators);
		RenderGoals(Goals);
	}
	RenderSpectators(Spectators);

	RenderRecordingNotification((Screen.w / 7) * 4 + 10);

	if(!GameClient()->m_Menus.IsActive() && !GameClient()->m_Chat.IsActive())
	{
		Ui()->RenderPopupMenus();

		if(m_MouseUnlocked)
			RenderTools()->RenderCursor(Ui()->MousePos(), 24.0f);

		Ui()->FinishCheck();
	}

	// 667client
	Ui()->SetMousePos(RealMousePos);
	// 667client
}

bool CScoreboard::IsActive() const
{
	// if statboard is active don't show scoreboard
	if(GameClient()->m_Statboard.IsActive())
		return false;

	if(m_Active)
		return true;

	const CNetObj_GameInfo *pGameInfoObj = GameClient()->m_Snap.m_pGameInfoObj;
	if(GameClient()->m_Snap.m_pLocalInfo && !GameClient()->m_Snap.m_SpecInfo.m_Active)
	{
		// we are not a spectator, check if we are dead and the game isn't paused
		if(!GameClient()->m_Snap.m_pLocalCharacter && g_Config.m_ClScoreboardOnDeath &&
			!(pGameInfoObj && pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_PAUSED))
			return true;
	}

	// if the game is over
	if(pGameInfoObj && pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER)
		return true;

	return false;
}

// 667client
bool CScoreboard::IsShown() const
{
	if(!IsActive())
		return false;
	if(g_Config.m_ClFocusMode && g_Config.m_ClFocusModeHideScoreboard)
		return false;
	return true;
}
// 667client

const char *CScoreboard::GetTeamName(int Team) const
{
	dbg_assert(Team == TEAM_RED || Team == TEAM_BLUE, "Team invalid");

	int ClanPlayers = 0;
	const char *pClanName = nullptr;
	for(const CNetObj_PlayerInfo *pInfo : GameClient()->m_Snap.m_apInfoByScore)
	{
		if(!pInfo || pInfo->m_Team != Team)
			continue;

		if(!pClanName)
		{
			pClanName = GameClient()->m_aClients[pInfo->m_ClientId].m_aClan;
			ClanPlayers++;
		}
		else
		{
			if(str_comp(GameClient()->m_aClients[pInfo->m_ClientId].m_aClan, pClanName) == 0)
				ClanPlayers++;
			else
				return nullptr;
		}
	}

	if(ClanPlayers > 1 && pClanName[0] != '\0')
		return pClanName;
	else
		return nullptr;
}

static constexpr float POPUP_MARGIN = 5.0f;
static constexpr float POPUP_ITEM_SPACING = 2.0f;
static constexpr float POPUP_HEADER_SIZE = 12.0f;
static constexpr float POPUP_ACTION_SIZE = 22.0f;
static constexpr float POPUP_BUTTON_SIZE = 15.5f;
static constexpr float POPUP_BUTTON_FONT = 10.0f;

float CScoreboard::CScoreboardPopupContext::Height(CGameClient *pGameClient, bool IsLocal, bool IsSpectatorRow, int ClientId)
{
	// 667client
	return SixClientScoreboardPlayerPopupHeight(pGameClient, IsLocal, IsSpectatorRow, ClientId) - POPUP_HEADER_SIZE + CardHeight(pGameClient, ClientId);
}

// 667client
static constexpr float CARD_HEADER = 64.0f;
static constexpr float CARD_AVATAR = 42.0f;
static constexpr float CARD_PADDING = 8.0f;
static constexpr float CARD_ROW = 20.0f;
static constexpr float CARD_BIO_FONT = 10.0f;
static constexpr float CARD_CHIP = 16.0f;
static constexpr float CARD_SECTION = 15.0f;
static constexpr float CARD_TILE = 34.0f;
static constexpr float CARD_GAP = 7.0f;

static const SSocialCard *PopupProfile(CGameClient *pGameClient, int ClientId)
{
	if(!pGameClient->m_ClientIndicator.IsUserInGame(ClientId))
		return nullptr;
	return CecenSocial::PlayerCard(pGameClient->Http(), pGameClient->m_aClients[ClientId].m_aName);
}

static float CardBioHeight(CGameClient *pGameClient, const SSocialCard &Card)
{
	if(Card.m_Bio.empty())
		return 0.0f;
	const float Width = POPUP_WIDTH - 2.0f * POPUP_MARGIN;
	return std::min(3.0f * CARD_BIO_FONT * 1.25f, pGameClient->TextRender()->TextBoundingBox(CARD_BIO_FONT, Card.m_Bio.c_str(), -1, Width).m_H) + 2.0f;
}

float CScoreboard::CScoreboardPopupContext::CardHeaderHeight()
{
	return CARD_HEADER;
}

// a player in a team gets the team stats tiles under the hours and points tiles
static bool PopupInTeam(CGameClient *pGameClient, int ClientId)
{
	const int Team = pGameClient->m_Teams.Team(ClientId);
	return Team != TEAM_FLOCK && Team != TEAM_SUPER;
}

float CScoreboard::CScoreboardPopupContext::CardDetailsHeight(CGameClient *pGameClient, int ClientId)
{
	float Height = CARD_GAP + CARD_CHIP + CARD_GAP + CARD_SECTION + CARD_TILE;
	// in a team the team tiles come under the hours and points tiles
	if(PopupInTeam(pGameClient, ClientId))
		Height += CARD_GAP + CARD_SECTION + CARD_TILE;
	const SSocialCard *pCard = PopupProfile(pGameClient, ClientId);
	if(pCard && pCard->m_Private)
		return Height + CARD_GAP + 12.0f;
	if(pCard)
	{
		const float Bio = CardBioHeight(pGameClient, *pCard);
		if(Bio > 0.0f)
			Height += 6.0f + Bio;
		if(!pCard->m_vConnections.empty())
			Height += 6.0f + 12.0f + std::min<size_t>(pCard->m_vConnections.size(), 10) * CARD_ROW;
	}
	return Height + 2.0f;
}

float CScoreboard::CScoreboardPopupContext::CardHeight(CGameClient *pGameClient, int ClientId)
{
	return CardHeaderHeight() + CardDetailsHeight(pGameClient, ClientId);
}

// the head of the player popup: the tee, the name with the worn title, the client and the ping
void CScoreboard::CScoreboardPopupContext::RenderCard(CUIRect Card)
{
	CScoreboard *pScoreboard = m_pScoreboard;
	CGameClient *pGameClient = pScoreboard->GameClient();
	CUi *pUi = pScoreboard->Ui();
	IGraphics *pGraphics = pScoreboard->Graphics();
	ITextRender *pTextRender = pScoreboard->TextRender();
	const CGameClient::CClientData &Client = pGameClient->m_aClients[m_ClientId];
	const SSocialCard *pCard = PopupProfile(pGameClient, m_ClientId);

	auto &&Label = [&](float X, float Y, float W, float H, const char *pText, float Size, ColorRGBA Color, int Align = TEXTALIGN_ML) {
		CUIRect Rect = {X, Y, W, H};
		SLabelProperties Props;
		Props.m_MaxWidth = W;
		Props.m_EllipsisAtEnd = true;
		pTextRender->TextColor(Color);
		pUi->DoLabel(&Rect, pText, Size, Align, Props);
		pTextRender->TextColor(pTextRender->DefaultTextColor());
	};

	// the profile color runs across the head and fades out to the right
	const ColorRGBA Banner = CecenSocial::BannerColor(Client.m_aName);
	Card.Draw4(Banner.WithAlpha(0.55f), Banner.WithAlpha(0.12f), Banner.WithAlpha(0.35f), Banner.WithAlpha(0.06f), IGraphics::CORNER_T, 3.0f);
	CUIRect Line = {Card.x, Card.y + Card.h - 1.0f, Card.w, 1.0f};
	Line.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.08f), IGraphics::CORNER_NONE, 0.0f);

	// avatar, or the tee when there is none
	CUIRect Ring = {Card.x + CARD_PADDING, Card.y + (Card.h - CARD_AVATAR - 6.0f) / 2.0f, CARD_AVATAR + 6.0f, CARD_AVATAR + 6.0f};
	Ring.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.35f), IGraphics::CORNER_ALL, Ring.w / 2.0f);
	CUIRect Avatar = {Ring.x + 3.0f, Ring.y + 3.0f, CARD_AVATAR, CARD_AVATAR};
	const IGraphics::CTextureHandle AvatarTexture = pCard && pCard->m_AvatarVersion > 0 ? CecenSocial::AvatarTexture(pGameClient->Http(), pGraphics, pCard->m_Name, pCard->m_AvatarVersion) : IGraphics::CTextureHandle();
	if(AvatarTexture.IsValid())
	{
		pGraphics->TextureSet(AvatarTexture);
		pGraphics->QuadsBegin();
		pGraphics->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		const IGraphics::CQuadItem Quad(Avatar.x, Avatar.y, Avatar.w, Avatar.h);
		pGraphics->QuadsDrawTL(&Quad, 1);
		pGraphics->QuadsEnd();
	}
	else
	{
		CTeeRenderInfo TeeInfo = Client.m_RenderInfo;
		TeeInfo.m_Size = CARD_AVATAR * 0.85f;
		vec2 OffsetToMid;
		CRenderTools::GetRenderTeeOffsetToRenderedTee(CAnimState::GetIdle(), &TeeInfo, OffsetToMid);
		pScoreboard->RenderTools()->RenderTee(CAnimState::GetIdle(), &TeeInfo, EMOTE_NORMAL, vec2(1.0f, 0.0f), vec2(Avatar.x + Avatar.w / 2.0f, Avatar.y + Avatar.h / 2.0f + OffsetToMid.y));
	}

	// ping and flag at the top right
	const float Right = Card.x + Card.w - CARD_PADDING;
	float RightW = 0.0f;
	const CNetObj_PlayerInfo *pInfo = pGameClient->m_Snap.m_apPlayerInfos[m_ClientId];
	if(pInfo)
	{
		char aPing[16];
		str_format(aPing, sizeof(aPing), "%d ms", pInfo->m_Latency);
		const ColorRGBA PingColor = pInfo->m_Latency < 80 ? ColorRGBA(0.45f, 0.9f, 0.55f, 1.0f) : (pInfo->m_Latency < 150 ? ColorRGBA(1.0f, 0.8f, 0.35f, 1.0f) : ColorRGBA(1.0f, 0.45f, 0.45f, 1.0f));
		const float PingW = pTextRender->TextWidth(10.0f, aPing);
		Label(Right - PingW, Card.y + 7.0f, PingW, 14.0f, aPing, 10.0f, PingColor);
		RightW = PingW;
	}
	if(Client.m_Country != -1)
	{
		const float FlagW = 18.0f, FlagH = 9.0f;
		pGameClient->m_CountryFlags.Render(Client.m_Country, ColorRGBA(1.0f, 1.0f, 1.0f, 0.9f), Right - RightW - 6.0f - FlagW, Card.y + 7.0f + (14.0f - FlagH) / 2.0f, FlagW, FlagH);
		RightW += 6.0f + FlagW;
	}

	const float X = Ring.x + Ring.w + 9.0f;
	const float Width = Right - X;
	float Y = Card.y + 7.0f;
	{
		const unsigned Badges = pCard ? pCard->m_Badges : 0;
		const float BadgesW = CecenSocial::RenderBadges(pGameClient->Ui(), Badges, 0.0f, 0.0f, 14.0f, true);
		const float NameRoom = Width - RightW - 6.0f - (BadgesW > 0.0f ? BadgesW + 5.0f : 0.0f);
		Label(X, Y, NameRoom, 14.0f, Client.m_aName, 13.5f, ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		if(BadgesW > 0.0f)
		{
			const float NameW = std::min(NameRoom, pTextRender->TextWidth(13.5f, Client.m_aName));
			CecenSocial::RenderBadges(pGameClient->Ui(), Badges, X + NameW + 5.0f, Y, 14.0f);
		}
	}
	Y += 17.0f;

	// the worn title, else the clan
	const SCecenLook *pLook = g_Config.m_ScShowTitles ? pGameClient->m_ClientIndicator.LookInGame(m_ClientId) : nullptr;
	bool ClanShown = false;
	if(pLook && !pLook->m_Title.empty())
		CecenLook::RenderTitle(pGraphics, pTextRender, pLook->m_Title.c_str(), pLook->m_TitleColor, X, Y, 10.0f, 1.0f, pScoreboard->Client()->LocalTime(), Width);
	else if(Client.m_aClan[0])
	{
		Label(X, Y, Width, 12.0f, Client.m_aClan, 10.0f, ColorRGBA(1.0f, 1.0f, 1.0f, 0.65f));
		ClanShown = true;
	}
	Y += 15.0f;

	// the client, with the song when one plays
	float CX = X;
	if(pGameClient->m_ClientIndicator.IsUserInGame(m_ClientId))
	{
		const float IconH = 10.0f;
		const bool Rise = pGameClient->m_ClientIndicator.IsRiseInGame(m_ClientId);
		const char *pClientName = Rise ? "RISE" : "Cecen Client";
		pGameClient->m_ClientIndicator.RenderIcon(CX, Y + 1.0f, IconH, 1.0f, Rise);
		CX += pGameClient->m_ClientIndicator.IconWidth(IconH, Rise) + 4.0f;
		Label(CX, Y, Width, 12.0f, pClientName, 9.5f, Rise ? ColorRGBA(0.86f, 0.88f, 0.92f, 0.95f) : ColorRGBA(0.82f, 0.72f, 1.0f, 0.95f));
		CX += pTextRender->TextWidth(9.5f, pClientName) + 8.0f;
		const CClientIndicator::SMusic *pMusic = pGameClient->m_ClientIndicator.MusicInGame(m_ClientId);
		if(pMusic)
			pGameClient->m_ClientIndicator.RenderSpotifyIcon(CX, Y + 1.0f, IconH, pMusic->m_Playing ? 1.0f : 0.5f);
	}
	else if(!ClanShown && Client.m_aClan[0])
		Label(X, Y, Width, 12.0f, Client.m_aClan, 9.5f, ColorRGBA(1.0f, 1.0f, 1.0f, 0.55f));
}

// under the actions: chips, what the team scoreboard counted and the profile
void CScoreboard::CScoreboardPopupContext::RenderCardDetails(CUIRect Details)
{
	CScoreboard *pScoreboard = m_pScoreboard;
	CGameClient *pGameClient = pScoreboard->GameClient();
	CUi *pUi = pScoreboard->Ui();
	IGraphics *pGraphics = pScoreboard->Graphics();
	ITextRender *pTextRender = pScoreboard->TextRender();
	const CGameClient::CClientData &Client = pGameClient->m_aClients[m_ClientId];
	const SSocialCard *pCard = PopupProfile(pGameClient, m_ClientId);

	auto &&Label = [&](float X, float Y, float W, float H, const char *pText, float Size, ColorRGBA Color, int Align = TEXTALIGN_ML) {
		CUIRect Rect = {X, Y, W, H};
		SLabelProperties Props;
		Props.m_MaxWidth = W;
		Props.m_EllipsisAtEnd = true;
		pTextRender->TextColor(Color);
		pUi->DoLabel(&Rect, pText, Size, Align, Props);
		pTextRender->TextColor(pTextRender->DefaultTextColor());
	};
	auto &&DrawTexture = [&](IGraphics::CTextureHandle Texture, float X, float Y, float Size, float Alpha) {
		pGraphics->TextureSet(Texture);
		pGraphics->QuadsBegin();
		pGraphics->SetColor(1.0f, 1.0f, 1.0f, Alpha);
		const IGraphics::CQuadItem Quad(X, Y, Size, Size);
		pGraphics->QuadsDrawTL(&Quad, 1);
		pGraphics->QuadsEnd();
	};

	const float X = Details.x;
	const float Width = Details.w;
	float Y = Details.y + CARD_GAP;

	// chips: team, best time, skin
	{
		float CX = X;
		auto &&Chip = [&](const char *pText, ColorRGBA Fill, ColorRGBA TextColor, float MaxW) {
			const float W = std::min(MaxW, pTextRender->TextWidth(9.5f, pText) + 14.0f);
			if(W < 24.0f)
				return;
			CUIRect Rect = {CX, Y, W, CARD_CHIP};
			Rect.Draw(Fill, IGraphics::CORNER_ALL, CARD_CHIP / 2.0f);
			Label(CX + 7.0f, Y, W - 14.0f, CARD_CHIP, pText, 9.5f, TextColor);
			CX += W + 4.0f;
		};
		char aBuf[64];
		const int Team = pGameClient->m_Teams.Team(m_ClientId);
		if(Team == TEAM_SUPER)
			Chip(Localize("Super"), ColorRGBA(1.0f, 0.8f, 0.3f, 0.25f), ColorRGBA(1.0f, 0.88f, 0.55f, 1.0f), Width);
		else if(Team != TEAM_FLOCK)
		{
			str_format(aBuf, sizeof(aBuf), "%s %d", Localize("Team"), Team);
			const ColorRGBA TeamColor = pGameClient->GetDDTeamColor(Team, 0.6f);
			Chip(aBuf, TeamColor.WithAlpha(0.28f), ColorRGBA(1.0f, 1.0f, 1.0f, 0.95f), Width);
		}
		else
			Chip(Localize("No team"), ColorRGBA(1.0f, 1.0f, 1.0f, 0.06f), ColorRGBA(1.0f, 1.0f, 1.0f, 0.6f), Width);

		char aTime[32] = "";
		const CNetObj_PlayerInfo *pInfo = pGameClient->m_Snap.m_apPlayerInfos[m_ClientId];
		if(pGameClient->m_ReceivedDDNetPlayerFinishTimes && Client.m_FinishTimeSeconds >= 0)
			str_time((int64_t)Client.m_FinishTimeSeconds * 100 + Client.m_FinishTimeMillis / 10, Client.m_FinishTimeSeconds >= 3600 ? ETimeFormat::HOURS_CENTISECS : ETimeFormat::MINS_CENTISECS, aTime, sizeof(aTime));
		else if(pGameClient->m_GameInfo.m_TimeScore && pInfo && pInfo->m_Score != FinishTime::NOT_FINISHED_TIMESCORE)
			str_time((int64_t)std::abs(pInfo->m_Score) * 100, std::abs(pInfo->m_Score) >= 3600 ? ETimeFormat::HOURS : ETimeFormat::MINS, aTime, sizeof(aTime));
		if(aTime[0])
			Chip(aTime, ColorRGBA(0.3f, 0.8f, 0.45f, 0.2f), ColorRGBA(0.55f, 0.95f, 0.65f, 1.0f), X + Width - CX);

		if(Client.m_aSkinName[0])
		{
			str_format(aBuf, sizeof(aBuf), "%s: %s", Localize("Skin"), Client.m_aSkinName);
			Chip(aBuf, ColorRGBA(1.0f, 1.0f, 1.0f, 0.06f), ColorRGBA(1.0f, 1.0f, 1.0f, 0.8f), X + Width - CX);
		}
	}
	Y += CARD_CHIP + CARD_GAP;

	struct STile
	{
		const char *m_pName;
		int m_Value;
		const char *m_pText;
		ColorRGBA m_Color;
	};
	auto &&DrawTiles = [&](const STile *pTiles, int NumTiles) {
		const float Gap = 4.0f;
		const float TileW = (Width - Gap * (NumTiles - 1)) / NumTiles;
		for(int i = 0; i < NumTiles; i++)
		{
			const STile &Tile = pTiles[i];
			CUIRect Rect = {X + i * (TileW + Gap), Y, TileW, CARD_TILE};
			Rect.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.045f), IGraphics::CORNER_ALL, 5.0f);
			Label(Rect.x + 2.0f, Rect.y + 3.0f, Rect.w - 4.0f, 11.0f, Tile.m_pName, 7.5f, ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), TEXTALIGN_MC);
			char aValue[32];
			if(Tile.m_pText)
				str_copy(aValue, Tile.m_pText);
			else
				str_format(aValue, sizeof(aValue), "%d", Tile.m_Value);
			const bool Zero = !Tile.m_pText && Tile.m_Value == 0;
			const bool Missing = Tile.m_pText && (str_comp(Tile.m_pText, "–") == 0 || str_comp(Tile.m_pText, "…") == 0);
			Label(Rect.x + 2.0f, Rect.y + 14.0f, Rect.w - 4.0f, 17.0f, aValue, 12.5f, Zero || Missing ? Tile.m_Color.WithMultipliedAlpha(0.55f) : Tile.m_Color, TEXTALIGN_MC);
		}
		Y += CARD_TILE;
	};

	// the stats from ddstats and KoG
	const SSocialStats *pStats = CecenSocial::PlayerStats(pGameClient->Http(), Client.m_aName);
	CKogPoints &KogPoints = pGameClient->m_KogPoints;
	const bool OnKog = KogPoints.OnKogServer();
	if(OnKog)
		KogPoints.Request(Client.m_aName, false);
	const CKogPoints::SEntry *pKog = OnKog ? KogPoints.Find(Client.m_aName) : nullptr;
	const bool KogLoading = OnKog && !pKog && KogPoints.IsQueued(Client.m_aName);

	{
		// hours played, KoG points and DDNet points
		Label(X, Y, Width, CARD_SECTION - 3.0f, Localize("Player stats"), 10.0f, ColorRGBA(1.0f, 0.86f, 0.45f, 1.0f));
		const char *pSource = !pStats ? Localize("loading…") : (pStats->m_Private ? Localize("private profile") : "ddstats");
		Label(X, Y, Width, CARD_SECTION - 3.0f, pSource, 8.0f, ColorRGBA(1.0f, 1.0f, 1.0f, 0.4f), TEXTALIGN_MR);
		Y += CARD_SECTION;
		const bool StatsOk = pStats && !pStats->m_Private && pStats->m_Ok;
		char aHours[32], aKog[32], aDdnet[32];
		if(!pStats)
			str_copy(aHours, "…");
		else if(StatsOk && pStats->m_Hours >= 0)
			str_format(aHours, sizeof(aHours), "%d h", pStats->m_Hours);
		else if(StatsOk && pStats->m_HoursYear > 0)
			str_format(aHours, sizeof(aHours), "%d h*", pStats->m_HoursYear);
		else
			str_copy(aHours, "–");
		if(pKog && pKog->m_Rank > 0)
			str_format(aKog, sizeof(aKog), "%d · #%d", pKog->m_Points, pKog->m_Rank);
		else if(pKog)
			str_format(aKog, sizeof(aKog), "%d", pKog->m_Points);
		else
			str_copy(aKog, KogLoading ? "…" : "–");
		if(!pStats)
			str_copy(aDdnet, "…");
		else if(StatsOk && pStats->m_Rank > 0)
			str_format(aDdnet, sizeof(aDdnet), "%d · #%d", pStats->m_Points, pStats->m_Rank);
		else if(StatsOk)
			str_format(aDdnet, sizeof(aDdnet), "%d", pStats->m_Points);
		else
			str_copy(aDdnet, "–");
		const STile aTiles[] = {
			{Localize("Hours"), 0, aHours, ColorRGBA(0.5f, 0.75f, 1.0f, 1.0f)},
			{Localize("KoG points"), 0, aKog, ColorRGBA(1.0f, 0.8f, 0.35f, 1.0f)},
			{Localize("DDNet points"), 0, aDdnet, ColorRGBA(0.45f, 0.9f, 0.55f, 1.0f)},
		};
		DrawTiles(aTiles, std::size(aTiles));
	}
	if(PopupInTeam(pGameClient, m_ClientId))
	{
		// what the team scoreboard counted since you joined your team
		Y += CARD_GAP;
		const CTeamScoreboard &Board = pGameClient->m_TeamScoreboard;
		Label(X, Y, Width, CARD_SECTION - 3.0f, Localize("Team stats"), 10.0f, ColorRGBA(0.8f, 0.7f, 1.0f, 1.0f));
		Label(X, Y, Width, CARD_SECTION - 3.0f, Localize("since you joined your team"), 8.0f, ColorRGBA(1.0f, 1.0f, 1.0f, 0.4f), TEXTALIGN_MR);
		Y += CARD_SECTION;
		const int Saves = Board.Saves(m_ClientId), Deaths = Board.Deaths(m_ClientId);
		char aRatio[16];
		if(Deaths > 0)
			str_format(aRatio, sizeof(aRatio), "%.1f", Saves / (float)Deaths);
		else
			str_copy(aRatio, Saves > 0 ? "∞" : "–");
		const STile aTiles[] = {
			{Localize("Freezes"), Board.Freezes(m_ClientId), nullptr, ColorRGBA(0.5f, 0.75f, 1.0f, 1.0f)},
			{Localize("Saves"), Saves, nullptr, ColorRGBA(0.45f, 0.9f, 0.55f, 1.0f)},
			{Localize("Deaths"), Deaths, nullptr, ColorRGBA(1.0f, 0.45f, 0.45f, 1.0f)},
			{Localize("Saves/death"), 0, aRatio, ColorRGBA(1.0f, 0.8f, 0.35f, 1.0f)},
		};
		DrawTiles(aTiles, std::size(aTiles));
	}

	if(pCard && pCard->m_Private)
	{
		Label(X, Y + CARD_GAP, Width, 12.0f, Localize("Private profile"), 9.5f, ColorRGBA(1.0f, 1.0f, 1.0f, 0.45f));
		return;
	}
	if(!pCard)
		return;

	const float Bio = CardBioHeight(pGameClient, *pCard);
	if(Bio > 0.0f)
	{
		Y += 6.0f;
		CUIRect BioRect = {X, Y, Width, Bio};
		SLabelProperties Props;
		Props.m_MaxWidth = Width;
		pTextRender->TextColor(1.0f, 1.0f, 1.0f, 0.9f);
		pUi->DoLabel(&BioRect, pCard->m_Bio.c_str(), CARD_BIO_FONT, TEXTALIGN_TL, Props);
		pTextRender->TextColor(pTextRender->DefaultTextColor());
		Y += Bio;
	}
	if(pCard->m_vConnections.empty())
		return;

	Y += 6.0f;
	CUIRect Line = {X, Y - 3.0f, Width, 1.0f};
	Line.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.08f), IGraphics::CORNER_NONE, 0.0f);
	Label(X, Y, Width, 12.0f, Localize("Connections"), 9.0f, ColorRGBA(1.0f, 1.0f, 1.0f, 0.55f));
	Y += 12.0f;
	for(size_t i = 0; i < pCard->m_vConnections.size() && i < std::size(m_aConnectionButtons); i++)
	{
		const SSocialConnection &Connection = pCard->m_vConnections[i];
		const SSocialKind *pKind = CecenSocial::FindKind(Connection.m_Kind);
		CUIRect Row = {X - 3.0f, Y, Width + 6.0f, CARD_ROW - 2.0f};
		const bool Hovered = pUi->HotItem() == &m_aConnectionButtons[i];
		if(Hovered)
			Row.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.07f), IGraphics::CORNER_ALL, 4.0f);
		const float LogoSize = 14.0f;
		const IGraphics::CTextureHandle Logo = CecenSocial::KindLogo(pGraphics, *pKind);
		if(Logo.IsValid())
			DrawTexture(Logo, X, Row.y + (Row.h - LogoSize) / 2.0f, LogoSize, 1.0f);
		const char *pName = Connection.m_Display.empty() ? Connection.m_Value.c_str() : Connection.m_Display.c_str();
		const float TextX = X + LogoSize + 6.0f;
		const float MaxTextWidth = Width - LogoSize - 6.0f - 14.0f;
		const float TextWidth = std::min(MaxTextWidth, pTextRender->TextWidth(10.5f, pName));
		Label(TextX, Row.y, MaxTextWidth, Row.h, pName, 10.5f, ColorRGBA(1.0f, 1.0f, 1.0f, Hovered ? 1.0f : 0.9f));
		CUIRect Arrow = {TextX + TextWidth + 4.0f, Row.y, 10.0f, Row.h};
		pTextRender->SetFontPreset(EFontPreset::ICON_FONT);
		pTextRender->SetRenderFlags(ETextRenderFlags::TEXT_RENDER_FLAG_ONLY_ADVANCE_WIDTH | ETextRenderFlags::TEXT_RENDER_FLAG_NO_X_BEARING | ETextRenderFlags::TEXT_RENDER_FLAG_NO_Y_BEARING);
		pTextRender->TextColor(1.0f, 1.0f, 1.0f, Hovered ? 0.9f : 0.45f);
		pUi->DoLabel(&Arrow, FontIcon::ARROW_UP_RIGHT_FROM_SQUARE, 7.0f, TEXTALIGN_ML);
		pTextRender->TextColor(pTextRender->DefaultTextColor());
		pTextRender->SetRenderFlags(0);
		pTextRender->SetFontPreset(EFontPreset::DEFAULT_FONT);
		if(pUi->DoButtonLogic(&m_aConnectionButtons[i], 0, &Row, BUTTONFLAG_LEFT) && (str_startswith(Connection.m_Url.c_str(), "https://") || str_startswith(Connection.m_Url.c_str(), "http://")))
			pScoreboard->Client()->ViewLink(Connection.m_Url.c_str());
		Y += CARD_ROW;
	}
}
// 667client

static void EscapeConsoleString(char *pBuf, int BufSize, const char *pPrefix, const char *pText, const char *pSuffix)
{
	str_copy(pBuf, pPrefix, BufSize);
	char *pDst = pBuf + str_length(pBuf);
	str_escape(&pDst, pText, pBuf + BufSize);
	str_append(pBuf, pSuffix, BufSize);
}

CUi::EPopupMenuFunctionResult CScoreboard::CScoreboardPopupContext::Render(void *pContext, CUIRect View, bool Active)
{
	CScoreboardPopupContext *pPopupContext = static_cast<CScoreboardPopupContext *>(pContext);
	CScoreboard *pScoreboard = pPopupContext->m_pScoreboard;
	CUi *pUi = pPopupContext->m_pScoreboard->Ui();
	CGameClient *pGameClient = pScoreboard->GameClient();
	IConsole *pConsole = pScoreboard->Console();

	CGameClient::CClientData &Client = pGameClient->m_aClients[pPopupContext->m_ClientId];

	if(!Client.m_Active)
		return CUi::POPUP_CLOSE_CURRENT;

	// 667client
	const float WantedHeight = Height(pGameClient, pPopupContext->m_IsLocal, pPopupContext->m_IsSpectating, pPopupContext->m_ClientId);
	if(std::abs(WantedHeight - pPopupContext->m_LastHeight) > 0.5f)
	{
		pPopupContext->m_LastHeight = WantedHeight;
		pUi->SetPopupMenuHeight(pPopupContext, WantedHeight);
	}
	CUIRect CardRect;
	View.HSplitTop(CardHeaderHeight(), &CardRect, &View);
	pPopupContext->RenderCard(CardRect);

	View.Margin(POPUP_MARGIN, &View);

	CUIRect Container, Action;

	auto SayNamed = [&](const char *pCommand) {
		char aEscapedCommand[2 * MAX_NAME_LENGTH + 64];
		str_format(aEscapedCommand, sizeof(aEscapedCommand), "say %s \"", pCommand);
		char *pDst = aEscapedCommand + str_length(aEscapedCommand);
		str_escape(&pDst, Client.m_aName, aEscapedCommand + sizeof(aEscapedCommand));
		str_append(aEscapedCommand, "\"");
		pConsole->ExecuteLine(aEscapedCommand, IConsole::CLIENT_ID_UNSPECIFIED);
	};

	// 667client
	if(!pPopupContext->m_IsLocal)
	{
		const int ActionCorners = IGraphics::CORNER_ALL;
		const float Gap = 4.0f;
		const int NumIcons = 8;
		const float RowWidth = NumIcons * POPUP_ACTION_SIZE + (NumIcons - 1) * Gap;
		View.HSplitTop(POPUP_ITEM_SPACING * 2, nullptr, &View);
		View.HSplitTop(POPUP_ACTION_SIZE, &Container, &View);
		Container.VSplitLeft(std::max(0.0f, (Container.w - RowWidth) / 2.0f), nullptr, &Container);
		// each action has its own color, stronger when hovered or on
		auto &&Tint = [&](ColorRGBA Color, const CButtonContainer *pButton, bool On) {
			return Color.WithAlpha(On ? 0.6f : (pUi->HotItem() == pButton ? 0.5f : 0.28f));
		};
		auto &&NextAction = [&]() {
			Container.VSplitLeft(POPUP_ACTION_SIZE, &Action, &Container);
			Container.VSplitLeft(Gap, nullptr, &Container);
		};

		NextAction();
		ColorRGBA FriendActionColor = Client.m_Friend ? ColorRGBA(0.95f, 0.3f, 0.3f, 0.85f * pUi->ButtonColorMul(&pPopupContext->m_FriendAction)) :
								ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f * pUi->ButtonColorMul(&pPopupContext->m_FriendAction));
		const char *pFriendActionIcon = pUi->HotItem() == &pPopupContext->m_FriendAction && Client.m_Friend ? FontIcon::HEART_CRACK : FontIcon::HEART;
		if(pUi->DoButton_FontIcon(&pPopupContext->m_FriendAction, pFriendActionIcon, Client.m_Friend, &Action, BUTTONFLAG_LEFT, ActionCorners, true, FriendActionColor))
		{
			if(Client.m_Friend)
				pGameClient->Friends()->RemoveFriend(Client.m_aName, Client.m_aClan);
			else
				pGameClient->Friends()->AddFriend(Client.m_aName, Client.m_aClan);
		}
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_FriendAction, &Action, Client.m_Friend ? Localize("Remove friend") : Localize("Add friend"));

		NextAction();
		if(pUi->DoButton_FontIcon(&pPopupContext->m_MuteAction, FontIcon::BAN, Client.m_ChatIgnore, &Action, BUTTONFLAG_LEFT, ActionCorners))
			Client.m_ChatIgnore ^= 1;
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_MuteAction, &Action, Client.m_ChatIgnore ? Localize("Unmute") : Localize("Mute"));

		NextAction();
		const char *pEmoticonActionIcon = Client.m_EmoticonIgnore ? FontIcon::COMMENT_SLASH : FontIcon::COMMENT;
		if(pUi->DoButton_FontIcon(&pPopupContext->m_EmoticonAction, pEmoticonActionIcon, Client.m_EmoticonIgnore, &Action, BUTTONFLAG_LEFT, ActionCorners))
			Client.m_EmoticonIgnore ^= 1;
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_EmoticonAction, &Action, Client.m_EmoticonIgnore ? Localize("Unmute emoticons") : Localize("Mute emoticons"));

		NextAction();
		const bool IsSpectating = pGameClient->m_Snap.m_SpecInfo.m_Active && pGameClient->m_Snap.m_SpecInfo.m_SpectatorId == pPopupContext->m_ClientId;
		if(pUi->DoButton_FontIcon(&pPopupContext->m_SpectateButton, IsSpectating ? FontIcon::EYE_SLASH : FontIcon::EYE, IsSpectating, &Action, BUTTONFLAG_LEFT, ActionCorners, true, Tint(ColorRGBA(0.6f, 0.45f, 1.0f, 1.0f), &pPopupContext->m_SpectateButton, IsSpectating)))
		{
			if(IsSpectating)
			{
				pGameClient->m_Spectator.Spectate(SPEC_FREEVIEW);
				pConsole->ExecuteLine("say /spec", IConsole::CLIENT_ID_UNSPECIFIED);
			}
			else if(pGameClient->m_Snap.m_SpecInfo.m_Active)
			{
				pGameClient->m_Spectator.Spectate(pPopupContext->m_ClientId);
			}
			else
			{
				char aCommand[2 * MAX_NAME_LENGTH + 32];
				EscapeConsoleString(aCommand, sizeof(aCommand), "say /spec \"", Client.m_aName, "\"");
				pConsole->ExecuteLine(aCommand, IConsole::CLIENT_ID_UNSPECIFIED);
			}
		}
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_SpectateButton, &Action, IsSpectating ? Localize("Stop spectating") : Localize("Spectate"));

		NextAction();
		const CWarDataCache &WarData = pGameClient->m_WarList.GetWarData(pPopupContext->m_ClientId);
		const bool IsInTeamList = WarData.m_WarGroupMatches.size() > 2 && WarData.m_WarGroupMatches[2];
		const bool TeamHot = pUi->HotItem() == &pPopupContext->m_TeamAction;
		ColorRGBA TeamActionColor = TeamHot ? (IsInTeamList ? ColorRGBA(1.0f, 0.42f, 0.42f, 0.8f * pUi->ButtonColorMul(&pPopupContext->m_TeamAction)) : ColorRGBA(0.53f, 0.78f, 0.53f, 0.8f * pUi->ButtonColorMul(&pPopupContext->m_TeamAction))) : (IsInTeamList ? ColorRGBA(0.53f, 0.78f, 0.53f, 0.8f) : ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f));
		if(pUi->DoButton_FontIcon(&pPopupContext->m_TeamAction, FontIcon::ICON_USERS, IsInTeamList, &Action, BUTTONFLAG_LEFT, ActionCorners, true, TeamActionColor))
		{
			if(IsInTeamList)
				pGameClient->m_WarList.RemoveWarEntryInGame(2, Client.m_aName, false);
			else
				pGameClient->m_WarList.AddWarEntryInGame(2, Client.m_aName, "", false);
		}
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_TeamAction, &Action, IsInTeamList ? Localize("Remove from teammates") : Localize("Add to teammates"));

		NextAction();
		if(pUi->DoButton_FontIcon(&pPopupContext->m_aQuickActions[0], FontIcon::PAPER_PLANE, 0, &Action, BUTTONFLAG_LEFT, ActionCorners, true, Tint(ColorRGBA(0.35f, 0.65f, 1.0f, 1.0f), &pPopupContext->m_aQuickActions[0], false)))
		{
			char aCommand[256];
			EscapeConsoleString(aCommand, sizeof(aCommand), "chat all \"/w ", Client.m_aName, " \"");
			pConsole->ExecuteLine(aCommand, IConsole::CLIENT_ID_UNSPECIFIED);
			return CUi::POPUP_CLOSE_CURRENT;
		}
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_aQuickActions[0], &Action, Localize("Whisper"));

		NextAction();
		if(pUi->DoButton_FontIcon(&pPopupContext->m_aQuickActions[1], FontIcon::SHIRT, 0, &Action, BUTTONFLAG_LEFT, ActionCorners, true, Tint(ColorRGBA(1.0f, 0.75f, 0.3f, 1.0f), &pPopupContext->m_aQuickActions[1], false)))
			pGameClient->m_SixClient.CopyPlayerSkin(pPopupContext->m_ClientId);
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_aQuickActions[1], &Action, Localize("Copy Skin"));

		NextAction();
		const bool HooklineHidden = pGameClient->m_SixClient.IsHooklineHidden(Client.m_aName);
		if(pUi->DoButton_FontIcon(&pPopupContext->m_HooklineAction, HooklineHidden ? FontIcon::XMARK : FontIcon::SLASH, HooklineHidden, &Action, BUTTONFLAG_LEFT, ActionCorners))
			pGameClient->m_SixClient.SetHooklineHidden(Client.m_aName, !HooklineHidden);
		pGameClient->Ui()->DoToolTip(&pPopupContext->m_HooklineAction, &Action, HooklineHidden ? Localize("Show hookline") : Localize("Hide hookline"));
	}
	View.HSplitTop(POPUP_ITEM_SPACING * 2, nullptr, &View);

	// 667client
	{
		CUIRect Details;
		View.HSplitTop(CardDetailsHeight(pGameClient, pPopupContext->m_ClientId), &Details, &View);
		pPopupContext->RenderCardDetails(Details);
	}
	const CClientIndicator::SMusic *pMusic = pGameClient->m_ClientIndicator.MusicInGame(pPopupContext->m_ClientId);
	if(!pPopupContext->m_IsLocal && pMusic)
	{
		char aSong[256];
		CClientIndicator::FormatSong(*pMusic, aSong, sizeof(aSong));
		View.HSplitTop(POPUP_ITEM_SPACING * 2, nullptr, &View);
		View.HSplitTop(POPUP_BUTTON_SIZE, &Container, &View);
		CUIRect Icon, Song;
		Container.VSplitLeft(Container.h, &Icon, &Song);
		Song.VSplitLeft(3.0f, nullptr, &Song);
		pGameClient->m_ClientIndicator.RenderSpotifyIcon(Icon.x + 1.0f, Icon.y + 1.0f, Icon.h - 2.0f);
		SLabelProperties SongProps;
		SongProps.m_MaxWidth = Song.w;
		SongProps.m_EllipsisAtEnd = true;
		pUi->DoLabel(&Song, aSong, POPUP_BUTTON_FONT, TEXTALIGN_ML, SongProps);

		View.HSplitTop(POPUP_ITEM_SPACING * 2, nullptr, &View);
		View.HSplitTop(POPUP_BUTTON_SIZE, &Container, &View);
		const bool Listening = pGameClient->m_ClientIndicator.IsListeningTo(Client.m_aName);
		const char *pLabel = !pMusic->Joinable() ? Localize("Can't listen along (no track link)") : (Listening ? Localize("Stop listening along") : Localize("Listen along"));
		const ColorRGBA ListenColor = pUi->HotItem() == &pPopupContext->m_ListenButton ? ColorRGBA(0.16f, 0.72f, 0.36f, 0.85f) : ColorRGBA(0.12f, 0.6f, 0.3f, pMusic->Joinable() ? 0.8f : 0.35f);
		if(pUi->DoButton_PopupMenu(&pPopupContext->m_ListenButton, pLabel, &Container, POPUP_BUTTON_FONT, TEXTALIGN_MC, 0.0f, false, true, ListenColor) && pMusic->Joinable())
			pGameClient->m_ClientIndicator.ToggleListening(Client.m_aName);
	}
	// 667client

	const int LocalId = pGameClient->m_aLocalIds[g_Config.m_ClDummy];
	const int LocalTeam = LocalId >= 0 ? pGameClient->m_Teams.Team(LocalId) : TEAM_FLOCK;
	const int TargetTeam = pGameClient->m_Teams.Team(pPopupContext->m_ClientId);
	const bool LocalInTeam = LocalTeam != TEAM_FLOCK && LocalTeam != TEAM_SUPER;
	const bool TargetInTeam = TargetTeam != TEAM_FLOCK && TargetTeam != TEAM_SUPER;
	const bool LocalIsTarget = LocalId == pPopupContext->m_ClientId;
	if(LocalInTeam || TargetInTeam)
	{
		View.HSplitTop(POPUP_ITEM_SPACING * 4, nullptr, &View);
		auto AddTeamButton = [&](CButtonContainer *pButton, const char *pLabel, auto &&OnClick) {
			View.HSplitTop(POPUP_ITEM_SPACING * 2, nullptr, &View);
			View.HSplitTop(POPUP_BUTTON_SIZE, &Container, &View);
			const ColorRGBA ButtonColor = pUi->HotItem() == pButton ? ColorRGBA(0.31f, 0.52f, 0.78f, 0.8f) : ColorRGBA(0.32f, 0.32f, 0.72f, 0.8f);
			if(pUi->DoButton_PopupMenu(pButton, pLabel, &Container, POPUP_BUTTON_FONT, TEXTALIGN_MC, 0.0f, false, true, ButtonColor))
				OnClick();
		};

		if(LocalInTeam && LocalTeam == TargetTeam)
			AddTeamButton(&pPopupContext->m_TeamExitButton, Localize("Exit"), [&]() { pConsole->ExecuteLine("say /team 0", IConsole::CLIENT_ID_UNSPECIFIED); });
		if(TargetInTeam && LocalTeam != TargetTeam)
		{
			AddTeamButton(&pPopupContext->m_TeamJoinButton, Localize("Join"), [&]() {
				char aCmd[64];
				str_format(aCmd, sizeof(aCmd), "say /team %d", TargetTeam);
				pConsole->ExecuteLine(aCmd, IConsole::CLIENT_ID_UNSPECIFIED);
			});
		}
		if(LocalInTeam && TargetTeam != LocalTeam)
			AddTeamButton(&pPopupContext->m_TeamInviteButton, Localize("Invite"), [&]() { SayNamed("/invite"); });
		if(!LocalIsTarget && LocalInTeam && TargetTeam == LocalTeam)
			AddTeamButton(&pPopupContext->m_TeamKickButton, Localize("Kick"), [&]() { pGameClient->m_Voting.CallvoteKick(pPopupContext->m_ClientId, ""); });
		if(LocalInTeam && LocalTeam == TargetTeam)
			AddTeamButton(&pPopupContext->m_TeamLockButton, Localize("Lock"), [&]() { pConsole->ExecuteLine("say /lock", IConsole::CLIENT_ID_UNSPECIFIED); });
	}

	return CUi::POPUP_KEEP_OPEN;
}

CUi::EPopupMenuFunctionResult CScoreboard::CMapTitlePopupContext::Render(void *pContext, CUIRect View, bool Active)
{
	CMapTitlePopupContext *pPopupContext = static_cast<CMapTitlePopupContext *>(pContext);
	CScoreboard *pScoreboard = pPopupContext->m_pScoreboard;

	pScoreboard->TextRender()->Text(View.x, View.y, pPopupContext->m_FontSize, pScoreboard->GameClient()->m_aMapDescription, View.w);

	return CUi::POPUP_KEEP_OPEN;
}
