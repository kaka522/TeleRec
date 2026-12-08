@echo off
setlocal enabledelayedexpansion

if "%PROCESSOR_ARCHITECTURE%" equ "AMD64" (
  set HOST_ARCH=x64
) else (
  set HOST_ARCH=x64
)

where /Q cl.exe || (
  set __VSCMD_ARG_NO_LOGO=1
  for /f "tokens=*" %%i in ('"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Workload.NativeDesktop -property installationPath') do set VS=%%i
  if "!VS!" equ "" (
    echo ERROR: Visual Studio installation not found
    exit /b 1
  )
  call "!VS!\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=%HOST_ARCH% -startdir=none -no_logo || exit /b 1
)

set CL=/GL /O1 /Oi /DNDEBUG /GS- /utf-8
set LINK=/LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO synchronization.lib runtimeobject.lib wmcodecdspuuid.lib

cl /nologo /std:c11 /experimental:c11atomics /W3 /c tele_rec_core.c || exit /b 1
cl /nologo /std:c++17 /EHsc /W3 /c tele_rec_ui.cpp || exit /b 1
rc.exe /nologo tele_rec.rc || exit /b 1

cl /nologo /Fe:TeleRec.exe tele_rec_core.obj tele_rec_ui.obj tele_rec.res /link /SUBSYSTEM:WINDOWS || exit /b 1

del *.obj *.res >nul
echo Build OK: TeleRec.exe
