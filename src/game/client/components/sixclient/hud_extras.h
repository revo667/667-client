#ifndef GAME_CLIENT_COMPONENTS_SIXCLIENT_HUD_EXTRAS_H
#define GAME_CLIENT_COMPONENTS_SIXCLIENT_HUD_EXTRAS_H

#include <base/vmath.h>

#include <engine/shared/protocol.h>

class CGameClient;
class IClient;
class IGraphics;
class ITextRender;

namespace HudExtras
{
bool HasPlayerBelowOnSameX(CGameClient *pGameClient, int ClientId, const vec2 &PosBlocks);
int GetCheckpointId(CGameClient *pGameClient);

class SSpectatorCountState
{
public:
	static constexpr int MAX_VISIBLE_SPECTATORS = 5;

	struct SEntry
	{
		int m_ClientId = -1;
		char m_aName[MAX_NAME_LENGTH] = {};
	};

	int m_Count = 0;
	char m_aCountBuf[16] = {};
	SEntry m_aEntries[MAX_VISIBLE_SPECTATORS] = {};
	int m_NumEntries = 0;
	int m_OverflowCount = 0;
	char m_aOverflowBuf[16] = {};
};

bool GetSpectatorCountState(CGameClient *pGameClient, IClient *pClient, int &LastSpectatorCountTick, SSpectatorCountState &State, bool ForcePreview);
}

#endif
