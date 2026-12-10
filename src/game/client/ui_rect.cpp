/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "ui_rect.h"

#include <engine/graphics.h>

#include <algorithm>
#include <cmath>

IGraphics *CUIRect::ms_pGraphics = nullptr;

void CUIRect::HSplitMid(CUIRect *pTop, CUIRect *pBottom, float Spacing) const
{
	CUIRect r = *this;
	const float Cut = r.h / 2;
	const float HalfSpacing = Spacing / 2;

	if(pTop)
	{
		pTop->x = r.x;
		pTop->y = r.y;
		pTop->w = r.w;
		pTop->h = Cut - HalfSpacing;
	}

	if(pBottom)
	{
		pBottom->x = r.x;
		pBottom->y = r.y + Cut + HalfSpacing;
		pBottom->w = r.w;
		pBottom->h = Cut - HalfSpacing;
	}
}

void CUIRect::HSplitTop(float Cut, CUIRect *pTop, CUIRect *pBottom) const
{
	CUIRect r = *this;

	if(pTop)
	{
		pTop->x = r.x;
		pTop->y = r.y;
		pTop->w = r.w;
		pTop->h = Cut;
	}

	if(pBottom)
	{
		pBottom->x = r.x;
		pBottom->y = r.y + Cut;
		pBottom->w = r.w;
		pBottom->h = r.h - Cut;
	}
}

void CUIRect::HSplitBottom(float Cut, CUIRect *pTop, CUIRect *pBottom) const
{
	CUIRect r = *this;

	if(pTop)
	{
		pTop->x = r.x;
		pTop->y = r.y;
		pTop->w = r.w;
		pTop->h = r.h - Cut;
	}

	if(pBottom)
	{
		pBottom->x = r.x;
		pBottom->y = r.y + r.h - Cut;
		pBottom->w = r.w;
		pBottom->h = Cut;
	}
}

void CUIRect::VSplitMid(CUIRect *pLeft, CUIRect *pRight, float Spacing) const
{
	CUIRect r = *this;
	const float Cut = r.w / 2;
	const float HalfSpacing = Spacing / 2;

	if(pLeft)
	{
		pLeft->x = r.x;
		pLeft->y = r.y;
		pLeft->w = Cut - HalfSpacing;
		pLeft->h = r.h;
	}

	if(pRight)
	{
		pRight->x = r.x + Cut + HalfSpacing;
		pRight->y = r.y;
		pRight->w = Cut - HalfSpacing;
		pRight->h = r.h;
	}
}

void CUIRect::VSplitLeft(float Cut, CUIRect *pLeft, CUIRect *pRight) const
{
	CUIRect r = *this;

	if(pLeft)
	{
		pLeft->x = r.x;
		pLeft->y = r.y;
		pLeft->w = Cut;
		pLeft->h = r.h;
	}

	if(pRight)
	{
		pRight->x = r.x + Cut;
		pRight->y = r.y;
		pRight->w = r.w - Cut;
		pRight->h = r.h;
	}
}

void CUIRect::VSplitRight(float Cut, CUIRect *pLeft, CUIRect *pRight) const
{
	CUIRect r = *this;

	if(pLeft)
	{
		pLeft->x = r.x;
		pLeft->y = r.y;
		pLeft->w = r.w - Cut;
		pLeft->h = r.h;
	}

	if(pRight)
	{
		pRight->x = r.x + r.w - Cut;
		pRight->y = r.y;
		pRight->w = Cut;
		pRight->h = r.h;
	}
}

void CUIRect::Margin(vec2 Cut, CUIRect *pOtherRect) const
{
	CUIRect r = *this;

	pOtherRect->x = r.x + Cut.x;
	pOtherRect->y = r.y + Cut.y;
	pOtherRect->w = r.w - 2 * Cut.x;
	pOtherRect->h = r.h - 2 * Cut.y;
}

void CUIRect::Margin(float Cut, CUIRect *pOtherRect) const
{
	Margin(vec2(Cut, Cut), pOtherRect);
}

void CUIRect::VMargin(float Cut, CUIRect *pOtherRect) const
{
	Margin(vec2(Cut, 0.0f), pOtherRect);
}

void CUIRect::HMargin(float Cut, CUIRect *pOtherRect) const
{
	Margin(vec2(0.0f, Cut), pOtherRect);
}

bool CUIRect::Inside(vec2 Point) const
{
	return Point.x >= x && Point.x < x + w && Point.y >= y && Point.y < y + h;
}

// 667client: rounded rects drawn as a fan from the middle with corners in as many steps as their size
// needs, colors blended per vertex so a vertical gradient runs smoothly through the rounded ends (the
// engine paints each corner in one flat color, which splits pills at half height), and with a one
// pixel soft edge around fully rounded shapes so the corners are not jagged.
void CUIRect::DrawSmooth(ColorRGBA ColorTopLeft, ColorRGBA ColorTopRight, ColorRGBA ColorBottomLeft, ColorRGBA ColorBottomRight, int Corners, float Rounding) const
{
	const float Radius = std::clamp(Rounding, 0.0f, std::min(w, h) * 0.5f);
	const CScreenRect Screen = ms_pGraphics->GetScreen();
	const float PixelSize = ms_pGraphics->ScreenHeight() > 0 ? Screen.Height() / ms_pGraphics->ScreenHeight() : 1.0f;
	const int Steps = std::clamp((int)(Radius / PixelSize / 3.0f) + 3, 3, 24);
	const bool Feather = Corners == IGraphics::CORNER_ALL;
	const float FeatherSize = PixelSize * 1.1f;

	constexpr int MAX_STEPS = 24;
	vec2 aPoints[4 * (MAX_STEPS + 1)];
	vec2 aNormals[4 * (MAX_STEPS + 1)];
	int Num = 0;
	const int aCornerFlags[4] = {IGraphics::CORNER_TL, IGraphics::CORNER_TR, IGraphics::CORNER_BR, IGraphics::CORNER_BL};
	const vec2 aCornerPos[4] = {vec2(x, y), vec2(x + w, y), vec2(x + w, y + h), vec2(x, y + h)};
	const vec2 aInward[4] = {vec2(1.0f, 1.0f), vec2(-1.0f, 1.0f), vec2(-1.0f, -1.0f), vec2(1.0f, -1.0f)};
	constexpr float PI_HALF = 1.5707963f;
	const float aStart[4] = {PI_HALF * 2.0f, PI_HALF * 3.0f, 0.0f, PI_HALF};
	for(int Corner = 0; Corner < 4; Corner++)
	{
		const float CornerRadius = (Corners & aCornerFlags[Corner]) ? Radius : 0.0f;
		const vec2 Center = aCornerPos[Corner] + aInward[Corner] * CornerRadius;
		for(int Step = 0; Step <= Steps; Step++)
		{
			const float Angle = aStart[Corner] + PI_HALF * Step / Steps;
			const vec2 Normal(std::cos(Angle), std::sin(Angle));
			aPoints[Num] = Center + Normal * CornerRadius;
			aNormals[Num] = Normal;
			Num++;
		}
	}

	const auto ColorAt = [&](vec2 Pos) {
		const float U = w > 0.0f ? std::clamp((Pos.x - x) / w, 0.0f, 1.0f) : 0.0f;
		const float V = h > 0.0f ? std::clamp((Pos.y - y) / h, 0.0f, 1.0f) : 0.0f;
		const auto Lerp = [](const ColorRGBA &A, const ColorRGBA &B, float T) {
			return ColorRGBA(A.r + (B.r - A.r) * T, A.g + (B.g - A.g) * T, A.b + (B.b - A.b) * T, A.a + (B.a - A.a) * T);
		};
		return Lerp(Lerp(ColorTopLeft, ColorTopRight, U), Lerp(ColorBottomLeft, ColorBottomRight, U), V);
	};

	const vec2 Middle(x + w * 0.5f, y + h * 0.5f);
	const ColorRGBA MiddleColor = ColorAt(Middle);
	ms_pGraphics->TextureClear();
	ms_pGraphics->QuadsBegin();
	for(int i = 0; i < Num; i++)
	{
		const int Next = (i + 1) % Num;
		if(aPoints[i] == aPoints[Next])
			continue;
		const ColorRGBA Color = ColorAt(aPoints[i]);
		const ColorRGBA NextColor = ColorAt(aPoints[Next]);
		ms_pGraphics->SetColor4(MiddleColor, Color, MiddleColor, NextColor);
		const IGraphics::CFreeformItem Item(Middle, aPoints[i], Middle, aPoints[Next]);
		ms_pGraphics->QuadsDrawFreeform(&Item, 1);
	}
	if(Feather)
	{
		for(int i = 0; i < Num; i++)
		{
			const int Next = (i + 1) % Num;
			const ColorRGBA Color = ColorAt(aPoints[i]);
			const ColorRGBA NextColor = ColorAt(aPoints[Next]);
			ms_pGraphics->SetColor4(Color, NextColor, Color.WithAlpha(0.0f), NextColor.WithAlpha(0.0f));
			const IGraphics::CFreeformItem Item(aPoints[i], aPoints[Next], aPoints[i] + aNormals[i] * FeatherSize, aPoints[Next] + aNormals[Next] * FeatherSize);
			ms_pGraphics->QuadsDrawFreeform(&Item, 1);
		}
	}
	ms_pGraphics->QuadsEnd();
}

void CUIRect::Draw(ColorRGBA Color, int Corners, float Rounding) const
{
	// 667client
	if(Corners != IGraphics::CORNER_NONE && Rounding >= 2.0f && w > 0.0f && h > 0.0f)
	{
		DrawSmooth(Color, Color, Color, Color, Corners, Rounding);
		return;
	}
	ms_pGraphics->DrawRect(x, y, w, h, Color, Corners, Rounding);
}

void CUIRect::Draw4(ColorRGBA ColorTopLeft, ColorRGBA ColorTopRight, ColorRGBA ColorBottomLeft, ColorRGBA ColorBottomRight, int Corners, float Rounding) const
{
	// 667client
	if(Corners != IGraphics::CORNER_NONE && Rounding >= 2.0f && w > 0.0f && h > 0.0f)
	{
		DrawSmooth(ColorTopLeft, ColorTopRight, ColorBottomLeft, ColorBottomRight, Corners, Rounding);
		return;
	}
	ms_pGraphics->DrawRect4(x, y, w, h, ColorTopLeft, ColorTopRight, ColorBottomLeft, ColorBottomRight, Corners, Rounding);
}

void CUIRect::DrawOutline(ColorRGBA Color) const
{
	const IGraphics::CLineItem aArray[] = {
		IGraphics::CLineItem(x, y, x + w, y),
		IGraphics::CLineItem(x + w, y, x + w, y + h),
		IGraphics::CLineItem(x + w, y + h, x, y + h),
		IGraphics::CLineItem(x, y + h, x, y)};
	ms_pGraphics->TextureClear();
	ms_pGraphics->LinesBegin();
	ms_pGraphics->SetColor(Color);
	ms_pGraphics->LinesDraw(aArray, std::size(aArray));
	ms_pGraphics->LinesEnd();
}
