#ifndef GAME_CLIENT_COMPONENTS_SIXCLIENT_SETTINGS_COLUMNS_H
#define GAME_CLIENT_COMPONENTS_SIXCLIENT_SETTINGS_COLUMNS_H

#include <engine/shared/config.h>

#include <game/client/ui_rect.h>

// 667client: the Cecen Client settings pages stack their blocks top to bottom in one wide column;
// sc_settings_columns 2 brings back two columns of blocks side by side
namespace SixClientSettingsColumns
{
	inline bool SingleColumn()
	{
		return g_Config.m_ScSettingsColumns <= 1;
	}

	// splits a page like VSplitMid; with one column the left view is the whole page, keeping the
	// right margin the right view would have had, and the right view is empty
	inline void Split(const CUIRect &MainView, CUIRect *pLeft, CUIRect *pRight, float Spacing, float RightMargin = 5.0f)
	{
		if(!SingleColumn())
		{
			MainView.VSplitMid(pLeft, pRight, Spacing);
			return;
		}
		MainView.VSplitRight(RightMargin, pLeft, nullptr);
		*pRight = MainView;
		pRight->x = MainView.x + MainView.w;
		pRight->w = 0.0f;
	}
}

#endif
