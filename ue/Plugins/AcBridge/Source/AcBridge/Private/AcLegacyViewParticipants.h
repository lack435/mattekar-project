#pragma once

// UAcLegacyViewDomain's two file-local input participants, extracted from
// AcLegacyViewDomain.cpp. They stay in the global namespace because the public
// AcLegacyViewDomain.h forward-declares them by simple name and the domain holds
// them as members. Neither is friended: both reach the domain through its public
// API via a weak Owner pointer. Class bodies live here; method bodies live in
// AcLegacyViewParticipants.cpp.

#include "CoreMinimal.h"
#include "InputCoreTypes.h"                        // FKey
#include "Framework/Application/IInputProcessor.h" // IInputProcessor

#if PLATFORM_WINDOWS
#include "Windows/WindowsApplication.h"            // IWindowsMessageHandler, HWND/WPARAM/LPARAM
#endif

class UAcLegacyViewDomain;
class FSlateApplication;
class ICursor;
struct FKeyEvent;
struct FPointerEvent;

// The ADR 0022 Original-View input preprocessor. While the view is active it
// arbitrates every Slate key/mouse event before ownership changes, forwarding to
// the domain's HandleClient* API. The Shift+Escape / Shift+Tilde shell chord is
// held back so the platform shell still sees it.
class FAcLegacyViewInputPreprocessor final : public IInputProcessor
{
public:
	explicit FAcLegacyViewInputPreprocessor(UAcLegacyViewDomain* InOwner)
		: Owner(InOwner) {}
	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override;
	virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override;
	virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override;
	virtual bool HandleMouseButtonDownEvent(FSlateApplication&,
		const FPointerEvent& Event) override;
	virtual bool HandleMouseButtonUpEvent(FSlateApplication&,
		const FPointerEvent& Event) override;
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication&,
		const FPointerEvent& Event) override;
	virtual bool HandleMouseMoveEvent(FSlateApplication&,
		const FPointerEvent& Event) override;
	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication&,
		const FPointerEvent& Event, const FPointerEvent*) override;
	virtual const TCHAR* GetDebugName() const override;
private:
	TWeakObjectPtr<UAcLegacyViewDomain> Owner;
	TSet<FKey> ShellChordKeys;
};

#if PLATFORM_WINDOWS
// Observes native WM_CHAR/WM_IME_* messages and mirrors them to the domain's
// HandleNativeTextMessage so IME composition reaches the legacy client. Observe
// and mirror only -- always returns false so the platform application still
// handles the message.
class FAcLegacyViewWindowsMessageHandler final : public IWindowsMessageHandler
{
public:
	explicit FAcLegacyViewWindowsMessageHandler(UAcLegacyViewDomain* InOwner)
		: Owner(InOwner) {}
	virtual bool ProcessMessage(HWND WindowHandle, uint32 Message, WPARAM WParam,
		LPARAM LParam, int32&) override;
private:
	TWeakObjectPtr<UAcLegacyViewDomain> Owner;
};
#else
class FAcLegacyViewWindowsMessageHandler {};
#endif
