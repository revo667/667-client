/* Copyright (c) 2026 667.wtf (revo667) - Cecen Client. All rights reserved.
 * Using this code needs written permission: https://discord.gg/667, contact@revo667.com
 * CC-bf6009b1 */

#include "team_scoreboard.h"

#include <base/color.h>
#include <base/math.h>
#include <base/str.h>
#include <base/vmath.h>

#include <engine/client.h>
#include <engine/graphics.h>
#include <engine/shared/config.h>
#include <engine/textrender.h>

#include <generated/protocol.h>

#include <game/teamscore.h>

#include <game/client/animstate.h>
#include <game/client/gameclient.h>
#include <game/client/render.h>

#include <algorithm>

namespace {
constexpr int SAVE_HAMMER_WINDOW = 12;
constexpr float SAVE_HAMMER_RANGE = 64.0f;
constexpr int FREEZE_DEBOUNCE_TICKS = 5;
constexpr int SAVE_HELPER_WINDOW_SECONDS = 5;

constexpr const char *ICON_SNOWFLAKE = "";
constexpr const char *ICON_HAMMER = "";
constexpr const char *ICON_SKULL = "";
constexpr const char *ICON_HEART = "";

const ColorRGBA COLOR_FREEZE(0.36f, 0.84f, 1.0f, 1.0f);
const ColorRGBA COLOR_SAVE(0.42f, 1.0f, 0.42f, 1.0f);
const ColorRGBA COLOR_DEATH(1.0f, 0.42f, 0.5f, 1.0f);
const ColorRGBA COLOR_HEADER(0.68f, 0.68f, 0.74f, 1.0f);
const ColorRGBA COLOR_LOCAL_BAR(0.62f, 0.42f, 1.0f, 1.0f);
const ColorRGBA COLOR_FRIEND(1.0f, 0.32f, 0.38f, 1.0f);
} // namespace

bool CTeamScoreboard::IsFrozen(int ClientId, int CurTick) const
{
	const CGameClient::CClientData &Client = GameClient()->m_aClients[ClientId];
	return Client.m_DeepFrozen || Client.m_LiveFrozen || (Client.m_FreezeEnd != 0 && Client.m_FreezeEnd > CurTick);
}

bool CTeamScoreboard::JustHammered(int ClientId, int CurTick) const
{
	const auto Recent = [CurTick](const CNetObj_Character &Character) {
		if(Character.m_Weapon != WEAPON_HAMMER || Character.m_AttackTick <= 0)
			return false;
		const int Age = CurTick - Character.m_AttackTick;
		return Age >= -2 && Age <= SAVE_HAMMER_WINDOW;
	};
	// The render state is only updated after the snapshot, and a hit unfreezes at
	// once, so the snapshot that brings the hit is often the one that ends the freeze.
	return Recent(GameClient()->m_Snap.m_aCharacters[ClientId].m_Cur) || Recent(GameClient()->m_aClients[ClientId].m_RenderCur);
}

int CTeamScoreboard::LocalTeam() const
{
	const int LocalId = GameClient()->m_Snap.m_LocalClientId;
	if(LocalId < 0 || LocalId >= MAX_CLIENTS)
		return -1;
	return GameClient()->m_Teams.Team(LocalId);
}

int CTeamScoreboard::CreditNearestHammerer(int VictimId, int CurTick) const
{
	const int Team = GameClient()->m_Teams.Team(VictimId);
	const vec2 VictimPos = GameClient()->m_aClients[VictimId].m_RenderPos;
	const CNetObj_Character &VictimPrev = GameClient()->m_Snap.m_aCharacters[VictimId].m_Prev;

	int Best = -1;
	float BestDist = SAVE_HAMMER_RANGE;
	for(int i = 0; i < MAX_CLIENTS; i++)
	{
		if(i == VictimId || !GameClient()->m_Snap.m_aCharacters[i].m_Active)
			continue;
		if(GameClient()->m_Teams.Team(i) != Team)
			continue;
		if(!JustHammered(i, CurTick))
			continue;
		// The hit pushes the victim away, so a hit near the hammer's reach is only
		// in range in the snapshot before it.
		const CNetObj_Character &Prev = GameClient()->m_Snap.m_aCharacters[i].m_Prev;
		const float Dist = std::min(distance(VictimPos, GameClient()->m_aClients[i].m_RenderPos),
			distance(vec2(VictimPrev.m_X, VictimPrev.m_Y), vec2(Prev.m_X, Prev.m_Y)));
		if(Dist <= BestDist)
		{
			BestDist = Dist;
			Best = i;
		}
	}
	return Best;
}

int CTeamScoreboard::FindHooker(int VictimId) const
{
	const int Team = GameClient()->m_Teams.Team(VictimId);
	for(int i = 0; i < MAX_CLIENTS; i++)
	{
		if(i == VictimId || !GameClient()->m_Snap.m_aCharacters[i].m_Active)
			continue;
		if(GameClient()->m_Teams.Team(i) != Team)
			continue;
		if(GameClient()->m_Snap.m_aCharacters[i].m_Cur.m_HookedPlayer == VictimId)
			return i;
	}
	return -1;
}

// Judged once, in the snapshot that brings the hit, from where both tees were in
// the snapshot before it: the hit pushes the victim away, and later positions can
// put the freeze it left between the two.
bool CTeamScoreboard::HammeredThroughFreeze(int HelperId, int VictimId) const
{
	const auto &Helper = GameClient()->m_Snap.m_aCharacters[HelperId];
	const auto &Victim = GameClient()->m_Snap.m_aCharacters[VictimId];
	if(!Helper.m_Active || !Victim.m_Active || Helper.m_Cur.m_Weapon != WEAPON_HAMMER || Helper.m_Cur.m_AttackTick == Helper.m_Prev.m_AttackTick)
		return false;
	return GameClient()->m_CecenStats.IsAled(vec2(Helper.m_Prev.m_X, Helper.m_Prev.m_Y), vec2(Victim.m_Prev.m_X, Victim.m_Prev.m_Y));
}

void CTeamScoreboard::ResetStats()
{
	for(SPlayerState &State : m_aState)
		State = SPlayerState();
}

void CTeamScoreboard::OnReset()
{
	ResetStats();
	for(STrackState &Track : m_aTrack)
		Track = STrackState();
	m_LastLocalTeam = -1;
}

void CTeamScoreboard::OnNewSnapshot()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	const int CurTick = Client()->GameTick(g_Config.m_ClDummy);

	const int LocalTeamId = LocalTeam();
	if(LocalTeamId != m_LastLocalTeam)
	{
		m_LastLocalTeam = LocalTeamId;
		ResetStats();
	}

	for(int i = 0; i < MAX_CLIENTS; i++)
	{
		const bool Active = GameClient()->m_Snap.m_aCharacters[i].m_Active;
		const bool Frozen = Active && IsFrozen(i, CurTick);

		STrackState &Track = m_aTrack[i];
		if(Frozen && !Track.m_WasFrozen)
		{
			if(Track.m_LastFrozenTick < 0 || CurTick - Track.m_LastFrozenTick > FREEZE_DEBOUNCE_TICKS)
			{
				m_aState[i].m_Freezes++;
				Track.m_Helper = -1;
				Track.m_HelperTick = -1;
				Track.m_HelperAled = false;
			}
		}

		if(Frozen || (Track.m_WasFrozen && Active))
		{
			int Helper = CreditNearestHammerer(i, CurTick);
			const bool Hammered = Helper >= 0;
			if(Helper < 0 && Frozen)
				Helper = FindHooker(i);
			if(Helper >= 0)
			{
				if(Helper != Track.m_Helper)
					Track.m_HelperAled = false;
				if(Hammered && HammeredThroughFreeze(Helper, i))
					Track.m_HelperAled = true;
				Track.m_Helper = Helper;
				Track.m_HelperTick = CurTick;
			}
		}

		if(Track.m_WasFrozen && !Frozen && Active)
		{
			const int Saver = Track.m_Helper;
			if(Saver >= 0 && Saver != i && CurTick - Track.m_HelperTick <= SAVE_HELPER_WINDOW_SECONDS * Client()->GameTickSpeed() &&
				GameClient()->m_Teams.Team(Saver) == GameClient()->m_Teams.Team(i))
			{
				m_aState[Saver].m_Saves++;
				GameClient()->m_CecenStats.OnPlayerSaved(Saver, Track.m_HelperAled);
			}
			Track.m_Helper = -1;
			Track.m_HelperTick = -1;
			Track.m_HelperAled = false;
		}
		else if(!Active)
		{
			Track.m_Helper = -1;
			Track.m_HelperTick = -1;
			Track.m_HelperAled = false;
		}
		if(Frozen)
			Track.m_LastFrozenTick = CurTick;
		Track.m_WasFrozen = Frozen;
	}
}

void CTeamScoreboard::OnMessage(int MsgType, void *pRawMsg)
{
	if(MsgType != NETMSGTYPE_SV_KILLMSG)
		return;

	const CNetMsg_Sv_KillMsg *pMsg = (const CNetMsg_Sv_KillMsg *)pRawMsg;
	if(pMsg->m_Victim >= 0 && pMsg->m_Victim < MAX_CLIENTS)
		m_aState[pMsg->m_Victim].m_Deaths++;
}

void CTeamScoreboard::OnRender()
{
	if(!g_Config.m_ScTeamScoreboard)
		return;
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	const int LocalTeamId = LocalTeam();
	if(LocalTeamId < 0 || LocalTeamId >= TEAM_SUPER)
		return;
	if(g_Config.m_ScTeamScoreboardOnlyInTeam && LocalTeamId <= TEAM_FLOCK)
		return;

	int aRows[MAX_CLIENTS];
	int Num = 0;
	for(int i = 0; i < MAX_CLIENTS; i++)
	{
		if(!GameClient()->m_Snap.m_apPlayerInfos[i])
			continue;
		if(GameClient()->m_Teams.Team(i) != LocalTeamId)
			continue;
		aRows[Num++] = i;
	}
	if(Num == 0)
		return;

	std::sort(aRows, aRows + Num, [this](int a, int b) {
		const SPlayerState &A = m_aState[a];
		const SPlayerState &B = m_aState[b];
		if(A.m_Saves != B.m_Saves)
			return A.m_Saves > B.m_Saves;
		if(A.m_Freezes != B.m_Freezes)
			return A.m_Freezes < B.m_Freezes;
		return a < b;
	});

	const int LocalId = GameClient()->m_Snap.m_LocalClientId;
	const float Scale = std::clamp(g_Config.m_ScTeamScoreboardSize, 50, 300) / 100.0f;

	const float Width = 300.0f * Graphics()->ScreenAspect();
	const float Height = 300.0f;
	const CScreenRect PreviousScreen = Graphics()->GetScreen();
	Graphics()->MapScreenToSize(Width, Height);

	const float Pad = 3.0f * Scale;
	const float RowH = 10.0f * Scale;
	const float FontSize = 6.0f * Scale;
	const float HeadSize = 5.5f * Scale;
	const float IconSize = 6.0f * Scale;
	const float TeeSize = RowH * 1.05f;
	const float AccentW = 1.5f * Scale;
	const float NameW = 48.0f * Scale;
	const float ColW = 14.0f * Scale;
	const int NumCols = 3;

	const float StartX = 0.0f;
	const float StartY = std::clamp((float)g_Config.m_ScTeamScoreboardY, 0.0f, Height - RowH * 2.0f);
	const float TeeX = StartX + Pad + AccentW + TeeSize * 0.5f;
	const float NameX = StartX + Pad + AccentW + TeeSize + 1.5f * Scale;
	const float ColStart = NameX + NameW;
	const float PanelW = ColStart + NumCols * ColW + Pad - StartX;
	const float PanelH = Pad + RowH + Num * RowH + Pad;

	const int Corners = StartY <= 0.0f ? IGraphics::CORNER_BR : IGraphics::CORNER_R;
	Graphics()->DrawRect(StartX, StartY, PanelW, PanelH, ColorRGBA(0.04f, 0.04f, 0.06f, 0.72f), Corners, 4.0f * Scale);

	const auto ColCenter = [&](int Col) { return ColStart + ColW * (Col + 0.5f); };

	float y = StartY + Pad;
	m_HeaderLabel.Update(TextRender(), "Player", HeadSize);
	m_HeaderLabel.Render(TextRender(), vec2(StartX + Pad + AccentW, y + (RowH - HeadSize) * 0.5f), COLOR_HEADER);

	const char *apIcons[NumCols] = {ICON_SNOWFLAKE, ICON_HAMMER, ICON_SKULL};
	const ColorRGBA aColors[NumCols] = {COLOR_FREEZE, COLOR_SAVE, COLOR_DEATH};
	TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
	for(int c = 0; c < NumCols; c++)
	{
		m_aHeaderIcons[c].Update(TextRender(), apIcons[c], IconSize);
		m_aHeaderIcons[c].Render(TextRender(), vec2(ColCenter(c) - m_aHeaderIcons[c].Width() * 0.5f, y + (RowH - IconSize) * 0.5f), aColors[c]);
	}
	const float HeartSize = FontSize * 0.85f;
	m_Heart.Update(TextRender(), ICON_HEART, HeartSize);
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	y += RowH;

	for(int r = 0; r < Num; r++)
	{
		const int ClientId = aRows[r];
		const SPlayerState &State = m_aState[ClientId];
		const CGameClient::CClientData &Data = GameClient()->m_aClients[ClientId];
		const float TextY = y + (RowH - FontSize) * 0.5f;

		Graphics()->DrawRect(StartX + Pad * 0.5f, y + RowH - 0.35f * Scale, PanelW - Pad, 0.35f * Scale, ColorRGBA(1.0f, 1.0f, 1.0f, 0.06f), IGraphics::CORNER_NONE, 0.0f);
		if(ClientId == LocalId)
			Graphics()->DrawRect(StartX + Pad * 0.5f, y + 1.5f * Scale, AccentW, RowH - 3.0f * Scale, COLOR_LOCAL_BAR, IGraphics::CORNER_ALL, AccentW * 0.5f);

		CTeeRenderInfo TeeInfo = Data.m_RenderInfo;
		TeeInfo.m_Size = TeeSize;
		const CAnimState *pIdleState = CAnimState::GetIdle();
		vec2 OffsetToMid;
		CRenderTools::GetRenderTeeOffsetToRenderedTee(pIdleState, &TeeInfo, OffsetToMid);
		RenderTools()->RenderTee(pIdleState, &TeeInfo, EMOTE_NORMAL, vec2(1.0f, 0.0f), vec2(TeeX, y + RowH * 0.5f + OffsetToMid.y), 1.0f);

		float NameCursor = NameX;
		if(Data.m_Friend)
		{
			m_Heart.Render(TextRender(), vec2(NameCursor, y + (RowH - HeartSize) * 0.5f), COLOR_FRIEND);
			NameCursor += m_Heart.Width() + 1.5f * Scale;
		}

		CCachedText &Name = m_aNames[ClientId];
		Name.Update(TextRender(), Data.m_aName, FontSize, ColStart - NameCursor - 1.5f * Scale, TEXTFLAG_RENDER | TEXTFLAG_STOP_AT_END);
		Name.Render(TextRender(), vec2(NameCursor, TextY), ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

		const int aValues[NumCols] = {State.m_Freezes, State.m_Saves, State.m_Deaths};
		for(int c = 0; c < NumCols; c++)
		{
			char aNum[16];
			str_format(aNum, sizeof(aNum), "%d", aValues[c]);
			CCachedText &Value = m_aaValues[ClientId][c];
			Value.Update(TextRender(), aNum, FontSize);
			Value.Render(TextRender(), vec2(ColCenter(c) - Value.Width() * 0.5f, TextY), aColors[c]);
		}

		y += RowH;
	}

	Graphics()->MapScreen(PreviousScreen);
}

void CTeamScoreboard::ResetTexts()
{
	m_HeaderLabel.Reset(TextRender());
	for(CCachedText &Icon : m_aHeaderIcons)
		Icon.Reset(TextRender());
	m_Heart.Reset(TextRender());
	for(CCachedText &Name : m_aNames)
		Name.Reset(TextRender());
	for(auto &aValues : m_aaValues)
		for(CCachedText &Value : aValues)
			Value.Reset(TextRender());
}

void CTeamScoreboard::OnWindowResize()
{
	ResetTexts();
}

void CTeamScoreboard::OnShutdown()
{
	ResetTexts();
}
