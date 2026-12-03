#include "camera_extras.h"

#include <engine/shared/config.h>

#include <algorithm>

int CCameraExtras::DefaultZoomTenths()
{
	return std::min(g_Config.m_ClDefaultZoom * 10 + g_Config.m_ScDefaultZoomTenths, MAX_DEFAULT_ZOOM_TENTHS);
}

void CCameraExtras::SetDefaultZoomTenths(int Tenths)
{
	Tenths = std::clamp(Tenths, 0, MAX_DEFAULT_ZOOM_TENTHS);
	g_Config.m_ClDefaultZoom = Tenths / 10;
	g_Config.m_ScDefaultZoomTenths = Tenths % 10;
}

float CCameraExtras::DefaultZoomLevel()
{
	return DefaultZoomTenths() / 10.0f;
}

float CCameraExtras::DefaultZoomStep(bool ExtendZoom)
{
	return ExtendZoom ? 0.5f : 1.0f;
}

void CCameraExtras::ApplyCinematicFreeview(vec2 &Center, const vec2 &TargetCenter, bool &Smoothing, vec2 &SmoothPos, int Strength, float FrameTime)
{
	if(!Smoothing)
	{
		SmoothPos = Center;
		Smoothing = true;
	}
	const float Strength01 = Strength / 100.0f;
	const float FollowSpeed = std::max(0.5f, 16.0f * (1.0f - Strength01));
	SmoothPos += (TargetCenter - SmoothPos) * std::min(FrameTime * FollowSpeed, 1.0f);
	Center = SmoothPos;
}

void CCameraExtras::ResetCinematic(bool &Smoothing)
{
	Smoothing = false;
}
