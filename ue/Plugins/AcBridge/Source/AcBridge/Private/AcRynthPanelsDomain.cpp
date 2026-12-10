#include "AcRynthPanelsDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "AcPresentationFrame.h"
#include "AcUiZBands.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "TextureResource.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcRynthPanels, Log, All);

namespace RynthFrames = AcCore::RynthLink;

static TAutoConsoleVariable<bool> CVarRynthPanels(
	TEXT("ac.Rynth.Panels"),
	true,
	TEXT("Show Rynth's panels (RynthLink's \"ui\") over the game while a Rynth is connected. /rui in chat toggles it.\n")
	TEXT("Native backend with ac.Native.RynthLink."),
	ECVF_Default);

static FAutoConsoleCommand GAcRynthPanelsToggle(
	TEXT("ac.Rynth.TogglePanels"),
	TEXT("Turn Rynth's panels off or on (as /rui in chat)."),
	FConsoleCommandDelegate::CreateStatic(&UAcRynthPanelsDomain::TogglePanels));

/** Draws Rynth's latest frame: its triangles, each command clipped and textured as ImGui's draw data says. */
class SAcRynthPanelsCanvas final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcRynthPanelsCanvas) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, UAcRynthPanelsDomain& InDomain)
	{
		Domain = &InDomain;
		SetVisibility(EVisibility::HitTestInvisible);
	}

	FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	int32 OnPaint(const FPaintArgs&, const FGeometry& AllottedGeometry, const FSlateRect&, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle&, bool) const override
	{
		const UAcRynthPanelsDomain* Owner = Domain.Get();
		const FAcRynthUiFrameRef Frame = Owner ? Owner->GetFrame() : nullptr;
		if (!Frame || !Owner->IsShowing() || !FSlateApplication::IsInitialized())
		{
			return LayerId;
		}
		FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer();
		if (!Renderer)
		{
			return LayerId;
		}
		// Rynth's coordinates are pixels from the area's top left; the geometry's own units are those over its scale.
		const float Scale = AllottedGeometry.Scale > 0.0f ? AllottedGeometry.Scale : 1.0f;
		const FSlateRenderTransform PixelToRender = Concatenate(FScale2f(1.0f / Scale), AllottedGeometry.GetAccumulatedRenderTransform());
		const FVector2D AbsolutePosition = AllottedGeometry.GetAbsolutePosition();
		const FVector2f Origin(AbsolutePosition);
		TArray<FSlateVertex> ListVertices;
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;
		// Per list vertex: the last command that used it and where it sits in that command's vertices.
		TArray<uint32> VertexCommand;
		TArray<SlateIndex> VertexSlot;
		uint32 CommandNumber = 0;
		for (const RynthFrames::FUiDrawList& List : Frame->Lists)
		{
			const int32 VertexCount = static_cast<int32>(List.Vertices.size());
			ListVertices.Reset(VertexCount);
			for (const RynthFrames::FUiVertex& Source : List.Vertices)
			{
				ListVertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(PixelToRender, FVector2f(Source.X, Source.Y),
					FVector2f(Source.U, Source.V), FColor(Source.R, Source.G, Source.B, Source.A)));
			}
			VertexCommand.Reset(VertexCount);
			VertexCommand.AddZeroed(VertexCount);
			VertexSlot.SetNumUninitialized(VertexCount);
			for (const RynthFrames::FUiCommand& Command : List.Commands)
			{
				const FSlateBrush* Brush = Owner->FindBrush(Command.Texture);
				if (!Brush || !Command.ElementCount)
				{
					continue;
				}
				const FSlateResourceHandle Handle = Renderer->GetResourceHandle(*Brush);
				if (!Handle.IsValid())
				{
					continue;
				}
				const FSlateRect Clip(Origin.X + Command.ClipX0, Origin.Y + Command.ClipY0, Origin.X + Command.ClipX1,
					Origin.Y + Command.ClipY1);
				if (Clip.Right <= Clip.Left || Clip.Bottom <= Clip.Top)
				{
					continue;
				}
				// Only the vertices this command's indices name, so a command costs its own size, never the list's.
				++CommandNumber;
				Vertices.Reset();
				Indices.Reset(Command.ElementCount);
				for (uint32 Index = Command.IndexOffset; Index < Command.IndexOffset + Command.ElementCount; ++Index)
				{
					const int32 Vertex = static_cast<int32>(Command.VertexOffset + List.Indices[Index]);
					if (VertexCommand[Vertex] != CommandNumber)
					{
						VertexCommand[Vertex] = CommandNumber;
						VertexSlot[Vertex] = static_cast<SlateIndex>(Vertices.Add(ListVertices[Vertex]));
					}
					Indices.Add(VertexSlot[Vertex]);
				}
				OutDrawElements.PushClip(FSlateClippingZone(Clip));
				FSlateDrawElement::MakeCustomVerts(OutDrawElements, LayerId, Handle, Vertices, Indices, nullptr, 0, 0);
				OutDrawElements.PopClip();
			}
		}
		return LayerId;
	}

private:
	TWeakObjectPtr<UAcRynthPanelsDomain> Domain;
};

/**
 * Typed characters reach only the focused widget, so while a Rynth text box wants them this zero-size widget holds
 * the keyboard focus and passes them on. It takes no space, so it never stands in the way of a click.
 */
class SAcRynthTextSink final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcRynthTextSink) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&, UAcRynthPanelsDomain& InDomain) { Domain = &InDomain; }

	FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	bool SupportsKeyboardFocus() const override { return true; }

	int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32 LayerId,
		const FWidgetStyle&, bool) const override
	{
		return LayerId;
	}

	FReply OnKeyChar(const FGeometry&, const FCharacterEvent& Event) override
	{
		if (UAcRynthPanelsDomain* Owner = Domain.Get())
		{
			Owner->HandleCharacter(Event);
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

private:
	TWeakObjectPtr<UAcRynthPanelsDomain> Domain;
};

/** Ahead of the game's input: hands each mouse and key event to the domain, which says whether Rynth takes it. */
class FAcRynthPanelsInput final : public IInputProcessor
{
public:
	explicit FAcRynthPanelsInput(UAcRynthPanelsDomain& InDomain) : Domain(&InDomain) {}

	void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}

	bool HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent& Event) override
	{
		UAcRynthPanelsDomain* Owner = Domain.Get();
		return Owner && Owner->HandlePointerMove(Event);
	}

	bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent& Event) override
	{
		UAcRynthPanelsDomain* Owner = Domain.Get();
		return Owner && Owner->HandleMouseButton(Event, true);
	}

	bool HandleMouseButtonDoubleClickEvent(FSlateApplication&, const FPointerEvent& Event) override
	{
		// ImGui finds its own double clicks: this is another press.
		UAcRynthPanelsDomain* Owner = Domain.Get();
		return Owner && Owner->HandleMouseButton(Event, true);
	}

	bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent& Event) override
	{
		UAcRynthPanelsDomain* Owner = Domain.Get();
		return Owner && Owner->HandleMouseButton(Event, false);
	}

	bool HandleMouseWheelOrGestureEvent(FSlateApplication&, const FPointerEvent& Event, const FPointerEvent* Gesture) override
	{
		UAcRynthPanelsDomain* Owner = Domain.Get();
		return !Gesture && Owner && Owner->HandleWheel(Event);
	}

	bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		UAcRynthPanelsDomain* Owner = Domain.Get();
		return Owner && Owner->HandleKey(Event, true);
	}

	bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		UAcRynthPanelsDomain* Owner = Domain.Get();
		return Owner && Owner->HandleKey(Event, false);
	}

	const TCHAR* GetDebugName() const override { return TEXT("AcRynthPanels"); }

private:
	TWeakObjectPtr<UAcRynthPanelsDomain> Domain;
};

#if !UE_BUILD_SHIPPING
static UAcRynthPanelsDomain* FindRynthPanels(UWorld* World)
{
	auto FromWorld = [](UWorld* Candidate) -> UAcRynthPanelsDomain*
	{
		UAcBridgeSubsystem* Bridge = Candidate ? Candidate->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge ? Bridge->GetDomain<UAcRynthPanelsDomain>() : nullptr;
	};
	if (UAcRynthPanelsDomain* Found = FromWorld(World))
	{
		return Found;
	}
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game)
			{
				if (UAcRynthPanelsDomain* Found = FromWorld(Context.World()))
				{
					return Found;
				}
			}
		}
	}
	return nullptr;
}

// Development: a pointer move, or a left click, at pixel X Y of Rynth's area through Slate's own input path (the
// preprocessors included), so the panels can be checked without a mouse. Rynth needs a frame after a move to say
// its window is under the pointer, so move first and click a moment later.
static void RunRynthPointer(const TArray<FString>& Args, UWorld* World, bool bClick)
{
	UAcRynthPanelsDomain* Panels = FindRynthPanels(World);
	FVector2D Screen = FVector2D::ZeroVector;
	if (!Panels || !FSlateApplication::IsInitialized() || Args.Num() != 2 || !LexTryParseString(Screen.X, *Args[0])
		|| !LexTryParseString(Screen.Y, *Args[1]) || !Panels->AreaToScreen(Screen))
	{
		UE_LOG(LogAcRynthPanels, Warning, TEXT("ac.Rynth.%s: needs X Y and Rynth's panels showing"),
			bClick ? TEXT("Click") : TEXT("Pointer"));
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const FModifierKeysState Modifiers;
	Slate.ProcessMouseMoveEvent(FPointerEvent(0, 0, Screen, Screen, TSet<FKey>(), EKeys::Invalid, 0.0f, Modifiers));
	if (bClick)
	{
		TSet<FKey> Pressed;
		Pressed.Add(EKeys::LeftMouseButton);
		Slate.ProcessMouseButtonDownEvent(nullptr,
			FPointerEvent(0, 0, Screen, Screen, Pressed, EKeys::LeftMouseButton, 0.0f, Modifiers));
		Slate.ProcessMouseButtonUpEvent(
			FPointerEvent(0, 0, Screen, Screen, TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, Modifiers));
	}
	UE_LOG(LogAcRynthPanels, Log, TEXT("ac.Rynth.%s %s %s sent"), bClick ? TEXT("Click") : TEXT("Pointer"), *Args[0], *Args[1]);
}

static FAutoConsoleCommandWithWorldAndArgs GAcRynthPointerCommand(
	TEXT("ac.Rynth.Pointer"),
	TEXT("Development: move the pointer to pixel X Y of Rynth's panels through Slate's input path."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		RunRynthPointer(Args, World, false);
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcRynthClickCommand(
	TEXT("ac.Rynth.Click"),
	TEXT("Development: left-click pixel X Y of Rynth's panels through Slate's input path (ac.Rynth.Pointer there first)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		RunRynthPointer(Args, World, true);
	}));
#endif

void UAcRynthPanelsDomain::TogglePanels()
{
	CVarRynthPanels->Set(!CVarRynthPanels.GetValueOnGameThread(), ECVF_SetByConsole);
}

void UAcRynthPanelsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Lobby = Owner.GetDomain<UAcLobbyDomain>();
}

void UAcRynthPanelsDomain::Deinitialize()
{
	OnBridgeLost();
	ClearTextures();
	Frame.Reset();
	SessionEpoch = 0;
	Lobby = nullptr;
}

void UAcRynthPanelsDomain::OnBridgeLost()
{
	// Out of the world, or between frames. The textures and the last frame stay: the connection to Rynth outlives a
	// character switch, and Rynth sends its font once per connection. A new session or connection clears them.
	Hide();
	PendingInput.clear();
}

void UAcRynthPanelsDomain::TickDomain(const FAcFrameContextV2& Context, float)
{
	FAcNativeSession* Session = Lobby && Context.bInWorld ? Lobby->FindNativeInWorldSession() : nullptr;
	if (!Session)
	{
		OnBridgeLost();
		return;
	}
	if (Lobby->GetNativeSessionEpoch() != SessionEpoch)
	{
		// A world entry, maybe of another session: take its state afresh. The textures stay unless the connection
		// changed (TakeUpdates): a character switch keeps the connection, and Rynth sends its font once per connection.
		Hide();
		SessionEpoch = Lobby->GetNativeSessionEpoch();
		Revision = MAX_uint32;
	}
	TakeUpdates(*Session);

	const bool bActive = FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive();
	if (bShowing && bApplicationActive && !bActive)
	{
		ReleaseInput();
	}
	bApplicationActive = bActive;

	UGameViewportClient* Viewport = Context.World ? Context.World->GetGameViewport() : nullptr;
	const bool bShow = Viewport && CVarRynthPanels.GetValueOnGameThread() && Session->IsRynthUiReady();
	FAcNativeRynthUiView View;
	if (bShow)
	{
		EnsureOverlay(*Viewport);
		const FGeometry& Geometry = Canvas->GetTickSpaceGeometry();
		const FVector2D Size = Geometry.GetAbsoluteSize();
		View.Width = static_cast<float>(FMath::RoundToInt(Size.X));
		View.Height = static_cast<float>(FMath::RoundToInt(Size.Y));
		View.Scale = Geometry.Scale > 0.0f ? Geometry.Scale : 1.0f;
		// The canvas has no size until it has been arranged once.
		View.bVisible = View.Width > 0.0f && View.Height > 0.0f;
		bShowing = View.bVisible;
	}
	else
	{
		Hide();
	}
	Session->SetRynthUiView(View);
	if (!PendingInput.empty())
	{
		Session->SendRynthUiInput(PendingInput);
		PendingInput.clear();
	}
	UpdateTextFocus(bShowing && (GetCaptureFlags() & RynthFrames::Ui::TextWanted));
}

void UAcRynthPanelsDomain::TakeUpdates(FAcNativeSession& Session)
{
	FAcNativeRynthUi Ui;
	if (!Session.TakeRynthUi(Revision, Ui))
	{
		return;
	}
	if (Ui.Generation != Generation)
	{
		// Another connection to Rynth (generations are unique in the process, so another session's too): it sends
		// its textures again.
		ClearTextures();
		ReleaseInput();
		Generation = Ui.Generation;
	}
	for (const RynthFrames::FUiTexture& Texture : Ui.Textures)
	{
		ApplyTexture(Texture);
	}
	Frame = Ui.Frame;
}

void UAcRynthPanelsDomain::ApplyTexture(const RynthFrames::FUiTexture& Texture)
{
	Brushes.Remove(Texture.Id);
	Textures.Remove(Texture.Id);
	if (!Texture.bSet)
	{
		return;
	}
	UTexture2D* Created = UTexture2D::CreateTransient(Texture.Width, Texture.Height, PF_R8G8B8A8);
	if (!Created || !Created->GetPlatformData() || Created->GetPlatformData()->Mips.IsEmpty())
	{
		UE_LOG(LogAcRynthPanels, Warning, TEXT("Rynth panels: could not make texture %llu (%ux%u)."), Texture.Id, Texture.Width,
			Texture.Height);
		return;
	}
	// Bilinear, clamped and with straight alpha, as the spec draws them.
	Created->SRGB = true;
	Created->Filter = TF_Bilinear;
	Created->AddressX = TA_Clamp;
	Created->AddressY = TA_Clamp;
	Created->LODGroup = TEXTUREGROUP_UI;
	FTexture2DMipMap& Mip = Created->GetPlatformData()->Mips[0];
	void* Pixels = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Pixels, Texture.Rgba.data(), Texture.Rgba.size());
	Mip.BulkData.Unlock();
	Created->UpdateResource();
	Textures.Add(Texture.Id, Created);
	FSlateBrush& Brush = Brushes.Add(Texture.Id);
	Brush.SetResourceObject(Created);
	Brush.ImageSize = FVector2D(Texture.Width, Texture.Height);
	Brush.DrawAs = ESlateBrushDrawType::Image;
}

void UAcRynthPanelsDomain::ClearTextures()
{
	Brushes.Reset();
	Textures.Reset();
}

void UAcRynthPanelsDomain::EnsureOverlay(UGameViewportClient& Viewport)
{
	if (Overlay && OverlayViewport.Get() == &Viewport)
	{
		return;
	}
	RemoveOverlay();
	TSharedRef<SAcRynthPanelsCanvas> NewCanvas = SNew(SAcRynthPanelsCanvas, *this);
	TSharedRef<SAcRynthTextSink> NewSink = SNew(SAcRynthTextSink, *this);
	Overlay = SNew(SOverlay)
		.Visibility(EVisibility::SelfHitTestInvisible)
		+ SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)[NewCanvas]
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top)[NewSink];
	Canvas = NewCanvas;
	TextSink = NewSink;
	Viewport.AddViewportWidgetContent(Overlay.ToSharedRef(), AcUiZBands::RynthPanels);
	OverlayViewport = &Viewport;
	if (!Input && FSlateApplication::IsInitialized())
	{
		Input = MakeShared<FAcRynthPanelsInput>(*this);
		FSlateApplication::Get().RegisterInputPreProcessor(Input, 0);
	}
}

void UAcRynthPanelsDomain::RemoveOverlay()
{
	if (Input && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(Input);
	}
	Input.Reset();
	if (Overlay)
	{
		if (UGameViewportClient* Viewport = OverlayViewport.Get())
		{
			Viewport->RemoveViewportWidgetContent(Overlay.ToSharedRef());
		}
	}
	Overlay.Reset();
	Canvas.Reset();
	TextSink.Reset();
	OverlayViewport.Reset();
}

void UAcRynthPanelsDomain::Hide()
{
	if (bShowing)
	{
		ReleaseInput();
	}
	UpdateTextFocus(false);
	bShowing = false;
	RemoveOverlay();
}

bool UAcRynthPanelsDomain::ToAreaPixel(const FVector2D& ScreenPosition, FVector2f& OutPixel) const
{
	if (!bShowing || !Canvas)
	{
		return false;
	}
	const FGeometry& Geometry = Canvas->GetTickSpaceGeometry();
	const FVector2D Pixel = ScreenPosition - Geometry.GetAbsolutePosition();
	const FVector2D Size = Geometry.GetAbsoluteSize();
	OutPixel = FVector2f(Pixel);
	return Pixel.X >= 0.0 && Pixel.Y >= 0.0 && Pixel.X < Size.X && Pixel.Y < Size.Y;
}

bool UAcRynthPanelsDomain::AreaToScreen(FVector2D& InOutPosition) const
{
	if (!bShowing || !Canvas)
	{
		return false;
	}
	InOutPosition += Canvas->GetTickSpaceGeometry().GetAbsolutePosition();
	return true;
}

uint8 UAcRynthPanelsDomain::GetCaptureFlags() const
{
	return bShowing && Frame ? Frame->Flags : 0;
}

bool UAcRynthPanelsDomain::HandlePointerMove(const FPointerEvent& Event)
{
	FVector2f Pixel;
	if (ToAreaPixel(Event.GetScreenSpacePosition(), Pixel) && (!LastPointer || *LastPointer != Pixel))
	{
		RynthFrames::AppendUiMousePosition(PendingInput, Pixel.X, Pixel.Y);
		LastPointer = Pixel;
	}
	// The pointer's position is Rynth's to know, never the game's to lose.
	return false;
}

static int32 ToImGuiButton(const FKey& Key)
{
	if (Key == EKeys::LeftMouseButton)
	{
		return 0;
	}
	if (Key == EKeys::RightMouseButton)
	{
		return 1;
	}
	if (Key == EKeys::MiddleMouseButton)
	{
		return 2;
	}
	return INDEX_NONE;
}

bool UAcRynthPanelsDomain::HandleMouseButton(const FPointerEvent& Event, bool bDown)
{
	const int32 Button = ToImGuiButton(Event.GetEffectingButton());
	if (Button == INDEX_NONE)
	{
		return false;
	}
	const uint8 Bit = static_cast<uint8>(1u << Button);
	if (!bDown)
	{
		// A press that went to Rynth sends its release there too, wherever the pointer is now.
		if (!(OwnedButtons & Bit))
		{
			return false;
		}
		HandlePointerMove(Event);
		RynthFrames::AppendUiMouseButton(PendingInput, static_cast<uint8>(Button), false);
		OwnedButtons &= ~Bit;
		return true;
	}
	FVector2f Pixel;
	if (!ToAreaPixel(Event.GetScreenSpacePosition(), Pixel) || !(GetCaptureFlags() & RynthFrames::Ui::PointerCaptured))
	{
		return false;
	}
	HandlePointerMove(Event);
	RynthFrames::AppendUiMouseButton(PendingInput, static_cast<uint8>(Button), true);
	OwnedButtons |= Bit;
	return true;
}

bool UAcRynthPanelsDomain::HandleWheel(const FPointerEvent& Event)
{
	FVector2f Pixel;
	if (!ToAreaPixel(Event.GetScreenSpacePosition(), Pixel) || !(GetCaptureFlags() & RynthFrames::Ui::PointerCaptured))
	{
		return false;
	}
	RynthFrames::AppendUiWheel(PendingInput, 0.0f, Event.GetWheelDelta());
	return true;
}

bool UAcRynthPanelsDomain::HandleKey(const FKeyEvent& Event, bool bDown)
{
	const uint32 VirtualKey = Event.GetKeyCode();
	if (!VirtualKey || VirtualKey > MAX_uint16)
	{
		return false;
	}
	if (!bDown)
	{
		if (!OwnedKeys.Remove(VirtualKey))
		{
			return false;
		}
		RynthFrames::AppendUiKey(PendingInput, static_cast<uint16>(VirtualKey), false);
		return true;
	}
	if (!OwnedKeys.Contains(VirtualKey) && !(GetCaptureFlags() & RynthFrames::Ui::KeyboardCaptured))
	{
		return false;
	}
	OwnedKeys.Add(VirtualKey);
	RynthFrames::AppendUiKey(PendingInput, static_cast<uint16>(VirtualKey), true);
	return true;
}

void UAcRynthPanelsDomain::HandleCharacter(const FCharacterEvent& Event)
{
	if (!(GetCaptureFlags() & RynthFrames::Ui::TextWanted))
	{
		return;
	}
	const TCHAR Character = Event.GetCharacter();
	if (Character >= 0xD800 && Character <= 0xDBFF)
	{
		PendingHighSurrogate = Character;
		return;
	}
	uint32 Codepoint = static_cast<uint32>(Character);
	if (Character >= 0xDC00 && Character <= 0xDFFF)
	{
		if (!PendingHighSurrogate)
		{
			return;
		}
		Codepoint = 0x10000u + ((static_cast<uint32>(PendingHighSurrogate) - 0xD800u) << 10) + (Codepoint - 0xDC00u);
	}
	PendingHighSurrogate = 0;
	RynthFrames::AppendUiCharacter(PendingInput, Codepoint);
}

void UAcRynthPanelsDomain::ReleaseInput()
{
	if (OwnedButtons || !OwnedKeys.IsEmpty() || bShowing)
	{
		RynthFrames::AppendUiFocusLost(PendingInput);
	}
	OwnedButtons = 0;
	OwnedKeys.Reset();
	PendingHighSurrogate = 0;
	LastPointer.Reset();
}

void UAcRynthPanelsDomain::UpdateTextFocus(bool bWanted)
{
	// Only when Rynth starts or stops wanting text: a player who clicks into chat meanwhile keeps the focus there.
	if (bWanted == bTextWanted || !FSlateApplication::IsInitialized())
	{
		return;
	}
	bTextWanted = bWanted;
	FSlateApplication& Slate = FSlateApplication::Get();
	if (bWanted)
	{
		if (TextSink)
		{
			FocusBeforeText = Slate.GetKeyboardFocusedWidget();
			Slate.SetKeyboardFocus(TextSink, EFocusCause::SetDirectly);
		}
		return;
	}
	if (TextSink && TextSink->HasKeyboardFocus())
	{
		// Back to whoever had the keyboard before, if it still can take it; else to the game.
		const TSharedPtr<SWidget> Previous = FocusBeforeText.Pin();
		if (!Previous || Previous == TextSink || !Slate.SetKeyboardFocus(Previous, EFocusCause::SetDirectly))
		{
			Slate.SetAllUserFocusToGameViewport();
		}
	}
	FocusBeforeText.Reset();
}
