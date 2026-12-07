#include "AcWindowsApplication.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsApplication.h"
#endif

static TWeakPtr<GenericApplication> GNativeApplication;
static FDelegateHandle GPostEngineInitHandle;

static void CaptureNow()
{
#if PLATFORM_WINDOWS
	// FWindowsPlatformApplicationMisc::CreateApplication makes an FNullApplication under -RenderOffScreen.
	if (FSlateApplication::IsInitialized() && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffScreen")))
	{
		GNativeApplication = FSlateApplication::Get().GetPlatformApplication();
	}
#endif
}

void AcWindowsApplication::CaptureAtStartup()
{
	if (FSlateApplication::IsInitialized())
	{
		CaptureNow();
	}
	else if (!GPostEngineInitHandle.IsValid())
	{
		GPostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(&CaptureNow);
	}
}

TSharedPtr<FWindowsApplication> AcWindowsApplication::Find()
{
#if PLATFORM_WINDOWS
	return StaticCastSharedPtr<FWindowsApplication>(GNativeApplication.Pin());
#else
	return nullptr;
#endif
}

bool AcWindowsApplication::IsOverridden()
{
	const TSharedPtr<GenericApplication> Native = GNativeApplication.Pin();
	return Native.IsValid() && FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().GetPlatformApplication() != Native;
}

void AcWindowsApplication::Shutdown()
{
	if (GPostEngineInitHandle.IsValid())
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(GPostEngineInitHandle);
		GPostEngineInitHandle.Reset();
	}
	GNativeApplication.Reset();
}
