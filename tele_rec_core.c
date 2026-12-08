#include "wcap.h"
#include "trec_core.h"
#include "wcap_screen_capture.h"
#include "wcap_encoder.h"
#include "wcap_config.h"

#include <dxgi1_6.h>
#include <d3d11.h>
#include <dwmapi.h>

#pragma comment (lib, "kernel32")
#pragma comment (lib, "user32")
#pragma comment (lib, "gdi32")
#pragma comment (lib, "dxgi")
#pragma comment (lib, "d3d11")
#pragma comment (lib, "d3dcompiler")
#pragma comment (lib, "dwmapi")
#pragma comment (lib, "shell32")
#pragma comment (lib, "shlwapi")
#pragma comment (lib, "mfplat")
#pragma comment (lib, "mfuuid")
#pragma comment (lib, "mfreadwrite")
#pragma comment (lib, "evr")
#pragma comment (lib, "strmiids")
#pragma comment (lib, "ksuser")
#pragma comment (lib, "ole32")
#pragma comment (lib, "CoreMessaging")

#if defined(_M_AMD64)
// needed to use Nvidia Media Foundation encoders on Optimus systems
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
#endif

static LARGE_INTEGER gTickFreq;
static ScreenCapture gCapture;
static Encoder gEncoder;
static Config gMfConfig;
static HWND gNotifyWnd;

static BOOL gRecording;
static BOOL gPaused;
static UINT64 gPauseAccum;   // total paused time in QPC ticks
static UINT64 gPauseStart;   // QPC time when pause started, 0 when not paused
static UINT64 gRecStart;     // QPC time when recording started

static DWORD gLimitFramerate;
static UINT64 gNextEncode;
static UINT64 gLastFrame;
static DWORD gDroppedFrames;
static EXECUTION_STATE gPrevExecState;

static ID3D11Device* CreateDevice(void)
{
	IDXGIFactory* Factory = NULL;
	IDXGIAdapter* Adapter = NULL;

	if (SUCCEEDED(CreateDXGIFactory(&IID_IDXGIFactory, (void**)&Factory)))
	{
		IDXGIFactory6* Factory6;
		if (SUCCEEDED(IDXGIFactory_QueryInterface(Factory, &IID_IDXGIFactory6, (void**)&Factory6)))
		{
			if (FAILED(IDXGIFactory6_EnumAdapterByGpuPreference(Factory6, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, &IID_IDXGIAdapter, &Adapter)))
			{
				Adapter = NULL;
			}
			IDXGIFactory6_Release(Factory6);
		}
		IDXGIFactory_Release(Factory);
	}

	ID3D11Device* Device;
	D3D_DRIVER_TYPE Driver = Adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
	if (FAILED(D3D11CreateDevice(Adapter, Driver, NULL, 0, (D3D_FEATURE_LEVEL[]) { D3D_FEATURE_LEVEL_11_0 }, 1, D3D11_SDK_VERSION, &Device, NULL, NULL)))
	{
		Device = NULL;
	}
	if (Adapter)
	{
		IDXGIAdapter_Release(Adapter);
	}
	return Device;
}

static bool OnCaptureFrame(ScreenCapture* Capture, ScreenCaptureFrame* Frame)
{
	if (Frame == NULL)
	{
		// capture source (monitor) is gone, let UI stop recording
		PostMessageW(gNotifyWnd, TREC_WM_CAPTURE_CLOSED, 0, 0);
		return true;
	}

	if (!gRecording)
	{
		return true;
	}

	if (gPaused)
	{
		// drop frames while paused, do not advance encoder time
		gLastFrame = Frame->Time;
		return true;
	}

	// framerate limiting (uses raw time for pacing)
	if (gLimitFramerate != 0)
	{
		if (Frame->Time * gLimitFramerate < gNextEncode)
		{
			return true;
		}
		if (gNextEncode == 0)
		{
			gNextEncode = Frame->Time * gLimitFramerate;
		}
		gNextEncode += gTickFreq.QuadPart;
	}

	// ignore frames from the past
	if (Frame->Time <= gLastFrame)
	{
		return true;
	}
	gLastFrame = Frame->Time;

	// pause support: shift timestamps by accumulated paused time so output is continuous
	UINT64 Time = Frame->Time - gPauseAccum;

	if (!Encoder_NewFrame(&gEncoder, Frame->Texture, Frame->Rect, Time, gTickFreq.QuadPart))
	{
		gDroppedFrames++;
	}

	return true;
}

BOOL CoreInit(void)
{
	QueryPerformanceFrequency(&gTickFreq);
	ScreenCapture_Create(&gCapture, OnCaptureFrame, false);
	Encoder_Init(&gEncoder);
	return TRUE;
}

void CoreSetNotifyHwnd(HWND Wnd)
{
	gNotifyWnd = Wnd;
}

BOOL CoreStartMonitor(HMONITOR Monitor, const RECT* Region, const CoreSettings* S, LPWSTR Path)
{
	if (gRecording)
	{
		return FALSE;
	}

	ID3D11Device* Device = CreateDevice();
	if (!Device)
	{
		MessageBoxW(NULL, L"无法创建 D3D11 设备！", WCAP_TITLE, MB_ICONERROR);
		return FALSE;
	}

	if (!ScreenCapture_CreateForMonitor(&gCapture, Device, Monitor, Region))
	{
		ID3D11Device_Release(Device);
		MessageBoxW(NULL, L"无法开始采集所选屏幕/区域！", WCAP_TITLE, MB_ICONERROR);
		return FALSE;
	}

	DWM_TIMING_INFO Info = { .cbSize = sizeof(Info) };
	DWORD FramerateNum = 60000, FramerateDen = 1000;
	if (SUCCEEDED(DwmGetCompositionTimingInfo(NULL, &Info)))
	{
		FramerateNum = Info.rateCompose.uiNumerator;
		FramerateDen = Info.rateCompose.uiDenominator;
	}

	gLimitFramerate = 0;
	if (S->FramerateLimit > 0 && (UINT64)S->FramerateLimit * FramerateDen < FramerateNum)
	{
		gLimitFramerate = S->FramerateLimit;
		FramerateNum = S->FramerateLimit;
		FramerateDen = 1;
	}

	gMfConfig = (Config)
	{
		.HardwareEncoder = S->HardwareEncoder,
		.VideoCodec = CONFIG_VIDEO_H264,
		.VideoProfile = CONFIG_VIDEO_HIGH,
		.VideoMaxWidth = S->MaxWidth,
		.VideoMaxHeight = S->MaxHeight,
		.VideoBitrate = S->BitrateKbps,
		.GammaCorrectResize = TRUE,
	};

	EncoderConfig EncConfig =
	{
		.Width = gCapture.Rect.right - gCapture.Rect.left,
		.Height = gCapture.Rect.bottom - gCapture.Rect.top,
		.FramerateNum = FramerateNum,
		.FramerateDen = FramerateDen,
		.Config = &gMfConfig,
	};

	if (!Encoder_Start(&gEncoder, Device, Path, &EncConfig))
	{
		ScreenCapture_Stop(&gCapture);
		ID3D11Device_Release(Device);
		return FALSE;
	}

	gNextEncode = 0;
	gLastFrame = 0;
	gDroppedFrames = 0;
	gPauseAccum = 0;
	gPauseStart = 0;

	LARGE_INTEGER Now;
	QueryPerformanceCounter(&Now);
	gRecStart = Now.QuadPart;

	ScreenCapture_Start(&gCapture, S->ShowCursor != 0, S->ShowSystemBorder != 0, false);

	gPrevExecState = SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);

	gPaused = FALSE;
	gRecording = TRUE;

	ID3D11Device_Release(Device);
	return TRUE;
}

void CoreStop(void)
{
	if (!gRecording)
	{
		return;
	}
	gRecording = FALSE;

	SetThreadExecutionState(gPrevExecState);

	ScreenCapture_Stop(&gCapture);
	Encoder_Stop(&gEncoder);
}

BOOL CoreIsRecording(void)
{
	return gRecording;
}

BOOL CoreIsPaused(void)
{
	return gRecording && gPaused;
}

void CorePause(void)
{
	if (gRecording && !gPaused)
	{
		LARGE_INTEGER Now;
		QueryPerformanceCounter(&Now);
		gPauseStart = Now.QuadPart;
		gPaused = TRUE;
	}
}

void CoreResume(void)
{
	if (gRecording && gPaused)
	{
		LARGE_INTEGER Now;
		QueryPerformanceCounter(&Now);
		gPauseAccum += Now.QuadPart - gPauseStart;
		gPauseStart = 0;
		gPaused = FALSE;
	}
}

void CoreUpdate(void)
{
	if (gRecording && !gPaused)
	{
		LARGE_INTEGER Now;
		QueryPerformanceCounter(&Now);
		Encoder_Update(&gEncoder, Now.QuadPart - gPauseAccum, gTickFreq.QuadPart);
	}
}

int CoreElapsedMsec(void)
{
	if (!gRecording)
	{
		return -1;
	}
	LARGE_INTEGER Now;
	QueryPerformanceCounter(&Now);
	UINT64 Elapsed = Now.QuadPart - gRecStart - gPauseAccum;
	if (gPaused)
	{
		Elapsed -= Now.QuadPart - gPauseStart;
	}
	return (int)(Elapsed * 1000 / gTickFreq.QuadPart);
}

void CoreGetStats(CoreStats* S)
{
	DWORD Bitrate, LengthMsec;
	UINT64 FileSize;
	Encoder_GetStats(&gEncoder, &Bitrate, &LengthMsec, &FileSize);

	S->Width = gEncoder.OutputWidth;
	S->Height = gEncoder.OutputHeight;
	S->FramerateNum = gEncoder.FramerateNum;
	S->FramerateDen = gEncoder.FramerateDen;
	S->Bitrate = Bitrate;
	S->LengthMsec = LengthMsec;
	S->FileSize = FileSize;
	S->Dropped = gDroppedFrames;
}
