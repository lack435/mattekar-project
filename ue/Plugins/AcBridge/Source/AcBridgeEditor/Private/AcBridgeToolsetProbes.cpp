#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"

#include "MattekarGameViewportClient.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/PlatformProcess.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SWindow.h"
#include "SWebBrowser.h"
#include "WebBrowserModule.h"
#include "IWebBrowserSingleton.h"
#include "IWebBrowserWindow.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

using AcBridgeToolsetPrivate::RaiseError;
using AcBridgeToolsetPrivate::GetActiveWorld;

namespace
{
	TSharedPtr<SWindow> CursorP0BrowserWindow;
	TSharedPtr<SWebBrowser> CursorP0BrowserWidget;
	TSharedPtr<IWebBrowserWindow> CursorP0BrowserClaimant;

	const FString CursorP0BrowserHtml = TEXT(
		"<html><body style='margin:0;background:#222;color:white;cursor:all-scroll;font:24px sans-serif'>"
		"<div style='height:100vh;display:flex;align-items:center;justify-content:center'>"
		"CEF Custom cursor claimant</div></body></html>");

	uint64 SampleCustomCursorHandle()
	{
#if PLATFORM_WINDOWS
		const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor();
		if (!Cursor.IsValid())
		{
			return 0;
		}
		using FGetCursorFunction = HCURSOR(WINAPI*)();
		static void* User32Handle = FPlatformProcess::GetDllHandle(TEXT("user32.dll"));
		static const FGetCursorFunction GetCursorFunction = User32Handle != nullptr
			? reinterpret_cast<FGetCursorFunction>(
				FPlatformProcess::GetDllExport(User32Handle, TEXT("GetCursor")))
			: nullptr;
		if (GetCursorFunction == nullptr)
		{
			return 0;
		}
		const EMouseCursor::Type PreviousType = Cursor->GetType();
		Cursor->SetType(EMouseCursor::Custom);
		const uint64 Handle = reinterpret_cast<uint64>(GetCursorFunction());
		Cursor->SetType(PreviousType);
		return Handle;
#else
		return 0;
#endif
	}

}

FString UAcBridgeToolset::ControlCursorP0Browser(const FString& Action)
{
	if (!FSlateApplication::IsInitialized())
	{
		RaiseError(TEXT("Slate is not initialized."));
		return TEXT("no Slate");
	}
	if (Action.Equals(TEXT("open"), ESearchCase::IgnoreCase))
	{
		if (!CursorP0BrowserWindow.IsValid())
		{
			IWebBrowserModule* BrowserModule =
				FModuleManager::LoadModulePtr<IWebBrowserModule>(TEXT("WebBrowser"));
			if (BrowserModule == nullptr || !BrowserModule->IsWebModuleAvailable())
			{
				RaiseError(TEXT("CEF web browser module is unavailable."));
				return TEXT("CEF unavailable");
			}
			FCreateBrowserWindowSettings BrowserSettings;
			BrowserSettings.InitialURL = TEXT("about:blank");
			BrowserSettings.ContentsToLoad = TOptional<FString>(CursorP0BrowserHtml);
			CursorP0BrowserClaimant = BrowserModule->GetSingleton()->CreateBrowserWindow(BrowserSettings);
			if (!CursorP0BrowserClaimant.IsValid())
			{
				RaiseError(TEXT("CEF browser window creation failed."));
				return TEXT("CEF creation failed");
			}
			SAssignNew(CursorP0BrowserWidget, SWebBrowser, CursorP0BrowserClaimant)
				.ShowControls(false);
			SAssignNew(CursorP0BrowserWindow, SWindow)
				.Title(FText::FromString(TEXT("ADR 0023 CEF Custom claimant")))
				.ClientSize(FVector2D(640.0, 420.0))
				.SupportsMaximize(false)
				.SupportsMinimize(false)
				[
					CursorP0BrowserWidget.ToSharedRef()
				];
			CursorP0BrowserWindow->SetOnWindowClosed(FOnWindowClosed::CreateLambda(
				[](const TSharedRef<SWindow>&)
				{
					CursorP0BrowserWindow.Reset();
					CursorP0BrowserWidget.Reset();
					CursorP0BrowserClaimant.Reset();
				}));
			FSlateApplication::Get().AddWindow(CursorP0BrowserWindow.ToSharedRef());
		}
		return TEXT("opened");
	}
	if (Action.Equals(TEXT("close"), ESearchCase::IgnoreCase))
	{
		if (CursorP0BrowserWindow.IsValid())
		{
			CursorP0BrowserWindow->RequestDestroyWindow();
		}
		return TEXT("closed");
	}
	if (Action.Equals(TEXT("load"), ESearchCase::IgnoreCase))
	{
		if (!CursorP0BrowserClaimant.IsValid())
		{
			return TEXT("browser absent");
		}
		CursorP0BrowserClaimant->LoadString(
			CursorP0BrowserHtml, TEXT("http://cursor-p0.mattekar/"));
		return TEXT("load_sent");
	}
	if (Action.Equals(TEXT("claim"), ESearchCase::IgnoreCase))
	{
		if (!CursorP0BrowserClaimant.IsValid() || !CursorP0BrowserWidget.IsValid())
		{
			return TEXT("browser absent");
		}
		const FGeometry Geometry = CursorP0BrowserWidget->GetCachedGeometry();
		const FVector2D LocalCenter = Geometry.GetLocalSize() * 0.5;
		const FVector2D CurrentPosition = Geometry.LocalToAbsolute(LocalCenter);
		const FVector2D LastPosition = CurrentPosition - FVector2D(1.0, 0.0);
		const FPointerEvent MouseMove(
			0, CurrentPosition, LastPosition, TSet<FKey>(), FKey(), 0.0f,
			FSlateApplication::Get().GetModifierKeys());
		CursorP0BrowserClaimant->OnMouseMove(Geometry, MouseMove, false);
		return FString::Printf(TEXT("move_sent initialized=%d loading=%d size=%.0fx%.0f"),
			CursorP0BrowserClaimant->IsInitialized() ? 1 : 0,
			CursorP0BrowserClaimant->IsLoading() ? 1 : 0,
			Geometry.GetLocalSize().X, Geometry.GetLocalSize().Y);
	}
	if (Action.Equals(TEXT("sample"), ESearchCase::IgnoreCase))
	{
		return FString::Printf(TEXT("custom_handle=0x%llx"), SampleCustomCursorHandle());
	}
	if (Action.Equals(TEXT("status"), ESearchCase::IgnoreCase))
	{
		const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor();
		const int32 CursorType = Cursor.IsValid() ? static_cast<int32>(Cursor->GetType()) : -1;
		const UMattekarGameViewportClient* MattekarViewport =
			GEngine != nullptr ? Cast<UMattekarGameViewportClient>(GEngine->GameViewport) : nullptr;
		return FString::Printf(TEXT("browser=%d initialized=%d loading=%d platform_type=%d viewport={%s}"),
			CursorP0BrowserWindow.IsValid() ? 1 : 0,
			CursorP0BrowserClaimant.IsValid() && CursorP0BrowserClaimant->IsInitialized() ? 1 : 0,
			CursorP0BrowserClaimant.IsValid() && CursorP0BrowserClaimant->IsLoading() ? 1 : 0,
			CursorType,
			MattekarViewport != nullptr ? *MattekarViewport->DescribeP0State() : TEXT("absent"));
	}
	RaiseError(TEXT("cursor P0 browser action must be open, close, load, claim, sample, or status."));
	return TEXT("invalid action");
}
