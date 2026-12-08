#pragma once

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
	DWORD MaxWidth;       // 0 = no limit
	DWORD MaxHeight;      // 0 = no limit
	DWORD FramerateLimit; // 0 = compositor framerate
	DWORD BitrateKbps;
	BOOL  HardwareEncoder;
	BOOL  ShowCursor;
	BOOL  ShowSystemBorder; // Windows 11+ yellow system border, not captured into video
}
CoreSettings;

// posted to notify window when capture source closes (window/monitor gone)
#define TREC_WM_CAPTURE_CLOSED (WM_USER + 20)

BOOL CoreInit(void);
void CoreSetNotifyHwnd(HWND Wnd);

// Region is monitor-local coordinates, can be NULL for full monitor. Returns TRUE on success.
BOOL CoreStartMonitor(HMONITOR Monitor, const RECT* Region, const CoreSettings* S, LPWSTR Path);
void CoreStop(void);
BOOL CoreIsRecording(void);
BOOL CoreIsPaused(void);
void CorePause(void);
void CoreResume(void);
// call periodically from UI timer while recording
void CoreUpdate(void);
// elapsed recorded time in msec excluding paused time, -1 when not recording
int  CoreElapsedMsec(void);

typedef struct
{
	DWORD Width;
	DWORD Height;
	DWORD FramerateNum;
	DWORD FramerateDen;
	DWORD Bitrate;
	DWORD LengthMsec;
	UINT64 FileSize;
	DWORD Dropped;
}
CoreStats;

void CoreGetStats(CoreStats* S);

#ifdef __cplusplus
}
#endif
