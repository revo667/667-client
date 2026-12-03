#ifndef GAME_CLIENT_COMPONENTS_SIXCLIENT_CAMERA_EXTRAS_H
#define GAME_CLIENT_COMPONENTS_SIXCLIENT_CAMERA_EXTRAS_H

#include <base/vmath.h>

class CCameraExtras
{
public:
	static constexpr int MAX_DEFAULT_ZOOM_TENTHS = 200;
	static int DefaultZoomTenths();
	static void SetDefaultZoomTenths(int Tenths);
	static float DefaultZoomLevel();
	static float DefaultZoomStep(bool ExtendZoom);
	static void ApplyCinematicFreeview(vec2 &Center, const vec2 &TargetCenter, bool &Smoothing, vec2 &SmoothPos, int Strength, float FrameTime);
	static void ResetCinematic(bool &Smoothing);
};

#endif
