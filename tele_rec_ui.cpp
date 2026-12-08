// TeleRec - screen recorder UI (Direct2D based modern dark UI)
// Recording engine: Windows.Graphics.Capture + Media Foundation (reuses wcap modules)

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <stdio.h>
#include <math.h>
#include <string>
#include <vector>

#include "trec_core.h"

#pragma comment (lib, "d2d1")
#pragma comment (lib, "dwrite")
#pragma comment (lib, "dwmapi")
#pragma comment (lib, "user32")
#pragma comment (lib, "gdi32")
#pragma comment (lib, "msimg32")
#pragma comment (lib, "shell32")
#pragma comment (lib, "shlwapi")
#pragma comment (lib, "ole32")

#define APP_TITLE L"TeleRec 屏幕录像"
#define WM_TREC_REGIONCONFIRM (WM_USER + 30)
#define WM_TREC_CAPTURE_CLOSED (TREC_WM_CAPTURE_CLOSED)

// item ids
enum
{
	ID_NONE = 0,
	ID_MODE_FULL = 1,
	ID_MODE_REGION = 2,
	ID_CURSOR = 3,
	ID_FPS_FOLLOW = 10,
	ID_FPS_60 = 11,
	ID_FPS_30 = 12,
	ID_RES_ORIG = 20,
	ID_RES_1080 = 21,
	ID_RES_720 = 22,
	ID_BR_8 = 30,
	ID_BR_16 = 31,
	ID_BR_25 = 32,
	ID_BR_40 = 33,
	ID_START = 100,
	ID_PAUSE = 101,
	ID_STOP = 102,
	ID_OPEN = 103,
	ID_BROWSE = 104,
};

enum
{
	HOT_REC = 1,
	HOT_PAUSE = 2,
	HOT_STOP = 3,
};

enum // overlay mode
{
	OV_HIDDEN = 0,
	OV_SELECT = 1,
	OV_BORDER = 2,
};

// =====================================================================
// globals
// =====================================================================

static HWND gWnd;
static HINSTANCE gInstance;

static ID2D1Factory* gD2D;
static IDWriteFactory* gDW;
static ID2D1HwndRenderTarget* gRt;
static ID2D1SolidColorBrush* gBrushBg;
static ID2D1SolidColorBrush* gBrushCard;
static ID2D1SolidColorBrush* gBrushCardBorder;
static ID2D1SolidColorBrush* gBrushText;
static ID2D1SolidColorBrush* gBrushDim;
static ID2D1SolidColorBrush* gBrushAccent;
static ID2D1SolidColorBrush* gBrushPillBg;
static ID2D1SolidColorBrush* gBrushPillHover;
static ID2D1SolidColorBrush* gBrushRed;
static ID2D1SolidColorBrush* gBrushRedHover;
static ID2D1SolidColorBrush* gBrushAmber;
static ID2D1SolidColorBrush* gBrushBlue;
static ID2D1SolidColorBrush* gBrushDisabled;
static ID2D1SolidColorBrush* gBrushDisabledText;
static ID2D1SolidColorBrush* gBrushDotGray;
static ID2D1SolidColorBrush* gBrushWhite;
static IDWriteTextFormat* gFmtTime;
static IDWriteTextFormat* gFmtStatus;
static IDWriteTextFormat* gFmtLabel;
static IDWriteTextFormat* gFmtPill;
static IDWriteTextFormat* gFmtAction;
static IDWriteTextFormat* gFmtSmall;
static IDWriteTextFormat* gFmtHint;

static float gScale = 1.0f;
static int gHover = ID_NONE;
static bool gTrackingMouse = false;
static bool gDownHandled = false;
static wchar_t gHotRecText[64] = L"Ctrl+Alt+R";
static wchar_t gHotPauseText[64] = L"Ctrl+Alt+P";
static wchar_t gHotStopText[64] = L"Ctrl+Alt+S";

static bool gRecording = false;
static bool gPaused = false;

static std::wstring gOutputDir;
static std::wstring gLastFile;
static std::wstring gIniPath;

static int gModeId = ID_MODE_FULL;
static int gFpsId = ID_FPS_FOLLOW;
static int gResId = ID_RES_ORIG;
static int gBrId = ID_BR_16;
static bool gShowCursor = true;

static CoreSettings gCore;

struct UiItem
{
	int Id;
	D2D1_RECT_F R;
	const wchar_t* Text;
	bool Selected;
	bool Disabled;
	bool Toggle;
};
static std::vector<UiItem> gItems;

// =====================================================================
// forward declarations
// =====================================================================

static void SaveConfig();
static void OnRecordingStateChanged();
static std::wstring BuildOutputPath();
static void RegionConfirm();
static void RegionCancel();
static void UpdateMainWindow();
static void ResizeForDpi();
static LRESULT CALLBACK OverlayProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam);

// =====================================================================
// config
// =====================================================================

static std::wstring GetExeDir()
{
	WCHAR Buf[MAX_PATH];
	GetModuleFileNameW(NULL, Buf, MAX_PATH);
	PathRemoveFileSpecW(Buf);
	return Buf;
}

static void LoadConfig()
{
	const wchar_t* Sec = L"TeleRec";
	if (!gIniPath[0])
	{
		gIniPath = GetExeDir() + L"\\trec.ini";
	}
	gShowCursor = GetPrivateProfileIntW(Sec, L"Cursor", 1, gIniPath.c_str()) != 0;

	gModeId = GetPrivateProfileIntW(Sec, L"Mode", gModeId, gIniPath.c_str());
	gFpsId = GetPrivateProfileIntW(Sec, L"Fps", gFpsId, gIniPath.c_str());
	gResId = GetPrivateProfileIntW(Sec, L"Res", gResId, gIniPath.c_str());
	gBrId = GetPrivateProfileIntW(Sec, L"Br", gBrId, gIniPath.c_str());

	WCHAR Dir[MAX_PATH] = L"";
	GetPrivateProfileStringW(Sec, L"OutputDir", L"", Dir, MAX_PATH, gIniPath.c_str());
	if (Dir[0])
	{
		gOutputDir = Dir;
	}
	else
	{
		PWSTR Videos = NULL;
		if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, NULL, &Videos)))
		{
			gOutputDir = std::wstring(Videos) + L"\\TeleRec";
			CoTaskMemFree(Videos);
		}
		else
		{
			gOutputDir = GetExeDir();
		}
	}
}

static void SaveConfig()
{
	WCHAR Buf[32];
	const wchar_t* Sec = L"TeleRec";
	_snwprintf(Buf, 31, L"%d", gModeId); WritePrivateProfileStringW(Sec, L"Mode", Buf, gIniPath.c_str());
	_snwprintf(Buf, 31, L"%d", gFpsId); WritePrivateProfileStringW(Sec, L"Fps", Buf, gIniPath.c_str());
	_snwprintf(Buf, 31, L"%d", gResId); WritePrivateProfileStringW(Sec, L"Res", Buf, gIniPath.c_str());
	_snwprintf(Buf, 31, L"%d", gBrId); WritePrivateProfileStringW(Sec, L"Br", Buf, gIniPath.c_str());
	WritePrivateProfileStringW(Sec, L"Cursor", gShowCursor ? L"1" : L"0", gIniPath.c_str());
	WritePrivateProfileStringW(Sec, L"OutputDir", gOutputDir.c_str(), gIniPath.c_str());
}

static void ApplyCoreSettings()
{
	CoreSettings Z = {};
	gCore = Z;

	switch (gFpsId)
	{
		case ID_FPS_FOLLOW: gCore.FramerateLimit = 0; break;
		case ID_FPS_60: gCore.FramerateLimit = 60; break;
		case ID_FPS_30: gCore.FramerateLimit = 30; break;
	}

	switch (gResId)
	{
		case ID_RES_ORIG: gCore.MaxWidth = 0; gCore.MaxHeight = 0; break;
		case ID_RES_1080: gCore.MaxWidth = 1920; gCore.MaxHeight = 1080; break;
		case ID_RES_720: gCore.MaxWidth = 1280; gCore.MaxHeight = 720; break;
	}

	switch (gBrId)
	{
		case ID_BR_8: gCore.BitrateKbps = 8000; break;
		case ID_BR_16: gCore.BitrateKbps = 16000; break;
		case ID_BR_25: gCore.BitrateKbps = 25000; break;
		case ID_BR_40: gCore.BitrateKbps = 40000; break;
	}

	gCore.HardwareEncoder = TRUE;
	gCore.ShowCursor = gShowCursor ? TRUE : FALSE;
	// fullscreen uses system recording border (not captured into video), region mode draws its own border outside capture rect
	gCore.ShowSystemBorder = (gModeId == ID_MODE_FULL) ? TRUE : FALSE;
}

static std::wstring BuildOutputPath()
{
	SHCreateDirectoryExW(NULL, gOutputDir.c_str(), NULL);

	SYSTEMTIME T;
	GetLocalTime(&T);

	WCHAR Name[64];
	_snwprintf(Name, 63, L"TeleRec_%04u%02u%02u_%02u%02u%02u.mp4",
		T.wYear, T.wMonth, T.wDay, T.wHour, T.wMinute, T.wSecond);

	std::wstring Path = gOutputDir + L"\\" + Name;
	return Path;
}

// =====================================================================
// overlay (region selection + recording border)
// =====================================================================

static HWND gOverlay;
static int gOvMode = OV_HIDDEN;
static HMONITOR gOvMonitor;

static HDC gOvCtx;
static HDC gOvDarkCtx;
static HBITMAP gOvBmp;
static HBITMAP gOvDarkBmp;
static DWORD gOvW;
static DWORD gOvH;
static bool gOvSel;
static POINT gOvP0;
static POINT gOvP1;
static HFONT gOvFont;

static void EnsureOverlayWindow()
{
	if (gOverlay)
	{
		return;
	}

	if (!gOvFont)
	{
		gOvFont = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
			DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
			CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
	}

	WNDCLASSEXW Wc;
	memset(&Wc, 0, sizeof(Wc));
	Wc.cbSize = sizeof(Wc);
	Wc.lpfnWndProc = OverlayProc;
	Wc.hInstance = gInstance;
	Wc.hCursor = LoadCursor(NULL, IDC_CROSS);
	Wc.lpszClassName = L"trec_overlay";
	RegisterClassExW(&Wc);

	gOverlay = CreateWindowExW(WS_EX_TOOLWINDOW, Wc.lpszClassName, L"", WS_POPUP,
		0, 0, 10, 10, NULL, NULL, gInstance, NULL);
}

static void ReleaseOverlaySelection()
{
	if (gOvCtx)
	{
		DeleteDC(gOvCtx); DeleteObject(gOvBmp);
		DeleteDC(gOvDarkCtx); DeleteObject(gOvDarkBmp);
		gOvCtx = gOvDarkCtx = NULL; gOvBmp = gOvDarkBmp = NULL;
	}
}

static void HideOverlay()
{
	if (gOverlay)
	{
		ShowWindow(gOverlay, SW_HIDE);
	}
	gOvMode = OV_HIDDEN;
	ReleaseOverlaySelection();
}

static void ShowBorderOverlay(HMONITOR Monitor, const RECT* LocalRect)
{
	EnsureOverlayWindow();

	MONITORINFO Mi;
	Mi.cbSize = sizeof(Mi);
	GetMonitorInfoW(Monitor, &Mi);

	LONG ExStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
	SetWindowLongW(gOverlay, GWL_EXSTYLE, ExStyle);
	SetLayeredWindowAttributes(gOverlay, RGB(255, 0, 255), 0, LWA_COLORKEY);

	int X = Mi.rcMonitor.left + LocalRect->left - 3;
	int Y = Mi.rcMonitor.top + LocalRect->top - 3;
	int W = (LocalRect->right - LocalRect->left) + 6;
	int H = (LocalRect->bottom - LocalRect->top) + 6;

	SetWindowPos(gOverlay, HWND_TOPMOST, X, Y, W, H, SWP_SHOWWINDOW);
	gOvMode = OV_BORDER;
	InvalidateRect(gOverlay, NULL, FALSE);
}

static void StartRegionSelect()
{
	if (gRecording)
	{
		return;
	}

	POINT Pt;
	GetCursorPos(&Pt);
	HMONITOR Monitor = MonitorFromPoint(Pt, MONITOR_DEFAULTTONEAREST);
	MONITORINFOEXW Mi;
	Mi.cbSize = sizeof(Mi);
	GetMonitorInfoW(Monitor, (MONITORINFO*)&Mi);

	HDC Dc = CreateDCW(L"DISPLAY", Mi.szDevice, NULL, NULL);
	if (!Dc)
	{
		MessageBoxW(gWnd, L"无法获取屏幕设备上下文！", APP_TITLE, MB_ICONWARNING);
		return;
	}

	DWORD W = Mi.rcMonitor.right - Mi.rcMonitor.left;
	DWORD H = Mi.rcMonitor.bottom - Mi.rcMonitor.top;

	HDC MemCtx = CreateCompatibleDC(Dc);
	HBITMAP MemBmp = CreateCompatibleBitmap(Dc, W, H);
	SelectObject(MemCtx, MemBmp);
	BitBlt(MemCtx, 0, 0, W, H, Dc, 0, 0, SRCCOPY);

	HDC DarkCtx = CreateCompatibleDC(Dc);
	HBITMAP DarkBmp = CreateCompatibleBitmap(Dc, W, H);
	BLENDFUNCTION Blend;
	Blend.BlendOp = AC_SRC_OVER;
	Blend.BlendFlags = 0;
	Blend.SourceConstantAlpha = 0x40;
	Blend.AlphaFormat = 0;
	SelectObject(DarkCtx, DarkBmp);
	AlphaBlend(DarkCtx, 0, 0, W, H, MemCtx, 0, 0, W, H, Blend);

	DeleteDC(Dc);

	gOvMonitor = Monitor;
	gOvCtx = MemCtx;
	gOvBmp = MemBmp;
	gOvDarkCtx = DarkCtx;
	gOvDarkBmp = DarkBmp;
	gOvW = W;
	gOvH = H;
	gOvSel = false;

	EnsureOverlayWindow();

	SetWindowLongW(gOverlay, GWL_EXSTYLE, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
	SetWindowPos(gOverlay, HWND_TOPMOST, Mi.rcMonitor.left, Mi.rcMonitor.top, W, H, SWP_SHOWWINDOW);
	gOvMode = OV_SELECT;
	InvalidateRect(gOverlay, NULL, FALSE);
	SetForegroundWindow(gOverlay);
}

static void RegionCancel()
{
	ShowWindow(gOverlay, SW_HIDE);
	gOvMode = OV_HIDDEN;
	ReleaseOverlaySelection();
	SetForegroundWindow(gWnd);
}

static LRESULT CALLBACK OverlayProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
	if (Message == WM_PAINT)
	{
		PAINTSTRUCT Ps;
		HDC Dc = BeginPaint(Window, &Ps);

		if (gOvMode == OV_SELECT && gOvDarkCtx)
		{
			int X = Ps.rcPaint.left, Y = Ps.rcPaint.top;
			int W = Ps.rcPaint.right - Ps.rcPaint.left;
			int H = Ps.rcPaint.bottom - Ps.rcPaint.top;

			BitBlt(Dc, X, Y, W, H, gOvDarkCtx, X, Y, SRCCOPY);

			if (gOvSel)
			{
				int X0 = min(gOvP0.x, gOvP1.x), Y0 = min(gOvP0.y, gOvP1.y);
				int X1 = max(gOvP0.x, gOvP1.x), Y1 = max(gOvP0.y, gOvP1.y);
				BitBlt(Dc, X0, Y0, X1 - X0, Y1 - Y0, gOvCtx, X0, Y0, SRCCOPY);

				RECT Frame = { X0 - 1, Y0 - 1, X1 + 1, Y1 + 1 };
				FrameRect(Dc, &Frame, (HBRUSH)GetStockObject(WHITE_BRUSH));

				WCHAR Buf[64];
				int Len = _snwprintf(Buf, 63, L"%d x %d", X1 - X0, Y1 - Y0);
				SelectObject(Dc, gOvFont);
				SetTextAlign(Dc, TA_TOP | TA_RIGHT);
				SetTextColor(Dc, RGB(255, 255, 255));
				SetBkMode(Dc, TRANSPARENT);
				ExtTextOutW(Dc, X1, Y1 + 4, 0, NULL, Buf, Len, NULL);
			}
			else
			{
				RECT Rc;
				GetClientRect(Window, &Rc);
				SelectObject(Dc, gOvFont);
				SetTextAlign(Dc, TA_CENTER);
				SetTextColor(Dc, RGB(235, 235, 245));
				SetBkMode(Dc, TRANSPARENT);
				RECT Hint = { 0, Rc.bottom / 2 - 30, Rc.right, Rc.bottom / 2 + 10 };
				DrawTextW(Dc, L"拖拽鼠标选择录制区域，回车或双击开始录制，Esc 取消", -1, &Hint, DT_CENTER | DT_EDITCONTROL);
			}
		}
		else if (gOvMode == OV_BORDER)
		{
			RECT Rc;
			GetClientRect(Window, &Rc);

			HBRUSH Magenta = CreateSolidBrush(RGB(255, 0, 255));
			COLORREF Border = CoreIsPaused() ? RGB(255, 149, 0) : RGB(255, 214, 0);
			HBRUSH B = CreateSolidBrush(Border);

			FillRect(Dc, &Rc, B);
			RECT Inner = { Rc.left + 2, Rc.top + 2, Rc.right - 2, Rc.bottom - 2 };
			FillRect(Dc, &Inner, Magenta);

			DeleteObject(B);
			DeleteObject(Magenta);
		}

		EndPaint(Window, &Ps);
		return 0;
	}
	else if (Message == WM_ERASEBKGND)
	{
		return 1;
	}
	else if (Message == WM_KEYDOWN)
	{
		if (gOvMode == OV_SELECT)
		{
			if (WParam == VK_ESCAPE)
			{
				RegionCancel();
				return 0;
			}
			else if (WParam == VK_RETURN && gOvSel)
			{
				PostMessageW(Window, WM_TREC_REGIONCONFIRM, 0, 0);
				return 0;
			}
		}
	}
	else if (Message == WM_LBUTTONDOWN)
	{
		if (gOvMode == OV_SELECT)
		{
			gOvP0.x = gOvP1.x = GET_X_LPARAM(LParam);
			gOvP0.y = gOvP1.y = GET_Y_LPARAM(LParam);
			gOvSel = false;
			SetCapture(Window);
			InvalidateRect(Window, NULL, FALSE);
			return 0;
		}
	}
	else if (Message == WM_MOUSEMOVE)
	{
		if (gOvMode == OV_SELECT && (WParam & MK_LBUTTON))
		{
			int X = GET_X_LPARAM(LParam);
			int Y = GET_Y_LPARAM(LParam);
			// keep even size like wcap
			int Dx = X - gOvP0.x; Dx = (Dx + (Dx > 0)) & ~1;
			int Dy = Y - gOvP0.y; Dy = (Dy + (Dy > 0)) & ~1;
			gOvP1.x = gOvP0.x + Dx;
			gOvP1.y = gOvP0.y + Dy;
			if (gOvP1.x != gOvP0.x && gOvP1.y != gOvP0.y)
			{
				gOvSel = true;
			}
			InvalidateRect(Window, NULL, FALSE);
			return 0;
		}
	}
	else if (Message == WM_LBUTTONUP)
	{
		if (gOvMode == OV_SELECT)
		{
		int X0 = min(gOvP0.x, gOvP1.x), Y0 = min(gOvP0.y, gOvP1.y);
		int X1 = max(gOvP0.x, gOvP1.x), Y1 = max(gOvP0.y, gOvP1.y);
		POINT P0 = { X0, Y0 };
		POINT P1 = { X1, Y1 };
		gOvP0 = P0;
		gOvP1 = P1;
		ReleaseCapture();
			return 0;
		}
	}
	else if (Message == WM_LBUTTONDBLCLK)
	{
		if (gOvMode == OV_SELECT && gOvSel)
		{
			PostMessageW(Window, WM_TREC_REGIONCONFIRM, 0, 0);
			return 0;
		}
	}
	else if (Message == WM_ACTIVATEAPP)
	{
		if (gOvMode == OV_SELECT && WParam == FALSE)
		{
			RegionCancel();
			return 0;
		}
	}
	else if (Message == WM_TREC_REGIONCONFIRM)
	{
		RegionConfirm();
		return 0;
	}

	return DefWindowProcW(Window, Message, WParam, LParam);
}

static void RegionConfirm()
{
	if (gOvMode != OV_SELECT || !gOvSel)
	{
		return;
	}

	RECT R = { gOvP0.x, gOvP0.y, gOvP1.x, gOvP1.y };

	ReleaseOverlaySelection();

	// switch overlay window to border mode first
	ShowBorderOverlay(gOvMonitor, &R);

	std::wstring Path = BuildOutputPath();
	if (!CoreStartMonitor(gOvMonitor, &R, &gCore, Path.data()))
	{
		HideOverlay();
		return;
	}

	gRecording = true;
	gPaused = false;
	gLastFile = Path;
	OnRecordingStateChanged();
}

// =====================================================================
// recording control
// =====================================================================

static void StartRecordingFullscreen()
{
	if (gRecording)
	{
		return;
	}

	POINT Pt;
	GetCursorPos(&Pt);
	HMONITOR Monitor = MonitorFromPoint(Pt, MONITOR_DEFAULTTONEAREST);
	if (!Monitor)
	{
		MessageBoxW(gWnd, L"无法识别鼠标所在显示器！", APP_TITLE, MB_ICONWARNING);
		return;
	}

	ApplyCoreSettings();

	std::wstring Path = BuildOutputPath();
	if (!CoreStartMonitor(Monitor, NULL, &gCore, Path.data()))
	{
		return;
	}

	// fullscreen uses system yellow border, no manual overlay needed

	gRecording = true;
	gPaused = false;
	gLastFile = Path;
	OnRecordingStateChanged();
}

static void DoStop()
{
	if (!gRecording)
	{
		return;
	}
	CoreStop();
	HideOverlay();
	gRecording = false;
	gPaused = false;
	SaveConfig();
	OnRecordingStateChanged();
}

static void TogglePause()
{
	if (!gRecording)
	{
		return;
	}
	if (gPaused)
	{
		CoreResume();
	}
	else
	{
		CorePause();
	}
	gPaused = CoreIsPaused();
	if (gOvMode == OV_BORDER && gOverlay)
	{
		InvalidateRect(gOverlay, NULL, FALSE);
	}
	UpdateMainWindow();
}

static void OnRecordingStateChanged()
{
	UpdateMainWindow();
}

// =====================================================================
// Direct2D helpers
// =====================================================================

static D2D1_COLOR_F C(UINT32 rgb, float a = 1.0f)
{
	return D2D1::ColorF(rgb, a);
}

static void ReleaseUiResources()
{
	if (gRt) { gRt->Release(); gRt = nullptr; }
#define REL(x) if (x) { (x)->Release(); x = nullptr; }
	REL(gBrushBg) REL(gBrushCard) REL(gBrushCardBorder) REL(gBrushText) REL(gBrushDim)
	REL(gBrushAccent) REL(gBrushPillBg) REL(gBrushPillHover) REL(gBrushRed) REL(gBrushRedHover)
	REL(gBrushAmber) REL(gBrushBlue) REL(gBrushDisabled) REL(gBrushDisabledText) REL(gBrushDotGray) REL(gBrushWhite)
	REL(gFmtTime) REL(gFmtStatus) REL(gFmtLabel) REL(gFmtPill) REL(gFmtAction) REL(gFmtSmall) REL(gFmtHint)
#undef REL
}

static IDWriteTextFormat* MakeFmt(float Size, DWRITE_FONT_WEIGHT Weight, const wchar_t* Family = L"Segoe UI")
{
	IDWriteTextFormat* F = nullptr;
	gDW->CreateTextFormat(Family, nullptr, Weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, Size, L"zh-CN", &F);
	return F;
}

static void CreateUiResources()
{
	if (!gD2D)
	{
		if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &gD2D)))
		{
			return;
		}
	}
	if (!gDW)
	{
		if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&gDW)))
		{
			return;
		}
	}

	RECT Rc;
	GetClientRect(gWnd, &Rc);
	D2D1_SIZE_U Size = { (UINT32)(Rc.right - Rc.left), (UINT32)(Rc.bottom - Rc.top) };

	ReleaseUiResources();

	HRESULT Hr = gD2D->CreateHwndRenderTarget(
		D2D1::RenderTargetProperties(),
		D2D1::HwndRenderTargetProperties(gWnd, Size),
		&gRt);
	if (FAILED(Hr))
	{
		return;
	}

	// draw everything in DIPs (device independent pixels): D2D scales to device pixels by DPI
	float Dpi = (float)GetDpiForWindow(gWnd);
	gRt->SetDpi(Dpi, Dpi);
	gScale = Dpi / 96.0f;

#define BRUSH(var, col) gRt->CreateSolidColorBrush(col, &var)
	BRUSH(gBrushBg, C(0x15161B));
	BRUSH(gBrushCard, C(0x1E2027));
	BRUSH(gBrushCardBorder, C(0x2B2E38));
	BRUSH(gBrushText, C(0xE9EBF0));
	BRUSH(gBrushDim, C(0x8B909C));
	BRUSH(gBrushAccent, C(0x4C8DFF));
	BRUSH(gBrushPillBg, C(0x262933));
	BRUSH(gBrushPillHover, C(0x323643));
	BRUSH(gBrushRed, C(0xE5484D));
	BRUSH(gBrushRedHover, C(0xF2555A));
	BRUSH(gBrushAmber, C(0xF5A623));
	BRUSH(gBrushBlue, C(0x4C8DFF));
	BRUSH(gBrushDisabled, C(0x2B2E36));
	BRUSH(gBrushDisabledText, C(0x7A8090));
	BRUSH(gBrushDotGray, C(0x6E7380));
	BRUSH(gBrushWhite, C(0xFFFFFF));
#undef BRUSH

	float S = 1.0f; // sizes are in DIPs now
	gFmtTime = MakeFmt(30, DWRITE_FONT_WEIGHT_SEMI_BOLD, L"Consolas");
	gFmtStatus = MakeFmt(13, DWRITE_FONT_WEIGHT_SEMI_BOLD);
	gFmtLabel = MakeFmt(12.5f, DWRITE_FONT_WEIGHT_NORMAL);
	gFmtPill = MakeFmt(12.5f, DWRITE_FONT_WEIGHT_NORMAL);
	gFmtAction = MakeFmt(14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
	gFmtSmall = MakeFmt(11.5f, DWRITE_FONT_WEIGHT_NORMAL);
	gFmtHint = MakeFmt(11, DWRITE_FONT_WEIGHT_NORMAL);
}

static void Text(ID2D1RenderTarget* Rt, const wchar_t* S, D2D1_RECT_F R, IDWriteTextFormat* F,
	ID2D1Brush* B, DWRITE_TEXT_ALIGNMENT Align = DWRITE_TEXT_ALIGNMENT_CENTER,
	DWRITE_PARAGRAPH_ALIGNMENT Para = DWRITE_PARAGRAPH_ALIGNMENT_CENTER)
{
	F->SetTextAlignment(Align);
	F->SetParagraphAlignment(Para);
	Rt->DrawTextW(S, (UINT32)wcslen(S), F, R, B);
}

static void FillRound(ID2D1RenderTarget* Rt, D2D1_RECT_F R, float Rad, ID2D1Brush* B)
{
	Rt->FillRoundedRectangle(D2D1::RoundedRect(R, Rad, Rad), B);
}

static void UpdateMainWindow()
{
	InvalidateRect(gWnd, NULL, FALSE);
}

// =====================================================================
// scene drawing
// =====================================================================

struct PillDef
{
	int Id;
	const wchar_t* Text;
	int Width;
};

static void AddPillRow(float RowY, const PillDef* Defs, int Count)
{
	float X = 72;
	float Y0 = RowY + 4;
	float Y1 = Y0 + 30;
	for (int i = 0; i < Count; i++)
	{
		float W = (float)Defs[i].Width;
		gItems.push_back({ Defs[i].Id, { X, Y0, X + W, Y1 }, Defs[i].Text,
			false, gRecording, false });
		X += W + 8;
	}
}

static void DrawScene()
{
	gItems.clear();
	ID2D1RenderTarget* Rt = gRt;

	float W = Rt->GetSize().width;

	Rt->Clear(C(0x131418));

	// ---- status card ----
	D2D1_RECT_F Card = D2D1::RectF(14, 12, W - 14, 130);
	FillRound(Rt, Card, 12, gBrushCard);
	Rt->DrawRoundedRectangle(D2D1::RoundedRect(Card, 12, 12), gBrushCardBorder, 1.0f);

	// status dot with pulse while recording
	float DotX = 32, DotY = 36, DotR = 6.5f;
	if (gRecording && !gPaused)
	{
		double T = GetTickCount64() % 1000 / 1000.0;
		float Op = 0.45f + 0.55f * (0.5f + 0.5f * (float)sin(T * 6.28318));
		gBrushRed->SetOpacity(Op);
		Rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(DotX, DotY), DotR, DotR), gBrushRed);
		gBrushRed->SetOpacity(1.0f);
	}
	else
	{
		ID2D1SolidColorBrush* Dot = gPaused ? gBrushAmber : gBrushDotGray;
		Rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(DotX, DotY), DotR, DotR), Dot);
	}

	const wchar_t* Status = gRecording ? (gPaused ? L"已暂停" : L"录制中") : L"就绪";
	ID2D1SolidColorBrush* StatusBrush = gRecording ? (gPaused ? gBrushAmber : gBrushRed) : gBrushDim;
	Text(Rt, Status, D2D1::RectF(46, 26, 220, 48), gFmtStatus, StatusBrush, DWRITE_TEXT_ALIGNMENT_LEADING);

	// big elapsed time
	WCHAR TimeBuf[32] = L"00:00";
	int Msec = gRecording ? CoreElapsedMsec() : 0;
	if (Msec >= 0)
	{
		int Sec = Msec / 1000;
		if (Sec >= 3600)
		{
			_snwprintf(TimeBuf, 31, L"%d:%02d:%02d", Sec / 3600, (Sec / 60) % 60, Sec % 60);
		}
		else
		{
			_snwprintf(TimeBuf, 31, L"%02d:%02d", Sec / 60, Sec % 60);
		}
	}
	Text(Rt, TimeBuf, D2D1::RectF(26, 50, W - 26, 94), gFmtTime, gBrushText, DWRITE_TEXT_ALIGNMENT_LEADING);

	// sub info line
	WCHAR Sub[512] = L"";
	if (gRecording)
	{
		CoreStats St;
		CoreGetStats(&St);
		WCHAR Size[32];
		StrFormatByteSizeW(St.FileSize, Size, 32);
		float Fps = St.FramerateDen ? (float)St.FramerateNum / St.FramerateDen : 0;
		_snwprintf(Sub, 511, L"%ux%u · %.1f fps · %s · 丢帧 %u", St.Width, St.Height, Fps, Size, St.Dropped);
	}
	else
	{
		std::wstring Dir = L"输出目录：" + gOutputDir;
		if (Dir.size() > 46)
		{
			Dir = Dir.substr(0, 43) + L"...";
		}
		_snwprintf(Sub, 511, L"%s", Dir.c_str());
	}
	Text(Rt, Sub, D2D1::RectF(26, 98, W - 26, 118), gFmtSmall, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);

	// ---- settings rows ----
	float Y = 146;
	{
		Text(Rt, L"模式", D2D1::RectF(14, Y, 66, Y + 38), gFmtLabel, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);

		PillDef Mode[] = { { ID_MODE_FULL, L"全屏", 62 }, { ID_MODE_REGION, L"区域", 62 } };
		float X = 72;
		for (int i = 0; i < 2; i++)
		{
			float PW = (float)Mode[i].Width;
			gItems.push_back({ Mode[i].Id, { X, Y + 4, X + PW, Y + 34 },
				Mode[i].Text, gModeId == Mode[i].Id, gRecording, false });
			X += PW + 8;
		}
	}
	Y += 38;

	{
		Text(Rt, L"帧率", D2D1::RectF(14, Y, 66, Y + 38), gFmtLabel, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);
		PillDef Fps[] = { { ID_FPS_FOLLOW, L"跟随系统", 78 }, { ID_FPS_60, L"60", 46 }, { ID_FPS_30, L"30", 46 } };
		AddPillRow(Y, Fps, 3);
	}
	Y += 38;

	{
		Text(Rt, L"分辨率", D2D1::RectF(14, Y, 66, Y + 38), gFmtLabel, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);
		PillDef Res[] = { { ID_RES_ORIG, L"原始", 56 }, { ID_RES_1080, L"1080p", 66 }, { ID_RES_720, L"720p", 62 } };
		AddPillRow(Y, Res, 3);
	}
	Y += 38;

	{
		Text(Rt, L"码率", D2D1::RectF(14, Y, 66, Y + 38), gFmtLabel, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);
		PillDef Br[] = { { ID_BR_8, L"8M", 46 }, { ID_BR_16, L"16M", 54 }, { ID_BR_25, L"25M", 54 }, { ID_BR_40, L"40M", 54 } };
		AddPillRow(Y, Br, 4);
	}
	Y += 38;

	{
		Text(Rt, L"指针", D2D1::RectF(14, Y, 66, Y + 38), gFmtLabel, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);
		gItems.push_back({ ID_CURSOR, { 72, Y + 4, 72 + 108, Y + 34 }, L"录制鼠标指针", gShowCursor, gRecording, true });
	}

	// ---- action buttons ----
	float Ay = 348, Ah = 46, Gap = 10;
	float Bw = (W - 28 - 2 * Gap) / 3.0f;
	{
		// start (primary, solid red)
		D2D1_RECT_F R = D2D1::RectF(14, Ay, 14 + Bw, Ay + Ah);
		bool CanStart = !gRecording;
		bool Hover = (gHover == ID_START) && CanStart;
		const wchar_t* T = gRecording ? (gPaused ? L"已暂停" : L"录制中…") : L"● 开始录制";
		gItems.push_back({ ID_START, R, T, false, !CanStart, false });
		FillRound(Rt, R, 10, CanStart ? (Hover ? gBrushRedHover : gBrushRed) : gBrushDisabled);
		Text(Rt, T, R, gFmtAction, CanStart ? gBrushWhite : gBrushDisabledText);

		// pause (ghost amber / blue when paused)
		R = D2D1::RectF(14 + Bw + Gap, Ay, 14 + 2 * Bw + Gap, Ay + Ah);
		bool CanPause = gRecording;
		Hover = (gHover == ID_PAUSE) && CanPause;
		ID2D1SolidColorBrush* BorderColor = !CanPause ? gBrushDisabled : (gPaused ? gBrushBlue : gBrushAmber);
		T = !CanPause ? L"暂停" : (gPaused ? L"继续" : L"暂停");
		gItems.push_back({ ID_PAUSE, R, T, false, !CanPause, false });
		FillRound(Rt, R, 10, Hover ? gBrushPillHover : gBrushPillBg);
		Rt->DrawRoundedRectangle(D2D1::RoundedRect(R, 10, 10), BorderColor, 1.3f);
		Text(Rt, T, R, gFmtAction, CanPause ? BorderColor : gBrushDisabledText);
		R = D2D1::RectF(14 + 2 * (Bw + Gap), Ay, W - 14, Ay + Ah);
		bool CanStop = gRecording;
		Hover = (gHover == ID_STOP) && CanStop;
		BorderColor = CanStop ? gBrushRed : gBrushDisabled;
		T = L"停止保存";
		gItems.push_back({ ID_STOP, R, T, false, !CanStop, false });
		FillRound(Rt, R, 10, Hover ? gBrushPillHover : gBrushPillBg);
		Rt->DrawRoundedRectangle(D2D1::RoundedRect(R, 10, 10), BorderColor, 1.3f);
		Text(Rt, T, R, gFmtAction, CanStop ? BorderColor : gBrushDisabledText);
	}

	// ---- output row ----
	float Fy = 406, Fh = 26;
	{
		float BrowseW = 52, OpenW = 56;
		float BrowseX = W - 14 - BrowseW;
		float OpenX = BrowseX - 8 - OpenW;

		gItems.push_back({ ID_BROWSE, { BrowseX, Fy, BrowseX + BrowseW, Fy + Fh }, L"浏览", false, false, false });
		gItems.push_back({ ID_OPEN, { OpenX, Fy, OpenX + OpenW, Fy + Fh }, L"打开", false, gLastFile.empty(), false });

		std::wstring Label = gLastFile.empty() ? L"尚未录制，点击「开始录制」" : gLastFile;
		if (Label.size() > 44)
		{
			Label = L"..." + Label.substr(Label.size() - 41);
		}
		Text(Rt, Label.c_str(), D2D1::RectF(14, Fy, OpenX - 10, Fy + Fh), gFmtSmall, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);
	}

	// ---- hotkey hint ----
	WCHAR Hint[256];
	_snwprintf(Hint, 255, L"%s 开始/停止    %s 暂停/继续    %s 保存", gHotRecText, gHotPauseText, gHotStopText);
	Text(Rt, Hint, D2D1::RectF(14, 442, W - 14, 458), gFmtHint, gBrushDim, DWRITE_TEXT_ALIGNMENT_LEADING);

	// ---- draw pills ----
	for (const UiItem& It : gItems)
	{
		if (It.Id == ID_START || It.Id == ID_PAUSE || It.Id == ID_STOP)
		{
			continue;
		}

		float H2 = It.R.bottom - It.R.top;
		float Rad = H2 / 2.0f;
		bool Hover = (gHover == It.Id) && !It.Disabled;

		if (It.Id == ID_OPEN || It.Id == ID_BROWSE)
		{
			FillRound(Rt, It.R, Rad, Hover ? gBrushPillHover : gBrushPillBg);
			Text(Rt, It.Text, It.R, gFmtSmall, It.Disabled ? gBrushDisabledText : gBrushText);
			continue;
		}

		if (It.Toggle)
		{
			FillRound(Rt, It.R, Rad, It.Selected ? gBrushAccent : (Hover ? gBrushPillHover : gBrushPillBg));
			if (It.Selected && It.Disabled)
			{
				gBrushAccent->SetOpacity(0.45f);
				Text(Rt, It.Text, It.R, gFmtPill, gBrushWhite);
				gBrushAccent->SetOpacity(1.0f);
			}
			else
			{
				Text(Rt, It.Text, It.R, gFmtPill, It.Selected ? gBrushWhite : (It.Disabled ? gBrushDisabledText : gBrushText));
			}
			continue;
		}

		FillRound(Rt, It.R, Rad, It.Selected ? gBrushAccent : (Hover ? gBrushPillHover : gBrushPillBg));
		if (It.Selected && It.Disabled)
		{
			gBrushAccent->SetOpacity(0.45f);
			Text(Rt, It.Text, It.R, gFmtPill, gBrushWhite);
			gBrushAccent->SetOpacity(1.0f);
		}
		else
		{
			Text(Rt, It.Text, It.R, gFmtPill, It.Selected ? gBrushWhite : (It.Disabled ? gBrushDisabledText : gBrushText));
		}
	}
}

static void Draw()
{
	if (!gRt)
	{
		CreateUiResources();
		if (!gRt)
		{
			return;
		}
	}

	gRt->BeginDraw();
	DrawScene();
	HRESULT Hr = gRt->EndDraw();
	if (Hr == (HRESULT)D2DERR_RECREATE_TARGET)
	{
		ReleaseUiResources();
	}
}

// =====================================================================
// hit testing
// =====================================================================

static int HitTest(int PxX, int PxY)
{
	float Dpi = GetDpiForWindow(gWnd) / 96.0f;
	if (Dpi <= 0)
	{
		Dpi = gScale > 0 ? gScale : 1.0f;
	}
	float X = PxX / Dpi;
	float Y = PxY / Dpi;

	for (const UiItem& It : gItems)
	{
		if (X >= It.R.left && X <= It.R.right && Y >= It.R.top && Y <= It.R.bottom)
		{
			return It.Disabled ? -It.Id : It.Id;
		}
	}
	return ID_NONE;
}

// =====================================================================
// actions
// =====================================================================

static void BrowseOutputDir()
{
	IFileDialog* Dialog = nullptr;
	if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Dialog))))
	{
		return;
	}

	DWORD Flags;
	Dialog->GetOptions(&Flags);
	Dialog->SetOptions(Flags | FOS_PICKFOLDERS);
	if (SUCCEEDED(Dialog->Show(gWnd)))
	{
		IShellItem* Item = nullptr;
		if (SUCCEEDED(Dialog->GetResult(&Item)))
		{
			PWSTR Path = nullptr;
			if (SUCCEEDED(Item->GetDisplayName(SIGDN_FILESYSPATH, &Path)))
			{
				gOutputDir = Path;
				SaveConfig();
				CoTaskMemFree(Path);
			}
			Item->Release();
		}
	}
	Dialog->Release();
	UpdateMainWindow();
}

static void HandleClick(int Id)
{
	switch (Id)
	{
		case ID_START:
			if (!gRecording)
			{
				ApplyCoreSettings();
				if (gModeId == ID_MODE_FULL)
				{
					StartRecordingFullscreen();
				}
				else
				{
					StartRegionSelect();
				}
			}
			break;

		case ID_PAUSE:
			TogglePause();
			break;

		case ID_STOP:
			DoStop();
			break;

		case ID_OPEN:
			if (!gLastFile.empty())
			{
				PIDLIST_ABSOLUTE List;
				if (SUCCEEDED(SHParseDisplayName(gLastFile.c_str(), NULL, &List, 0, NULL)))
				{
					SHOpenFolderAndSelectItems(List, 0, NULL, 0);
					CoTaskMemFree(List);
				}
			}
			break;

		case ID_BROWSE:
			BrowseOutputDir();
			break;

		case ID_MODE_FULL:
		case ID_MODE_REGION:
			gModeId = Id;
			SaveConfig();
			UpdateMainWindow();
			break;

		case ID_CURSOR:
			gShowCursor = !gShowCursor;
			SaveConfig();
			UpdateMainWindow();
			break;

		case ID_FPS_FOLLOW:
		case ID_FPS_60:
		case ID_FPS_30:
			gFpsId = Id;
			SaveConfig();
			UpdateMainWindow();
			break;

		case ID_RES_ORIG:
		case ID_RES_1080:
		case ID_RES_720:
			gResId = Id;
			SaveConfig();
			UpdateMainWindow();
			break;

		case ID_BR_8:
		case ID_BR_16:
		case ID_BR_25:
		case ID_BR_40:
			gBrId = Id;
			SaveConfig();
			UpdateMainWindow();
			break;
	}
}

// =====================================================================
// main window proc
// =====================================================================

static LRESULT CALLBACK WndProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
	if (Message == WM_CREATE)
	{
		SetTimer(Window, 1, 200, NULL);
		return 0;
	}
	else if (Message == WM_DESTROY)
	{
		if (gRecording)
		{
			CoreStop();
		}
		KillTimer(Window, 1);
		UnregisterHotKey(Window, HOT_REC);
		UnregisterHotKey(Window, HOT_PAUSE);
		UnregisterHotKey(Window, HOT_STOP);
		SaveConfig();
		PostQuitMessage(0);
		return 0;
	}
	else if (Message == WM_CLOSE)
	{
		if (gRecording)
		{
			DoStop();
		}
		DestroyWindow(Window);
		return 0;
	}
	else if (Message == WM_ERASEBKGND)
	{
		return 1;
	}
	else if (Message == WM_PAINT)
	{
		ValidateRect(Window, NULL);
		Draw();
		return 0;
	}
	else if (Message == WM_SIZE)
	{
		if (gRt)
		{
			RECT Rc;
			GetClientRect(Window, &Rc);
			gRt->Resize(D2D1::SizeU(Rc.right - Rc.left, Rc.bottom - Rc.top));
		}
		return 0;
	}
	else if (Message == WM_TIMER)
	{
		if (gRecording)
		{
			CoreUpdate();
			gPaused = CoreIsPaused();
		}
		UpdateMainWindow();
		return 0;
	}
	else if (Message == WM_MOUSEMOVE)
	{
		int X = GET_X_LPARAM(LParam);
		int Y = GET_Y_LPARAM(LParam);
		int Id = HitTest(X, Y);
		if (Id != gHover)
		{
			gHover = Id;
			UpdateMainWindow();
		}
		if (!gTrackingMouse && Id != ID_NONE)
		{
			TRACKMOUSEEVENT T = { sizeof(T), TME_LEAVE, Window, 0 };
			TrackMouseEvent(&T);
			gTrackingMouse = true;
		}
		return 0;
	}
	else if (Message == WM_MOUSELEAVE)
	{
		gTrackingMouse = false;
		gHover = ID_NONE;
		UpdateMainWindow();
		return 0;
	}
	else if (Message == WM_SETCURSOR)
	{
		if (LOWORD(LParam) == HTCLIENT)
		{
			POINT Pt;
			GetCursorPos(&Pt);
			ScreenToClient(Window, &Pt);
			int Id = HitTest(Pt.x, Pt.y);
			SetCursor(LoadCursor(NULL, Id != ID_NONE ? IDC_HAND : IDC_ARROW));
			return TRUE;
		}
	}
	else if (Message == WM_LBUTTONDOWN)
	{
		int X = GET_X_LPARAM(LParam);
		int Y = GET_Y_LPARAM(LParam);
		if (gItems.empty())
		{
			Draw();
		}
		int Id = HitTest(X, Y);
		gDownHandled = false;
		if (Id > ID_NONE)
		{
			HandleClick(Id);
			gDownHandled = true;
		}
		return 0;
	}
	else if (Message == WM_LBUTTONUP)
	{
		if (!gDownHandled)
		{
			int X = GET_X_LPARAM(LParam);
			int Y = GET_Y_LPARAM(LParam);
			int Id = HitTest(X, Y);
			if (Id > ID_NONE)
			{
				HandleClick(Id);
			}
		}
		gDownHandled = false;
		return 0;
	}
	else if (Message == WM_HOTKEY)
	{
		if (gOvMode == OV_SELECT)
		{
			// ignore hotkeys during region selection
			return 0;
		}
		if (WParam == HOT_REC)
		{
			if (gRecording)
			{
				DoStop();
			}
			else
			{
				ApplyCoreSettings();
				if (gModeId == ID_MODE_FULL)
				{
					StartRecordingFullscreen();
				}
				else
				{
					StartRegionSelect();
				}
			}
		}
		else if (WParam == HOT_PAUSE)
		{
			TogglePause();
		}
		else if (WParam == HOT_STOP)
		{
			DoStop();
		}
		return 0;
	}
	else if (Message == WM_TREC_CAPTURE_CLOSED)
	{
		DoStop();
		MessageBoxW(gWnd, L"录制源已关闭，录像已自动保存。", APP_TITLE, MB_ICONINFORMATION);
		return 0;
	}
	else if (Message == WM_POWERBROADCAST)
	{
		if (gRecording && WParam == PBT_APMQUERYSUSPEND)
		{
			if (LParam & 1)
			{
				return BROADCAST_QUERY_DENY;
			}
			DoStop();
		}
		return TRUE;
	}
	else if (Message == WM_DPICHANGED)
	{
		const RECT* Sug = (const RECT*)LParam;
		SetWindowPos(Window, NULL, Sug->left, Sug->top, 0, 0,
			SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
		ReleaseUiResources();
		ResizeForDpi();
		UpdateMainWindow();
		return 0;
	}

	return DefWindowProcW(Window, Message, WParam, LParam);
}

// =====================================================================
// entry point
// =====================================================================

static void ResizeForDpi()
{
	float S = GetDpiForWindow(gWnd) / 96.0f;
	int Cw = (int)(400 * S);
	int Ch = (int)(470 * S);

	DWORD Style = (DWORD)GetWindowLongPtrW(gWnd, GWL_STYLE);
	DWORD ExStyle = (DWORD)GetWindowLongPtrW(gWnd, GWL_EXSTYLE);

	RECT R = { 0, 0, Cw, Ch };
	AdjustWindowRectEx(&R, Style, FALSE, ExStyle);

	SetWindowPos(gWnd, NULL, 0, 0, R.right - R.left, R.bottom - R.top,
		SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE, PWSTR, int CmdShow)
{
	gInstance = Instance;

	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	if (!CoreInit())
	{
		MessageBoxW(NULL, L"初始化录屏引擎失败（需要 Windows 10 1903 或更新版本）！", APP_TITLE, MB_ICONERROR);
		return 1;
	}

	CoreSetNotifyHwnd(NULL); // set after window creation

	LoadConfig();
	ApplyCoreSettings();

	WNDCLASSEXW Wc;
	memset(&Wc, 0, sizeof(Wc));
	Wc.cbSize = sizeof(Wc);
	Wc.style = CS_HREDRAW | CS_VREDRAW;
	Wc.lpfnWndProc = WndProc;
	Wc.hInstance = Instance;
	Wc.hIcon = LoadIconW(Instance, MAKEINTRESOURCEW(1));
	Wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	Wc.lpszClassName = L"trec_main";
	Wc.hIconSm = Wc.hIcon;
	RegisterClassExW(&Wc);

	gWnd = CreateWindowExW(0, Wc.lpszClassName, APP_TITLE,
		WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
		CW_USEDEFAULT, CW_USEDEFAULT, 400, 450, NULL, NULL, Instance, NULL);
	if (!gWnd)
	{
		return 1;
	}

	CoreSetNotifyHwnd(gWnd);

	// global hotkeys: try primary combos, fall back when occupied by other apps
	{
		UINT Mod = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
		if (!RegisterHotKey(gWnd, HOT_REC, Mod, 'R'))
		{
			if (RegisterHotKey(gWnd, HOT_REC, Mod, VK_F9)) wcscpy_s(gHotRecText, 64, L"Ctrl+Alt+F9");
			else wcscpy_s(gHotRecText, 64, L"(未注册)");
		}
		if (!RegisterHotKey(gWnd, HOT_PAUSE, Mod, 'P'))
		{
			if (RegisterHotKey(gWnd, HOT_PAUSE, Mod, VK_F10)) wcscpy_s(gHotPauseText, 64, L"Ctrl+Alt+F10");
			else wcscpy_s(gHotPauseText, 64, L"(未注册)");
		}
		if (!RegisterHotKey(gWnd, HOT_STOP, Mod, 'S'))
		{
			if (RegisterHotKey(gWnd, HOT_STOP, Mod, VK_F11)) wcscpy_s(gHotStopText, 64, L"Ctrl+Alt+F11");
			else wcscpy_s(gHotStopText, 64, L"(未注册)");
		}
	}

	// dark title bar (Win11/Win10 1809+)
	BOOL Dark = TRUE;
	DwmSetWindowAttribute(gWnd, 20, &Dark, sizeof(Dark)); // DWMWA_USE_IMMERSIVE_DARK_MODE
	COLORREF Cap = RGB(0x15, 0x16, 0x1B);
	DwmSetWindowAttribute(gWnd, 35, &Cap, sizeof(Cap));   // DWMWA_CAPTION_COLOR
	COLORREF Bor = RGB(0x2B, 0x2E, 0x38);
	DwmSetWindowAttribute(gWnd, 34, &Bor, sizeof(Bor));   // DWMWA_BORDER_COLOR
	COLORREF Txt = RGB(0xE9, 0xEB, 0xF0);
	DwmSetWindowAttribute(gWnd, 36, &Txt, sizeof(Txt));   // DWMWA_TEXT_COLOR

	ResizeForDpi();

	ShowWindow(gWnd, CmdShow);
	UpdateWindow(gWnd);
	ResizeForDpi();
	UpdateMainWindow();

	MSG Msg;
	while (GetMessageW(&Msg, NULL, 0, 0))
	{
		TranslateMessage(&Msg);
		DispatchMessageW(&Msg);
	}

	ReleaseUiResources();
	if (gDW) { gDW->Release(); }
	if (gD2D) { gD2D->Release(); }

	return 0;
}
