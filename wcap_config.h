#pragma once

// Minimal config struct, only fields referenced by wcap_encoder.h / wcap_screen_capture.h

#define CONFIG_VIDEO_H264 0
#define CONFIG_VIDEO_H265 1
#define CONFIG_VIDEO_AV1  2

#define CONFIG_VIDEO_BASE    0
#define CONFIG_VIDEO_MAIN    1
#define CONFIG_VIDEO_HIGH    2
#define CONFIG_VIDEO_MAIN_10 3

#define CONFIG_AUDIO_AAC  0
#define CONFIG_AUDIO_FLAC 1

typedef struct
{
	BOOL HardwareEncoder;
	BOOL HardwarePreferIntegrated;

	BOOL OpenFolder;
	BOOL FragmentedOutput;

	BOOL GammaCorrectResize;
	BOOL ImprovedColorConversion;
	DWORD VideoCodec;
	DWORD VideoProfile;
	DWORD VideoMaxWidth;
	DWORD VideoMaxHeight;
	DWORD VideoMaxFramerate;
	DWORD VideoBitrate;

	BOOL CaptureAudio;
	BOOL ApplicationLocalAudio;
	DWORD AudioCodec;
	DWORD AudioChannels;
	DWORD AudioSamplerate;
	DWORD AudioBitrate;
}
Config;
