// ============================================================================
// Decal overlay composite (ADR 0008 B1a/B1b)
// Composite the captured Decal/Virindi 2D overlay onto the UE viewport: read the bridge's
// overlay seqlock channel, un-premultiply into a straight-alpha BGRA texture, and draw it
// as a full-screen HitTestInvisible Slate widget. The B1c input round-trip (the Slate
// input preprocessor + the client-HWND forwarding) lives in AcBridgeOverlayInput.cpp so
// windows.h stays out of this file.
// ============================================================================

#include "AcOverlayComposite.h"
#include "AcUiZBands.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeInput.h"
#include "AcChatDomain.h"
#include "ac_decal_overlay.h"
#include "AcBridgeReader.h"
#include "AcDecalOverlayReader.h"
#include "AcDecalPluginInput.h"
#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcUiPanelRegistry.h"
#include "AcFrameContext.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"      // AddViewportWidgetContent
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "TextureResource.h"
#include "RenderingThread.h"                // FlushRenderingCommands
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Styling/SlateBrush.h"

#include "AcBridgeLog.h"

void UAcOverlayComposite::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	OverlayScratch = new FAcOverlayFrame();
	PluginInputQueue = new FAcPluginInputQueue();
}

void UAcOverlayComposite::Deinitialize()
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->ReleaseDecalKeys();
	}
	// Tear down the overlay composite + its input preprocessor (B1c).
	UnregisterOverlayInput();
	if (OverlayWidget.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(OverlayWidget.ToSharedRef());
	}
	OverlayWidget.Reset();
	OverlayImage.Reset();
	OverlayBrush.Reset();
	OverlayTex = nullptr;
	OverlayZOrder = 0;
	bNativeSource = false;
	bRaisedOverMattekar = false;
	delete DecalOverlay; // releases the presentation's size request
	DecalOverlay = nullptr;
	delete OverlayScratch;
	OverlayScratch = nullptr;
	delete PluginInputQueue;
	PluginInputQueue = nullptr;
	Subsystem = nullptr;
}

void UAcOverlayComposite::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// Composite the captured Decal/Virindi 2D overlay (ADR 0008 B1a). Independent of the
	// world double-buffer -- reads its own seqlock channel, updates only when changed.
	// Pre-extraction this ran EARLY in the subsystem Tick (before the writer-liveness and
	// in-world gates); nothing between that site and the domain dispatch reads overlay
	// state (the composite's only consumer is the renderer), so running it here is safe.
	// Deliberately NOT gated on Ctx.bInWorld: the subsystem also dispatches on the
	// stall/out-of-world ticks, where the composite kept tracking the Decal channel
	// pre-extraction (char-select overlays hide/show through the channel's present flag).
	UpdateOverlay();
	const bool bCleanFeed = AcHudVisibility::IsCleanFeedActive(Ctx.World);
	if (bCleanFeed)
	{
		ReleaseWindowInput();
	}
	if (OverlayWidget.IsValid())
	{
		OverlayWidget->SetRenderOpacity(bCleanFeed ? 0.0f
			: bLegacyViewActive ? 1.0f : AcHudVisibility::GetPluginShare(Ctx.World));
	}
}

void UAcOverlayComposite::UpdateOverlay()
{
	if (Subsystem == nullptr || OverlayScratch == nullptr)
	{
		return;
	}
	// The native backend has no retail bridge: its overlay comes from the Decal sidecar.
	if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>(); Lobby && Lobby->IsNativeBackend())
	{
		UpdateNativeOverlay(*Lobby);
		return;
	}
	if (Subsystem->IsWorldPresentationHibernated())
	{
		return;
	}
	FAcBridgeReader* Reader = Subsystem->GetReader();
	if (Reader == nullptr)
	{
		return;
	}
	// A new writer can publish its first, unchanged frame under the sequence the previous
	// writer ended on, so forget the old baseline when it changes. A bridge reload into the
	// same section advances the bridge epoch; a new section (a client restart, even under a
	// reused pid) restarts the epoch but is a new mapping for this reader.
	const uint32 MappingGeneration = Reader->GetMappingGeneration();
	uint32 BridgeEpoch = 0;
	Reader->GetBridgeEpoch(BridgeEpoch);
	if (MappingGeneration != OverlayMappingGeneration || BridgeEpoch != OverlayBridgeEpoch)
	{
		OverlayMappingGeneration = MappingGeneration;
		OverlayBridgeEpoch = BridgeEpoch;
		OverlayLastSeq = 0;
	}
	// Reads its own seqlock channel; returns true when there is a NEW state to act on
	// (present frame, or a just-went-not-present signal via Width/Height == 0).
	if (!Reader->ReadOverlay(OverlayLastSeq, *OverlayScratch))
	{
		return;
	}
	const uint32 W = OverlayScratch->Width, H = OverlayScratch->Height, Pitch = OverlayScratch->Pitch;
	// The retail client's Original View frame already holds Decal's own drawing.
	if (bLegacyViewActive)
	{
		if (OverlayWidget.IsValid()) OverlayWidget->SetVisibility(EVisibility::Collapsed);
		return;
	}

	// Overlay went not-present (client hid its HUD / logged out): hide the composite so a
	// stale frame isn't left burned on screen. (Full teardown still happens in Deinitialize.)
	if (W == 0 || H == 0)
	{
		// Keep the preprocessor alive long enough to forward an in-flight
		// pointer release. Its hit test already rejects a zero-sized overlay.
		HideOverlay();
		return;
	}
	if ((uint32)OverlayScratch->Pixels.Num() < Pitch * H)
	{
		return; // short buffer (ReadOverlay already bounds this)
	}
	UploadOverlay(FIntRect(0, 0, (int32)W, (int32)H));
}

void UAcOverlayComposite::NotePluginWindowInput()
{
	UAcLobbyDomain* Lobby = bNativeSource && Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (FAcNativeSession* Session = Lobby ? Lobby->FindNativeInWorldSession() : nullptr)
	{
		Session->NotePluginWindowInput(/*bRynth=*/false);
	}
}

void UAcOverlayComposite::ReadNativeDecalInput()
{
	if (Subsystem == nullptr || OverlayScratch == nullptr)
	{
		return;
	}
	if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>(); Lobby && Lobby->IsNativeBackend())
	{
		ReadNativeDecalKeys(*Lobby);
	}
}

void UAcOverlayComposite::UpdateNativeOverlay(UAcLobbyDomain& Lobby)
{
	// Keys posted since the input tick wait for the next one; most were taken before it (ReadNativeDecalInput).
	if (!ReadNativeDecalKeys(Lobby))
	{
		return;
	}
	if (Subsystem->IsWorldPresentationHibernated())
	{
		return;
	}
	// The sidecar draws at the viewport's size, so Decal's own placement maps one to one.
	FVector2D ViewportSize(0.0, 0.0);
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->GetViewportSize(ViewportSize);
	}
	DecalOverlay->SetRequestedSize((uint32)FMath::Max(ViewportSize.X, 0.0), (uint32)FMath::Max(ViewportSize.Y, 0.0));
	FIntRect Dirty;
	switch (DecalOverlay->Read(*OverlayScratch, Dirty))
	{
	case EAcDecalOverlayRead::Updated:
		UploadOverlay(Dirty);
		break;
	case EAcDecalOverlayRead::Withdrawn:
		HideOverlay();
		break;
	default:
		break;
	}
}

bool UAcOverlayComposite::ReadNativeDecalKeys(UAcLobbyDomain& Lobby)
{
	const FString Endpoint = Lobby.GetNativeDecalEndpoint();
	if (Endpoint.IsEmpty())
	{
		if (UAcBridgeInput* Input = Subsystem->GetInputSource())
		{
			Input->ReleaseDecalKeys();
		}
		// The plugin's queued releases go with its session: let go of what it holds first.
		ReleasePluginInput();
		PluginInputQueue->Reset();
		if (DecalOverlay != nullptr && DecalOverlay->IsOpen())
		{
			DecalOverlay->Close();
			HideOverlay();
			bRaisedOverMattekar = false;
			PlaceOverlayWidget();
		}
		return false;
	}
	if (DecalOverlay == nullptr)
	{
		DecalOverlay = new FAcDecalOverlayReader();
	}
	if (DecalOverlay->GetEndpoint() != Endpoint)
	{
		if (UAcBridgeInput* Input = Subsystem->GetInputSource())
		{
			Input->ReleaseDecalKeys();
		}
		ReleasePluginInput();
		PluginInputQueue->Reset();
		HideOverlay();
		bRaisedOverMattekar = false;
		PlaceOverlayWidget();
		if (!DecalOverlay->Open(Endpoint))
		{
			return false;
		}
	}
	if (!bNativeSource)
	{
		bNativeSource = true;
		PlaceOverlayWidget();
	}
	TArray<AcDecal::FPostedKey> Keys;
	bool bReset = false;
	DecalOverlay->ReadKeys(Keys, bReset);
	if (UAcBridgeInput* Input = Subsystem->GetInputSource())
	{
		if (bReset || Lobby.GetPhase() != EAcLobbyPhase::NativeInWorld)
		{
			Input->ReleaseDecalKeys();
			ReleasePluginInput();
			PluginInputQueue->Reset();
		}
		if (Lobby.GetPhase() == EAcLobbyPhase::NativeInWorld)
		{
			const UAcRetailUiDomain* RetailUi = Subsystem->GetDomain<UAcRetailUiDomain>();
			const bool bRetailUi = RetailUi && RetailUi->IsHosting();
			if (!bRetailUi)
			{
				// A posted pointer can only act on the retail UI. Text focus belongs to either view.
				ReleasePluginInput(false);
			}
			if (!PluginInputQueue->Append(Keys))
			{
				UE_LOG(LogAcBridge, Warning, TEXT("A Decal plugin posted input faster than it could settle; dropped it."));
				Input->ReleaseDecalKeys();
				ReleasePluginInput();
			}
			PluginInputQueue->Drain(GFrameCounter, [this, Input, bRetailUi](const AcDecal::FPostedKey& Key)
			{
				if (AcDecal::IsReturnedKeyboard(Key.Message))
				{
					ReplayDeclinedKey(Key.Message, Key.VirtualKey, Key.LParam);
					return false;
				}
				const bool bTyping = Input->IsGameTextEntryFocused() ||
					(bRetailUi && UAcRetailWindowSurface::IsFocusedKeyboardEdit());
				if (ReplayPluginInput(Key.Message, Key.VirtualKey, Key.LParam, bRetailUi, bTyping, *Input))
				{
					return false;
				}
				if (AcDecal::IsPostedMouse(Key.Message))
				{
					// A retail button acts on a release a frame after its press, as the player's click comes (#7090).
					return bRetailUi && (Key.Message == 0x0201 || Key.Message == 0x0204 || Key.Message == 0x0207);
				}
				return Input->ApplyDecalKey(Key.Message, Key.VirtualKey, Key.LParam);
			});
		}
	}
	return true;
}

void UAcOverlayComposite::HideOverlay()
{
	if (OverlayWidget.IsValid())
	{
		OverlayWidget->SetVisibility(EVisibility::Collapsed);
	}
	// A still pointer over a vanished window would keep its hover when the overlay returns (#6997).
	EndDecalHover();
}

void UAcOverlayComposite::SuspendOverlayTexture()
{
	HideOverlay();
	if (OverlayBrush.IsValid())
	{
		OverlayBrush->SetResourceObject(nullptr);
	}
	if (OverlayTex != nullptr)
	{
		FlushRenderingCommands();
		OverlayTex = nullptr;
	}
	OverlayLastSeq = 0;
	if (DecalOverlay != nullptr)
	{
		DecalOverlay->ResetImageReadState();
	}
}

static void ApplyDecalUiEdit(UAcRetailUiDomain& RetailUi, const AcDecal::FOverlayUiEdit& Edit,
	const FIntPoint& ViewportSize)
{
	constexpr int32 MaxLayoutCoordinate = 32767;
	if (!Edit.SourceWidth || !Edit.SourceHeight ||
		Edit.SourceWidth > AcDecal::OverlayMaxWidth || Edit.SourceHeight > AcDecal::OverlayMaxHeight ||
		Edit.Horizontal < -MaxLayoutCoordinate || Edit.Horizontal > MaxLayoutCoordinate ||
		Edit.Vertical < -MaxLayoutCoordinate || Edit.Vertical > MaxLayoutCoordinate)
	{
		return;
	}
	FIntRect Box(0, 0, 0, 0);
	if (!RetailUi.FindDecalWindowBox(Edit.ElementId, Box))
	{
		return;
	}
	// The sidecar's overlay may be downscaled. Layout APIs take actual viewport coordinates.
	const FIntPoint Value(
		FMath::RoundToInt32(static_cast<double>(Edit.Horizontal) * ViewportSize.X / Edit.SourceWidth),
		FMath::RoundToInt32(static_cast<double>(Edit.Vertical) * ViewportSize.Y / Edit.SourceHeight));
	if (Edit.Kind == AcDecal::EOverlayUiEdit::Move && Box.Min != Value)
	{
		RetailUi.MoveWindow(Edit.ElementId, Value);
	}
	else if (Edit.Kind == AcDecal::EOverlayUiEdit::Resize && Value.X > 0 && Value.Y > 0 && Box.Size() != Value)
	{
		RetailUi.ResizeWindow(Edit.ElementId, FIntRect(Box.Min, Box.Min + Value));
	}
}

void UAcOverlayComposite::PublishNativeUiGeometry(UAcRetailUiDomain& RetailUi, bool bInWorld)
{
	if (!DecalOverlay || !DecalOverlay->IsOpen())
	{
		return;
	}
	UWorld* World = Subsystem->GetWorld();
	const UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	FVector2D Size = FVector2D::ZeroVector;
	if (Viewport)
	{
		Viewport->GetViewportSize(Size);
	}
	const FIntPoint ViewportSize(static_cast<int32>(Size.X), static_cast<int32>(Size.Y));
	TArray<AcDecal::FOverlayUiEdit> Edits;
	DecalOverlay->ReadUiEdits(Edits);
	AcDecal::FOverlayUiElements Elements;
	if (!bInWorld || !World || ViewportSize.X <= 0 || ViewportSize.Y <= 0)
	{
		GeometryPanels.Reset();
		NextGeometryPanelSearch = 0.0;
		DecalOverlay->PublishUiGeometry(Elements, ViewportSize);
		return;
	}

	if (const UAcChatDomain* Chat = Subsystem->GetDomain<UAcChatDomain>())
	{
		Elements.ChatEntryFocused = Chat->IsChatEntryFocused() ? 1u : 0u;
	}
	static_assert(AcRetailUiWindow::MainChat == AcDecal::OverlayUiElementIds[0] &&
		AcRetailUiWindow::StackedVitals == AcDecal::OverlayUiElementIds[AcDecal::OverlayVitalsIndex] &&
		AcRetailUiWindow::Radar == AcDecal::OverlayUiElementIds[2] &&
		AcRetailUiWindow::Panels == AcDecal::OverlayUiElementIds[3]);
	const bool bRetail = RetailUi.IsHosting();
	Elements.RetailUi = bRetail ? 1u : 0u;
	if (bRetail)
	{
		for (const AcDecal::FOverlayUiEdit& Edit : Edits)
		{
			ApplyDecalUiEdit(RetailUi, Edit, ViewportSize);
		}
	}
	// The Mattekar HUD stands in for the first three; it has no panel for the retail Panels window (#7045).
	constexpr uint32 MattekarPanelCount = AcDecal::OverlayPanelsIndex;
	FVector2D ViewportOrigin = FVector2D::ZeroVector;
	const bool bMattekarHudVisible = !bRetail && AcHudVisibility::IsEffectivelyVisibleForWorld(true, World);
	const bool bHasViewportOrigin = bMattekarHudVisible && AcUiPanels::GetViewportOriginAbsolute(*World, ViewportOrigin);
	Elements.LayoutReady = (!bMattekarHudVisible || bHasViewportOrigin) ? 1u : 0u;
	if (bHasViewportOrigin)
	{
		const double Now = FPlatformTime::Seconds();
		GeometryPanels.SetNum(MattekarPanelCount);
		if (Now >= NextGeometryPanelSearch && GeometryPanels.ContainsByPredicate(
			[](const TWeakObjectPtr<UAcHudPanel>& Panel) { return !Panel.IsValid() || !Panel->IsInViewport(); }))
		{
			static const FName PanelIds[] = {TEXT("Chat"), TEXT("Vitals"), TEXT("Radar")};
			static_assert(UE_ARRAY_COUNT(PanelIds) == MattekarPanelCount);
			AcUiPanels::ForEachLivePanel(*World, [this](UAcHudPanel& Panel)
			{
				for (uint32 Index = 0; Index < MattekarPanelCount; ++Index)
				{
					if (Panel.GetHudPanelId() == PanelIds[Index])
					{
						GeometryPanels[Index] = &Panel;
						break;
					}
				}
			});
			NextGeometryPanelSearch = Now + 0.5;
		}
	}
	for (uint32 Index = 0; Index < AcDecal::OverlayUiElementCount; ++Index)
	{
		FIntRect Box(0, 0, 0, 0);
		if (bRetail)
		{
			const uint32 Id = AcDecal::OverlayUiElementIds[Index];
			RetailUi.FindDecalWindowBox(Id, Box);
		}
		else if (bHasViewportOrigin && Index < MattekarPanelCount)
		{
			const UAcHudPanel* Panel = GeometryPanels[Index].Get();
			if (Panel && Panel->IsInViewport() && Panel->IsVisible() && !Panel->IsElementHidden())
			{
				const FAcHudPanelDiagnostics Frame = Panel->GetHudPanelDiagnostics();
				if (Frame.bHasFrame)
				{
					Box = AcUiPanels::AbsoluteToViewportPx(ViewportOrigin, Frame.FrameAbsolutePosition, Frame.FrameAbsoluteSize);
				}
				if (Index == AcDecal::OverlayVitalsIndex && (Box.Width() <= 0 || Box.Height() <= 0))
				{
					Elements.LayoutReady = 0;
				}
			}
		}
		if (Box.Width() > 0 && Box.Height() > 0)
		{
			Elements.Visible |= 1u << Index;
			Elements.Rectangle(Index) = {Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y};
		}
	}
	DecalOverlay->PublishUiGeometry(Elements, ViewportSize);
}

void UAcOverlayComposite::PlaceOverlayWidget()
{
	if (!OverlayWidget.IsValid() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	int32 ZOrder = AcUiZBands::OverlayComposite;
	if (bNativeSource)
	{
		ZOrder = bLegacyViewActive ? AcUiZBands::DecalOverOriginalView
			: bRaisedOverMattekar ? AcUiZBands::DecalRaised : AcUiZBands::OverlayComposite;
	}
	if (ZOrder == OverlayZOrder)
	{
		return;
	}
	if (OverlayZOrder != 0)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(OverlayWidget.ToSharedRef());
	}
	GEngine->GameViewport->AddViewportWidgetContent(OverlayWidget.ToSharedRef(), ZOrder);
	OverlayZOrder = ZOrder;
}

void UAcOverlayComposite::NotePointerPress(bool bDecalTarget)
{
	if (bNativeSource && !bLegacyViewActive && bRaisedOverMattekar != bDecalTarget)
	{
		bRaisedOverMattekar = bDecalTarget;
		PlaceOverlayWidget();
	}
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcOverlayComposite::OwnsDecalSurface(const SWidget& Widget) const
{
	return OverlayImage.Get() == &Widget && OverlayBrush && OverlayTex &&
		OverlayBrush->GetResourceObject() == OverlayTex.Get();
}
#endif

void UAcOverlayComposite::UploadOverlay(const FIntRect& Region)
{
	const uint32 W = OverlayScratch->Width, H = OverlayScratch->Height, Pitch = OverlayScratch->Pitch;
	// (Re)create the texture on first use / size change; then update it in place.
	FIntRect Upload = Region;
	if (OverlayTex == nullptr || (uint32)OverlayTex->GetSizeX() != W || (uint32)OverlayTex->GetSizeY() != H)
	{
		// Drain any in-flight UpdateTextureRegions on the OLD texture before we drop our only
		// reference to it (else GC could free it while its render command is still pending).
		if (OverlayTex != nullptr) { FlushRenderingCommands(); }
		OverlayTex = UTexture2D::CreateTransient((int32)W, (int32)H, PF_B8G8R8A8);
		if (OverlayTex == nullptr) { return; }
		OverlayTex->SRGB = true;             // captured pixels are the client's sRGB colors
		OverlayTex->Filter = TF_Bilinear;    // upscaled to 4K -> soft (B3 native reimpl = crisp)
		OverlayTex->AddressX = TA_Clamp;
		OverlayTex->AddressY = TA_Clamp;
		OverlayTex->UpdateResource();
		if (OverlayBrush.IsValid())
		{
			OverlayBrush->SetResourceObject(OverlayTex);
			OverlayBrush->ImageSize = FVector2D((double)W, (double)H);
		}
		// A new texture starts empty: fill all of it.
		Upload = FIntRect(0, 0, (int32)W, (int32)H);
	}
	if (OverlayTex->GetResource() == nullptr)
	{
		return; // RHI resource not ready yet this frame -- update next tick
	}

	// Build a tight BGRA buffer with true per-pixel alpha (B1b). The producer forces separate
	// "over" alpha blending, so alpha is real coverage and color is PREMULTIPLIED (C*A) when
	// AC_OVERLAY_PREMULTIPLIED is set. Slate draws straight alpha, so un-premultiply here.
	// Fallback for the opaque StretchRect elements (top bar, X8 source) that land with zero
	// alpha but non-zero color: treat color-but-no-alpha as opaque. A pre-v16/non-premult
	// source (flag clear) keeps straight color untouched.
	const bool bPremul = (OverlayScratch->Flags & AC_OVERLAY_PREMULTIPLIED) != 0;
	const uint32 UploadWidth = (uint32)Upload.Width(), UploadHeight = (uint32)Upload.Height();
	uint8* Buf = static_cast<uint8*>(FMemory::Malloc(UploadWidth * UploadHeight * 4));
	if (Buf == nullptr) { return; }
	const uint8* Src = OverlayScratch->Pixels.GetData();
	for (uint32 y = 0; y < UploadHeight; ++y)
	{
		const uint8* SrcRow = Src + (Upload.Min.Y + y) * Pitch + (uint32)Upload.Min.X * 4;
		uint8* DstRow = Buf + y * (UploadWidth * 4);
		for (uint32 x = 0; x < UploadWidth; ++x)
		{
			// Most of the overlay is empty (about 98% of a live Decal frame): an all-zero pixel
			// has zero coverage and zero color in both blend modes, so copy it through and skip
			// the per-channel work (#2836: a 1920x1080 client made this loop 2.6x longer).
			if (FPlatformMemory::ReadUnaligned<uint32>(SrcRow + x * 4) == 0u)
			{
				FPlatformMemory::WriteUnaligned<uint32>(DstRow + x * 4, 0u);
				continue;
			}
			uint32 B = SrcRow[x * 4 + 0], G = SrcRow[x * 4 + 1], R = SrcRow[x * 4 + 2];
			const uint32 A = SrcRow[x * 4 + 3];
			// Coverage alpha via the shared rule (also used by the B1c input hit-test).
			const uint8 Cov = AcOverlayCoverageAlpha((uint8)B, (uint8)G, (uint8)R, (uint8)A, bPremul);
			if (bPremul && A != 0)
			{
				// Un-premultiply for straight-alpha Slate: straight = premul*255/A (clamped).
				// Skipped for the synthesised A==0 opaque case, where color is already straight.
				B = AcOverlayUnpremultiply(B, A);
				G = AcOverlayUnpremultiply(G, A);
				R = AcOverlayUnpremultiply(R, A);
			}
			DstRow[x * 4 + 0] = (uint8)B; DstRow[x * 4 + 1] = (uint8)G; DstRow[x * 4 + 2] = (uint8)R;
			DstRow[x * 4 + 3] = Cov;
		}
	}
	FUpdateTextureRegion2D* TextureRegion = new FUpdateTextureRegion2D(
		(uint32)Upload.Min.X, (uint32)Upload.Min.Y, 0, 0, UploadWidth, UploadHeight);
	OverlayTex->UpdateTextureRegions(0, 1, TextureRegion, UploadWidth * 4, 4, Buf,
		[](uint8* Data, const FUpdateTextureRegion2D* Regions) { FMemory::Free(Data); delete Regions; });

	// Ensure the full-screen Slate composite exists. SScaleBox(Fill) maps the client
	// screen-space overlay onto the viewport -- the scale transform (ADR 0008 scaling).
	if (!OverlayWidget.IsValid() && GEngine && GEngine->GameViewport)
	{
		OverlayBrush = MakeShared<FSlateBrush>();
		OverlayBrush->SetResourceObject(OverlayTex);
		OverlayBrush->ImageSize = FVector2D((double)W, (double)H);
		OverlayBrush->DrawAs = ESlateBrushDrawType::Image;
		// ScaleToFit (uniform) preserves the overlay's aspect -- Fill stretched a 4:3
		// client overlay across a 16:9 viewport. Fully edge-flush requires running the
		// client at the display aspect (a launch-resolution knob, ADR 0008 scaling).
		OverlayWidget = SNew(SScaleBox)
			.Stretch(EStretch::ScaleToFit)
			// HitTestInvisible: the widget itself never consumes input; the B1c input
			// preprocessor (registered below) owns hit-testing and forwards clicks/drags over
			// opaque overlay pixels to the hidden client, passing transparent pixels through.
			.Visibility(EVisibility::HitTestInvisible)
			[
				// Keep the SImage handle: its cached geometry maps screen -> client pixels.
				SAssignNew(OverlayImage, SImage).Image(OverlayBrush.Get())
			];
		PlaceOverlayWidget();
	}
	// Visibility and input intentionally wait for a successful upload. If the
	// RHI resource is not ready, a later Decal publication retries this path;
	// pre-entry geometry must never show or forward a stale click.
	if (OverlayWidget.IsValid())
	{
		OverlayWidget->SetVisibility(EVisibility::HitTestInvisible);
		RegisterOverlayInput();
	}
}

uint32 UAcOverlayComposite::GetOverlayWidth() const
{
	return OverlayScratch != nullptr ? OverlayScratch->Width : 0;
}

uint32 UAcOverlayComposite::GetOverlayHeight() const
{
	return OverlayScratch != nullptr ? OverlayScratch->Height : 0;
}

bool UAcOverlayComposite::IsOverlayPresent() const
{
	return OverlayScratch != nullptr &&
		(OverlayScratch->Flags & AC_OVERLAY_PRESENT) != 0 &&
		OverlayScratch->Width > 0 && OverlayScratch->Height > 0;
}

void UAcOverlayComposite::SetLegacyViewActive(bool bActive)
{
	if (bLegacyViewActive == bActive) return;
	bLegacyViewActive = bActive;
	// The native backend's Original View is an emulation without Decal in its frame, so the
	// sidecar's overlay moves above it instead of retiring.
	if (bNativeSource)
	{
		PlaceOverlayWidget();
		return;
	}
	if (bActive)
	{
		UnregisterOverlayInput();
		if (OverlayWidget.IsValid()) OverlayWidget->SetVisibility(EVisibility::Collapsed);
	}
	// The bridge retired the old channel on entry. On return, keep both the
	// widget and its input preprocessor dormant until UpdateOverlay accepts a
	// newer publication.
}
