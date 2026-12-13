#ifndef GAME_CLIENT_COMPONENTS_SIXCLIENT_SETTINGS_COLUMNS_H
#define GAME_CLIENT_COMPONENTS_SIXCLIENT_SETTINGS_COLUMNS_H

#include <engine/shared/config.h>

#include <game/client/ui_rect.h>

#include <algorithm>

// 667client: the Cecen Client settings pages stack their blocks top to bottom in one wide column;
// sc_settings_columns 2 brings back two columns of blocks side by side
namespace SixClientSettingsColumns
{
	inline bool &NarrowSingleColumn()
	{
		static bool s_Narrow = false;
		return s_Narrow;
	}

	inline bool SingleColumn()
	{
		return g_Config.m_ScSettingsColumns <= 1 || NarrowSingleColumn();
	}

	enum
	{
		BLOCK_STYLE_SIDE = 0, // the title of a block on its left, the settings in a card
		BLOCK_STYLE_LAYERED, // the title on top, the settings in a darker card inside the block
	};

	inline int BlockStyle()
	{
		return std::clamp(g_Config.m_ScSettingsBlockStyle, 0, 1);
	}

	// the strip left of the blocks that holds their titles with side titles in one column; set by
	// Split while the settings pages draw
	struct STitleGutter
	{
		bool m_Allowed = false;
		bool m_Active = false;
		float m_X = 0.0f;
		float m_W = 0.0f;
	};

	inline STitleGutter &TitleGutter()
	{
		static STitleGutter s_Gutter;
		return s_Gutter;
	}

	// Shared compact row height for Cecen and TClient settings pages.
	inline float RowHeight()
	{
		return 19.0f;
	}

	// how far a block's title row and the margin under it reach into its padded background
	inline float BlockHeaderHeight()
	{
		return RowHeight() + 3.0f;
	}

	// splits a page like VSplitMid; with one column the left view is the whole page, keeping the
	// right margin the right view would have had, and the right view is empty
	inline void Split(const CUIRect &MainView, CUIRect *pLeft, CUIRect *pRight, float Spacing, float RightMargin = 5.0f)
	{
		NarrowSingleColumn() = MainView.w < 540.0f;
		if(!SingleColumn())
		{
			MainView.VSplitMid(pLeft, pRight, Spacing);
			return;
		}
		MainView.VSplitRight(RightMargin, pLeft, nullptr);
		STitleGutter &Gutter = TitleGutter();
		if(Gutter.m_Allowed && BlockStyle() == BLOCK_STYLE_SIDE && MainView.w >= 480.0f)
		{
			const float Width = std::clamp(MainView.w * 0.26f, 150.0f, 200.0f);
			Gutter.m_Active = true;
			Gutter.m_X = MainView.x + 4.0f;
			Gutter.m_W = Width - 20.0f;
			pLeft->VSplitLeft(Width, nullptr, pLeft);
		}
		*pRight = MainView;
		pRight->x = MainView.x + MainView.w;
		pRight->w = 0.0f;
	}
}

#endif
