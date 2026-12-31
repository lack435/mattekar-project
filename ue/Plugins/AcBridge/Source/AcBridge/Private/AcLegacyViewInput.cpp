// Client input-translation slice of UAcLegacyViewDomain, split verbatim out of
// AcLegacyViewDomain.cpp (which sat at the 1500-line hygiene ceiling). This owns every path that
// turns UE/Slate/Win32 input into the client's own AcLegacyInputEvent queue while Original View is
// active: keyboard and the exclusive physical-key gate, mouse buttons/move/wheel, IME composition
// (the Win32 WM_IME_* + imm.h path), focus transitions, the coordinate/IME/reserved-toggle probes,
// exclusive-input registration, and the Windows raw-message handler. The frame/tick, enter/exit,
// audio, certification and performance-accessor methods stay in AcLegacyViewDomain.cpp. Every method
// here is a UAcLegacyViewDomain member declared in the shared header, so this is pure code motion.

#include "AcLegacyViewDomain.h"

#include "AcLegacyViewParticipants.h"
#include "AcLegacyViewPerformance.h"
#include "AcLegacyViewSurface.h"
#include "AcLegacyViewUtilities.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcAudioDomain.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcClientWindowInput.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcOverlayComposite.h"
#include "AcTeleportGate.h"
#include "AcTargetHud.h"
#include "AcWindowsApplication.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "InputCoreTypes.h"
#include "RenderingThread.h"
#include "RenderTimer.h"
#include "DynamicRHI.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Text/STextBlock.h"

THIRD_PARTY_INCLUDES_START
#include "ac_legacy_frame_policy.h"
#include "ac_legacy_input_policy.h"
THIRD_PARTY_INCLUDES_END

#if PLATFORM_WINDOWS
#include "Windows/WindowsApplication.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include <imm.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

void UAcLegacyViewDomain::RequestDeferredInputExit(const TCHAR* Reason)
{
	// Slate preprocessors and IWindowsMessageHandler instances are iterated
	// during input dispatch. Removing either callback in place is unsafe. Record
	// the fail-closed reason now; the domain tick performs idempotent teardown.
	if (PendingInputExitReason.IsEmpty())
	{
		PendingInputExitReason = Reason;
	}
}

bool UAcLegacyViewDomain::HandleExclusivePhysicalKey(const FKey& Key, bool bDown)
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		const FModifierKeysState Modifiers = FSlateApplication::IsInitialized()
			? FSlateApplication::Get().GetModifierKeys()
			: FModifierKeysState();
		return Input->NotifyLegacyViewPhysicalKey(Key, bDown, Modifiers);
	}
	return false;
}

bool UAcLegacyViewDomain::QueueLegacyEvent(AcLegacyInputEvent Event,
	uint32* OutSequence)
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	uint32 Sequence = 0u;
	if (Writer == nullptr || (!Writer->IsConnected() && !Writer->EnsureOpen()) ||
		!Writer->SubmitLegacyInput(Event, Sequence))
	{
		return false;
	}
	if (OutSequence) *OutSequence = Sequence;
	return true;
}

bool UAcLegacyViewDomain::HandleClientKey(const FKeyEvent& Event, bool bDown)
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		if (Input->NotifyLegacyViewPhysicalKey(
			Event.GetKey(), bDown, Event.GetModifierKeys(), Event.IsRepeat()))
		{
			return true;
		}
	}
#if PLATFORM_WINDOWS
	const FAcClientKeyMessage Packed = AcPackKeyMessage(Event, bDown);
	if (Packed.Message == 0u) return true;
	AcLegacyInputEvent Legacy = {};
	Legacy.bridge_epoch = CurrentBridgeEpoch;
	Legacy.mode_generation = ModeGeneration;
	Legacy.type = AC_LEGACY_INPUT_WINDOW;
	Legacy.message = Packed.Message;
	Legacy.wparam = Packed.VirtualKey;
	Legacy.lparam = Packed.LParam;
	if (Event.IsRepeat()) Legacy.flags |= AC_LEGACY_INPUT_EVENT_REPEAT;
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const bool bReservedToggle = Input &&
		Input->MatchesCommittedAction(AcLegacyViewPrivate::OriginalViewToggleAction, Event);
	if (bReservedToggle)
	{
		Legacy.flags |= AC_LEGACY_INPUT_EVENT_RESERVED_TOGGLE;
	}
	const double SourceSeconds = FPlatformTime::Seconds();
	uint32 Sequence = 0u;
	if (!QueueLegacyEvent(Legacy, &Sequence))
		RequestDeferredInputExit(TEXT("input_queue_unavailable"));
	else if (bDown && !Event.IsRepeat())
	{
		if (bReservedToggle) TracedInputSequences.Add(Sequence);
		TracedInputStartSeconds.Add(Sequence, SourceSeconds);
	}
#endif
	return true;
}

bool UAcLegacyViewDomain::ScreenToClient(const FVector2D& Screen,
	int32& OutX, int32& OutY, bool bRequireInside) const
{
	if (!Surface || !Surface->HasFrameImage() || !FrameScratch || FrameScratch->Width == 0u ||
		FrameScratch->Height == 0u) return false;
	const FVector2D Local = Surface->GetFrameImageGeometry().AbsoluteToLocal(Screen);
	OutX = FMath::FloorToInt(Local.X);
	OutY = FMath::FloorToInt(Local.Y);
	const bool bInside = OutX >= 0 && OutY >= 0 &&
		OutX < static_cast<int32>(FrameScratch->Width) &&
		OutY < static_cast<int32>(FrameScratch->Height);
	if (bRequireInside) return bInside;
	OutX = FMath::Clamp(OutX, 0, static_cast<int32>(FrameScratch->Width) - 1);
	OutY = FMath::Clamp(OutY, 0, static_cast<int32>(FrameScratch->Height) - 1);
	return true;
}

FString UAcLegacyViewDomain::RunCoordinateMappingProbe() const
{
	if (Mode != EAcLegacyViewMode::Original || !Surface || !Surface->HasFrameImage() ||
		!FrameScratch || FrameScratch->Width == 0u || FrameScratch->Height == 0u)
	{
		return TEXT("ERROR original_view_not_ready");
	}
	const FGeometry Geometry = Surface->GetFrameImageGeometry();
	const FVector2D LocalCenter = Geometry.GetLocalSize() * 0.5f;
	const FVector2D ScreenCenter = Geometry.LocalToAbsolute(LocalCenter);
	int32 ClientX = 0;
	int32 ClientY = 0;
	const bool bMapped = ScreenToClient(ScreenCenter, ClientX, ClientY, true);
	const int32 ExpectedX = static_cast<int32>(FrameScratch->Width / 2u);
	const int32 ExpectedY = static_cast<int32>(FrameScratch->Height / 2u);
	const bool bPass = bMapped && FMath::Abs(ClientX - ExpectedX) <= 1 &&
		FMath::Abs(ClientY - ExpectedY) <= 1;
	const float ApplicationScale = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetApplicationScale() : 0.0f;
	return FString::Printf(
		TEXT("%s application_scale=%.3f layout_scale=%.3f local=%.3f,%.3f ")
		TEXT("screen=%.3f,%.3f client=%d,%d expected=%d,%d"),
		bPass ? TEXT("OK") : TEXT("ERROR"), ApplicationScale,
		Geometry.GetAccumulatedLayoutTransform().GetScale(),
		LocalCenter.X, LocalCenter.Y, ScreenCenter.X, ScreenCenter.Y,
		ClientX, ClientY, ExpectedX, ExpectedY);
}

bool UAcLegacyViewDomain::HandleClientMouseButton(const FPointerEvent& Event,
	bool bDown, bool bDoubleClick)
{
	if (HandleExclusivePhysicalKey(Event.GetEffectingButton(), bDown))
	{
		return true;
	}
	if (bDown && Event.GetEffectingButton() == EKeys::LeftMouseButton &&
		FSlateApplication::IsInitialized())
	{
		// The full-screen image is intentionally hit-test-invisible, so Slate
		// would otherwise leave keyboard focus in an editor console/chat widget.
		// Original View owns the ensuing keyboard stream after any client click.
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Mouse);
	}
#if PLATFORM_WINDOWS
	FAcClientMouseButton Button;
	if (!AcMapMouseButton(Event.GetEffectingButton(), Button)) return true;
	int32 X = 0, Y = 0;
	if (!ScreenToClient(Event.GetScreenSpacePosition(), X, Y, bDown)) return true;
	if (bDown) HeldMouseButtons |= Button.Mask;
	else HeldMouseButtons &= ~Button.Mask;
	uint32 Mk = HeldMouseButtons;
	if (Event.GetModifierKeys().IsShiftDown()) Mk |= MK_SHIFT;
	if (Event.GetModifierKeys().IsControlDown()) Mk |= MK_CONTROL;
	AcLegacyInputEvent Legacy = {};
	Legacy.bridge_epoch = CurrentBridgeEpoch;
	Legacy.mode_generation = ModeGeneration;
	Legacy.type = AC_LEGACY_INPUT_WINDOW;
	Legacy.message = bDown
		? (bDoubleClick ? Button.DoubleClick : Button.Down) : Button.Up;
	Legacy.wparam = Mk;
	Legacy.lparam = AcPackClientPoint(X, Y);
	Legacy.client_x = X;
	Legacy.client_y = Y;
	const double SourceSeconds = FPlatformTime::Seconds();
	uint32 Sequence = 0u;
	if (!QueueLegacyEvent(Legacy, &Sequence))
	{
		RequestDeferredInputExit(TEXT("input_queue_unavailable"));
		return true;
	}
	if (bDown)
	{
		TracedInputSequences.Add(Sequence);
		TracedInputStartSeconds.Add(Sequence, SourceSeconds);
	}
	if (bDown && Button.Mask == MK_RBUTTON)
	{
		PendingMouseLookSequence = Sequence;
		bWorldMouseLook = false;
		bMouseLookDeltaTraced = false;
	}
	else if (!bDown && Button.Mask == MK_RBUTTON)
	{
		PendingMouseLookSequence = 0u;
		bWorldMouseLook = false;
	}
#endif
	return true;
}

bool UAcLegacyViewDomain::HandleClientMouseMove(const FPointerEvent& Event)
{
#if PLATFORM_WINDOWS
	int32 X = 0, Y = 0;
	if (!ScreenToClient(Event.GetScreenSpacePosition(), X, Y, false)) return true;
	AcLegacyInputEvent Legacy = {};
	Legacy.bridge_epoch = CurrentBridgeEpoch;
	Legacy.mode_generation = ModeGeneration;
	Legacy.client_x = X;
	Legacy.client_y = Y;
	if (bWorldMouseLook && (HeldMouseButtons & MK_RBUTTON) != 0u)
	{
		const FVector2D Delta = Event.GetCursorDelta();
		Legacy.type = AC_LEGACY_INPUT_MOUSE_LOOK;
		Legacy.delta_x = FMath::RoundToInt(Delta.X);
		Legacy.delta_y = FMath::RoundToInt(Delta.Y);
		if (!bMouseLookDeltaTraced)
		{
			UE_LOG(LogAcLegacyView, Display,
				TEXT("mouse_look first_delta dx=%d dy=%d held=0x%X"),
				Legacy.delta_x, Legacy.delta_y, HeldMouseButtons);
			bMouseLookDeltaTraced = true;
		}
		if (Legacy.delta_x == 0 && Legacy.delta_y == 0) return true;
	}
	else
	{
		uint32 Mk = HeldMouseButtons;
		if (Event.GetModifierKeys().IsShiftDown()) Mk |= MK_SHIFT;
		if (Event.GetModifierKeys().IsControlDown()) Mk |= MK_CONTROL;
		Legacy.type = AC_LEGACY_INPUT_WINDOW;
		Legacy.message = WM_MOUSEMOVE;
		Legacy.wparam = Mk;
		Legacy.lparam = AcPackClientPoint(X, Y);
	}
	if (!QueueLegacyEvent(Legacy))
		RequestDeferredInputExit(TEXT("input_queue_unavailable"));
#endif
	return true;
}

bool UAcLegacyViewDomain::HandleClientMouseWheel(const FPointerEvent& Event)
{
#if PLATFORM_WINDOWS
	int32 X = 0, Y = 0;
	if (!ScreenToClient(Event.GetScreenSpacePosition(), X, Y, true)) return true;
	uint32 Mk = HeldMouseButtons;
	if (Event.GetModifierKeys().IsShiftDown()) Mk |= MK_SHIFT;
	if (Event.GetModifierKeys().IsControlDown()) Mk |= MK_CONTROL;
	const int16 Delta = static_cast<int16>(FMath::RoundToInt(
		Event.GetWheelDelta() * WHEEL_DELTA));
	AcLegacyInputEvent Legacy = {};
	Legacy.bridge_epoch = CurrentBridgeEpoch;
	Legacy.mode_generation = ModeGeneration;
	Legacy.type = AC_LEGACY_INPUT_WINDOW;
	Legacy.message = WM_MOUSEWHEEL;
	Legacy.wparam = static_cast<uint32>(MAKEWPARAM(
		static_cast<WORD>(Mk), static_cast<WORD>(Delta)));
	Legacy.lparam = AcPackClientPoint(X, Y);
	Legacy.client_x = X;
	Legacy.client_y = Y;
	if (!QueueLegacyEvent(Legacy))
		RequestDeferredInputExit(TEXT("input_queue_unavailable"));
#endif
	return true;
}

void UAcLegacyViewDomain::HandleNativeTextMessage(void* WindowHandle,
	uint32 Message, uint64 WParam, int64 LParam)
{
#if PLATFORM_WINDOWS
	if (Mode == EAcLegacyViewMode::Remastered || !bAppFocused) return;
	AcLegacyInputEvent Legacy = {};
	Legacy.bridge_epoch = CurrentBridgeEpoch;
	Legacy.mode_generation = ModeGeneration;
	Legacy.type = AC_LEGACY_INPUT_WINDOW;
	Legacy.message = Message;
	Legacy.wparam = static_cast<uint32>(WParam);
	Legacy.lparam = static_cast<uint32>(LParam);
	if (Message == WM_IME_COMPOSITION &&
		(LParam & (GCS_COMPSTR | GCS_RESULTSTR)) != 0)
	{
		const DWORD StringFlag = (LParam & GCS_RESULTSTR) != 0
			? GCS_RESULTSTR : GCS_COMPSTR;
		const HWND SourceWindow = static_cast<HWND>(WindowHandle);
		const HIMC Context = SourceWindow ? ImmGetContext(SourceWindow) : nullptr;
		if (Context == nullptr)
		{
			RequestDeferredInputExit(TEXT("ime_payload_unavailable"));
			return;
		}
		const LONG ByteCount = ImmGetCompositionStringW(
			Context, StringFlag, nullptr, 0);
		if (ByteCount < 0 || (ByteCount % static_cast<LONG>(sizeof(uint16))) != 0 ||
			ByteCount > static_cast<LONG>(sizeof(Legacy.ime_text)))
		{
			ImmReleaseContext(SourceWindow, Context);
			RequestDeferredInputExit(ByteCount > static_cast<LONG>(sizeof(Legacy.ime_text))
				? TEXT("ime_payload_oversized") : TEXT("ime_payload_unavailable"));
			return;
		}
		if (ByteCount > 0 && ImmGetCompositionStringW(
			Context, StringFlag, Legacy.ime_text, ByteCount) != ByteCount)
		{
			ImmReleaseContext(SourceWindow, Context);
			RequestDeferredInputExit(TEXT("ime_payload_unavailable"));
			return;
		}
		Legacy.ime_count = static_cast<uint32>(ByteCount / sizeof(uint16));
		if (Legacy.ime_count > 0u) Legacy.ime_flags = StringFlag;
		ImmReleaseContext(SourceWindow, Context);
	}
	if (!QueueLegacyEvent(Legacy))
		RequestDeferredInputExit(TEXT("text_queue_unavailable"));
#else
	(void)WindowHandle; (void)Message; (void)WParam; (void)LParam;
#endif
}

bool UAcLegacyViewDomain::RunImePayloadProbe()
{
#if PLATFORM_WINDOWS
	if (Mode != EAcLegacyViewMode::Original || !IsInputReady()) return false;
	if ((InputStatusFlags & AC_LEGACY_INPUT_STATUS_TEXT_MODE) == 0u)
	{
		for (const bool bDown : {true, false})
		{
			const FAcClientKeyMessage Packed = AcPackVirtualKeyMessage(
				VK_RETURN, bDown, false, false);
			AcLegacyInputEvent Enter = {};
			Enter.bridge_epoch = CurrentBridgeEpoch;
			Enter.mode_generation = ModeGeneration;
			Enter.type = AC_LEGACY_INPUT_WINDOW;
			Enter.message = Packed.Message;
			Enter.wparam = Packed.VirtualKey;
			Enter.lparam = Packed.LParam;
			Enter.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC;
			uint32 EnterSequence = 0u;
			if (!QueueLegacyEvent(Enter, &EnterSequence)) return false;
			TracedInputSequences.Add(EnterSequence);
		}
	}
	AcLegacyInputEvent Start = {};
	Start.bridge_epoch = CurrentBridgeEpoch;
	Start.mode_generation = ModeGeneration;
	Start.type = AC_LEGACY_INPUT_WINDOW;
	Start.message = WM_IME_STARTCOMPOSITION;
	Start.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC;
	uint32 StartSequence = 0u;
	if (!QueueLegacyEvent(Start, &StartSequence)) return false;
	TracedInputSequences.Add(StartSequence);

	AcLegacyInputEvent Composition = {};
	Composition.bridge_epoch = CurrentBridgeEpoch;
	Composition.mode_generation = ModeGeneration;
	Composition.type = AC_LEGACY_INPUT_WINDOW;
	Composition.message = WM_IME_COMPOSITION;
	Composition.lparam = GCS_COMPSTR;
	Composition.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC;
	Composition.ime_flags = GCS_COMPSTR;
	Composition.ime_count = 1u;
	Composition.ime_text[0] = 0x00E9u;
	uint32 CompositionSequence = 0u;
	if (!QueueLegacyEvent(Composition, &CompositionSequence)) return false;
	TracedInputSequences.Add(CompositionSequence);

	AcLegacyInputEvent Commit = {};
	Commit.bridge_epoch = CurrentBridgeEpoch;
	Commit.mode_generation = ModeGeneration;
	Commit.type = AC_LEGACY_INPUT_WINDOW;
	Commit.message = WM_IME_CHAR;
	Commit.wparam = 0x00E9u;
	Commit.lparam = 1u;
	Commit.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC;
	uint32 CommitSequence = 0u;
	if (!QueueLegacyEvent(Commit, &CommitSequence)) return false;
	TracedInputSequences.Add(CommitSequence);

	AcLegacyInputEvent End = {};
	End.bridge_epoch = CurrentBridgeEpoch;
	End.mode_generation = ModeGeneration;
	End.type = AC_LEGACY_INPUT_WINDOW;
	End.message = WM_IME_ENDCOMPOSITION;
	End.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC;
	uint32 EndSequence = 0u;
	if (!QueueLegacyEvent(End, &EndSequence)) return false;
	TracedInputSequences.Add(EndSequence);
	for (const bool bDown : {true, false})
	{
		const FAcClientKeyMessage Packed = AcPackVirtualKeyMessage(
			VK_ESCAPE, bDown, false, false);
		AcLegacyInputEvent Escape = {};
		Escape.bridge_epoch = CurrentBridgeEpoch;
		Escape.mode_generation = ModeGeneration;
		Escape.type = AC_LEGACY_INPUT_WINDOW;
		Escape.message = Packed.Message;
		Escape.wparam = Packed.VirtualKey;
		Escape.lparam = Packed.LParam;
		Escape.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC;
		uint32 EscapeSequence = 0u;
		if (!QueueLegacyEvent(Escape, &EscapeSequence)) return false;
		TracedInputSequences.Add(EscapeSequence);
	}
	UE_LOG(LogAcLegacyView, Display,
		TEXT("IME payload probe queued start_seq=%u composition_seq=%u commit_seq=%u ")
		TEXT("end_seq=%u units=1 code_unit=0x00E9"),
		StartSequence, CompositionSequence, CommitSequence, EndSequence);
	return true;
#else
	return false;
#endif
}

bool UAcLegacyViewDomain::RunReservedToggleProbe()
{
	if (Mode != EAcLegacyViewMode::Original || !IsInputReady()) return false;
	const FModifierKeysState Modifiers;
	const FKeyEvent Down(EKeys::G, Modifiers, 0, false,
		static_cast<uint32>('g'), static_cast<uint32>('G'));
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (Input == nullptr ||
		!Input->MatchesCommittedAction(AcLegacyViewPrivate::OriginalViewToggleAction, Down))
	{
		return false;
	}
	const FKeyEvent Up(EKeys::G, Modifiers, 0, false,
		static_cast<uint32>('g'), static_cast<uint32>('G'));
	HandleClientKey(Down, true);
	HandleClientKey(Up, false);
	UE_LOG(LogAcLegacyView, Display,
		TEXT("reserved G probe queued through live arbiter generation=%u"), ModeGeneration);
	return true;
}

void UAcLegacyViewDomain::QueueReleaseAll(bool bHardRelease)
{
	if (CurrentBridgeEpoch == 0u || ModeGeneration == 0u) return;
	AcLegacyInputEvent Legacy = {};
	Legacy.bridge_epoch = CurrentBridgeEpoch;
	Legacy.mode_generation = ModeGeneration;
	Legacy.type = AC_LEGACY_INPUT_RELEASE_ALL;
	Legacy.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC |
		(bHardRelease ? AC_LEGACY_INPUT_EVENT_HARD_RELEASE : 0u);
	uint32 Sequence = 0u;
	if (QueueLegacyEvent(Legacy, &Sequence)) TracedInputSequences.Add(Sequence);
	HeldMouseButtons = 0u;
	PendingMouseLookSequence = 0u;
	bWorldMouseLook = false;
	bMouseLookDeltaTraced = false;
}

void UAcLegacyViewDomain::HandleFocusState(bool bFocused)
{
	if (bAppFocused == bFocused) return;
	bAppFocused = bFocused;
	if (!bFocused)
	{
		QueueReleaseAll(true);
	}
	else if (Mode != EAcLegacyViewMode::Remastered)
	{
		TracedInputSequences.Reset();
		TracedInputStartSeconds.Reset();
		PendingMouseLookSequence = 0u;
		bWorldMouseLook = false;
		ModeGeneration = ModeGeneration + 1u == 0u ? 1u : ModeGeneration + 1u;
	}
}

void UAcLegacyViewDomain::RegisterExclusiveInput()
{
	if (ExclusiveInput.IsValid() || !FSlateApplication::IsInitialized()) return;
	ExclusiveInput = MakeShared<FAcLegacyViewInputPreprocessor>(this);
	FSlateApplication::Get().RegisterInputPreProcessor(ExclusiveInput, 0);
}

void UAcLegacyViewDomain::UnregisterExclusiveInput()
{
	if (ExclusiveInput.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(ExclusiveInput);
	}
	ExclusiveInput.Reset();
}

void UAcLegacyViewDomain::RegisterWindowsMessageHandler()
{
#if PLATFORM_WINDOWS
	if (WindowsMessageHandler != nullptr || !FSlateApplication::IsInitialized()) return;
	const TSharedPtr<FWindowsApplication> Windows = AcWindowsApplication::Find();
	if (!Windows.IsValid()) return;
	WindowsMessageHandler = new FAcLegacyViewWindowsMessageHandler(this);
	Windows->AddMessageHandler(*WindowsMessageHandler);
#endif
}

void UAcLegacyViewDomain::UnregisterWindowsMessageHandler()
{
#if PLATFORM_WINDOWS
	if (WindowsMessageHandler == nullptr || !FSlateApplication::IsInitialized())
	{
		delete WindowsMessageHandler;
		WindowsMessageHandler = nullptr;
		return;
	}
	const TSharedPtr<FWindowsApplication> Windows = AcWindowsApplication::Find();
	if (Windows.IsValid()) Windows->RemoveMessageHandler(*WindowsMessageHandler);
	delete WindowsMessageHandler;
	WindowsMessageHandler = nullptr;
#endif
}

void UAcLegacyViewDomain::DrainInputResults()
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	if (Writer == nullptr || (!Writer->IsConnected() && !Writer->EnsureOpen()))
	{
		InputStatusFlags = 0u;
		return;
	}
	TArray<AcLegacyInputResult> Results;
	uint32 CursorDid = ClientCursorDid, CursorSeq = ClientCursorSeq;
	Writer->DrainLegacyInputResults(Results, InputStatusFlags, InputFailure,
		CursorDid, CursorSeq);
	if (CursorSeq != ClientCursorSeq)
	{
		ClientCursorSeq = CursorSeq;
		ClientCursorDid = CursorDid;
	}
	for (const AcLegacyInputResult& Result : Results)
	{
		if (Result.bridge_epoch != CurrentBridgeEpoch ||
			Result.mode_generation != ModeGeneration)
		{
			TracedInputSequences.Remove(Result.sequence);
			TracedInputStartSeconds.Remove(Result.sequence);
			continue;
		}
		if (!AcLegacyInput_ValidateResult(&Result, Result.sequence,
			CurrentBridgeEpoch, ModeGeneration))
		{
			TracedInputSequences.Remove(Result.sequence);
			TracedInputStartSeconds.Remove(Result.sequence);
			SuspendPresentation(TEXT("input_result_invalid"));
			return;
		}
		double SourceSeconds = 0.0;
		const bool bTimedInput = TracedInputStartSeconds.RemoveAndCopyValue(
			Result.sequence, SourceSeconds);
		if (bTimedInput)
		{
			if (Performance) Performance->RecordInputLatency(static_cast<float>(
				(FPlatformTime::Seconds() - SourceSeconds) * 1000.0));
		}
		if (TracedInputSequences.Remove(Result.sequence) > 0)
		{
			UE_LOG(LogAcLegacyView, Display,
				TEXT("input_result seq=%u status=%u flags=0x%X generation=%u cursor=0x%08X"),
				Result.sequence, Result.status, Result.flags,
				Result.mode_generation, Result.cursor_did);
		}
		if (Result.sequence == PendingMouseLookSequence)
		{
			PendingMouseLookSequence = 0u;
			bWorldMouseLook = Result.status == AC_LEGACY_INPUT_RESULT_NOT_CONSUMED &&
				(HeldMouseButtons & MK_RBUTTON) != 0u;
			UE_LOG(LogAcLegacyView, Display,
				TEXT("mouse_look arbiter seq=%u status=%u held=0x%X active=%d"),
				Result.sequence, Result.status, HeldMouseButtons,
				bWorldMouseLook ? 1 : 0);
		}
		if (Result.status == AC_LEGACY_INPUT_RESULT_TOGGLE &&
			Mode != EAcLegacyViewMode::Remastered)
		{
			RequestExit(TEXT("toggle"), bTimedInput ? SourceSeconds : 0.0);
			return;
		}
		if (Result.status == AC_LEGACY_INPUT_RESULT_FAILED &&
			Mode != EAcLegacyViewMode::Remastered)
		{
			SuspendPresentation(TEXT("input_dispatch_failed"));
			return;
		}
	}
}
