#include "AcBarberDomain.h"

#include "AcAppearanceEditorRows.h"
#include "AcBarberWidget.h"
#include "AcLegacyViewDomain.h"
#include "AcRetailBarberSurface.h"
#include "AcRetailUiDomain.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPreviewStage.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeBarber.h"
#include "AcPreWorldArt.h"
#include "AcPreWorldCreationStep.h"
#include "AcUiWindowManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "Misc/Crc.h"

#define LOCTEXT_NAMESPACE "MattekarBarber"

/** The registry's id for the Barber window. */
static const FName GAcBarberPanelId(TEXT("Barber"));
/** A request the bridge has not answered in this long is given up (its edits go back to the echo). */
static constexpr float GAcBarberInFlightTimeoutSeconds = 3.0f;
/** A taken edit the echo has not shown in this long (the bridge kept another value) stops covering it. */
static constexpr float GAcBarberConfirmSeconds = 0.5f;

/** The barber request that sets Field (CHOOSE with its option kind, or SHADE with its target); false for others. */
static bool BarberRequestFor(EAcPreWorldCreationField Field, uint32& OutOperation, uint32& OutTarget)
{
	OutOperation = AC_BARBER_OP_CHOOSE;
	switch (Field)
	{
	case EAcPreWorldCreationField::Eyes: OutTarget = AC_PREWORLD_CREATION_OPTION_EYES; return true;
	case EAcPreWorldCreationField::Nose: OutTarget = AC_PREWORLD_CREATION_OPTION_NOSE; return true;
	case EAcPreWorldCreationField::Mouth: OutTarget = AC_PREWORLD_CREATION_OPTION_MOUTH; return true;
	case EAcPreWorldCreationField::HairStyle: OutTarget = AC_PREWORLD_CREATION_OPTION_HAIR_STYLE; return true;
	case EAcPreWorldCreationField::HairColor: OutTarget = AC_PREWORLD_CREATION_OPTION_HAIR_COLOR; return true;
	case EAcPreWorldCreationField::EyeColor: OutTarget = AC_PREWORLD_CREATION_OPTION_EYE_COLOR; return true;
	case EAcPreWorldCreationField::SkinShade:
		OutOperation = AC_BARBER_OP_SHADE;
		OutTarget = AC_BARBER_SHADE_SKIN;
		return true;
	case EAcPreWorldCreationField::HairShade:
		OutOperation = AC_BARBER_OP_SHADE;
		OutTarget = AC_BARBER_SHADE_HAIR;
		return true;
	default:
		OutOperation = AC_BARBER_OP_NONE;
		OutTarget = 0u;
		return false;
	}
}

/** The proposal's index for a CHOOSE target (an AcPreWorldCreationOptionKind), or null. */
template <typename ProposalType>
static auto* BarberChoiceSlot(ProposalType& Proposal, uint32 Kind)
{
	switch (Kind)
	{
	case AC_PREWORLD_CREATION_OPTION_EYES: return &Proposal.eyes_index;
	case AC_PREWORLD_CREATION_OPTION_NOSE: return &Proposal.nose_index;
	case AC_PREWORLD_CREATION_OPTION_MOUTH: return &Proposal.mouth_index;
	case AC_PREWORLD_CREATION_OPTION_HAIR_STYLE: return &Proposal.hair_style_index;
	case AC_PREWORLD_CREATION_OPTION_HAIR_COLOR: return &Proposal.hair_color_index;
	case AC_PREWORLD_CREATION_OPTION_EYE_COLOR: return &Proposal.eye_color_index;
	default: return static_cast<decltype(&Proposal.eyes_index)>(nullptr);
	}
}

/** The proposal's shade for a SHADE target (an AcBarberShadeTarget), or null. */
template <typename ProposalType>
static auto* BarberShadeSlot(ProposalType& Proposal, uint32 Target)
{
	return Target == AC_BARBER_SHADE_SKIN ? &Proposal.skin_shade
		: Target == AC_BARBER_SHADE_HAIR ? &Proposal.hair_shade
		: static_cast<decltype(&Proposal.skin_shade)>(nullptr);
}

void UAcBarberDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
	if (UGameInstance* GameInstance = Owner.GetWorld() ? Owner.GetWorld()->GetGameInstance() : nullptr)
	{
		PreWorldArt = GameInstance->GetSubsystem<UAcPreWorldArtSubsystem>();
	}
	PreviewStage = NewObject<UAcCharacterPreviewStage>(this, TEXT("BarberPreviewStage"));
}

void UAcBarberDomain::Deinitialize()
{
	OnBridgeLost();
	if (PreviewStage)
	{
		PreviewStage->Teardown();
	}
	TeardownWindow();
	PreviewStage = nullptr;
	PreWorldArt = nullptr;
	Subsystem = nullptr;
}

void UAcBarberDomain::OnBridgeLost()
{
	// A new bridge publishes its own session; this one's went with it.
	ResetEdits();
	Session = FAcBarberSessionState();
	bHaveSession = false;
	bHaveCatalog = false;
	bHaveState = false;
	LastSessionSeq = 0u;
	LastCatalogSeq = 0u;
	LastStateSeq = 0u;
	RefreshWindow();
	RefreshRetailSurface();
	UpdatePreview(0.0f);
}

void UAcBarberDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Opened only by the session; the frame's close, Escape and ac_ui all Cancel here.
	const TWeakObjectPtr<UAcBarberDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcBarberDomain* Domain = Weak.Get();
		if (!Domain || !Domain->Cancel())
		{
			return false;
		}
		Outcome.Via = TEXT("UAcBarberDomain::Cancel");
		return true;
	};
	WindowManager.RegisterWindowHooks(GAcBarberPanelId, MoveTemp(Hooks));
}

void UAcBarberDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Subsystem)
	{
		return;
	}
	if (bInWorld && !Ctx.bInWorld)
	{
		// Leaving the world ends the barber: retail's page goes with the character.
		ResetEdits();
	}
	bInWorld = Ctx.bInWorld;
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	// The reader, not the writer: under the UI gallery the writer opens no section (#3021).
	FAcBarberSessionState NewSession;
	FAcPreWorldCreationCatalogState NewCatalog;
	FAcPreWorldCreationStateState NewState;
	bool bSessionRead = false;
	bool bCatalogRead = false;
	bool bStateRead = false;
	if (Reader && Reader->IsNative())
	{
		bSessionRead = Reader->ReadNativeBarber(LastSessionSeq, NewSession, NewCatalog, NewState);
		bCatalogRead = bSessionRead;
		bStateRead = bSessionRead;
	}
	else if (Reader)
	{
		bSessionRead = Reader->ReadBarberSession(LastSessionSeq, NewSession);
		// The pre-world domain has its own cursors for the shared creation channels.
		bCatalogRead = Reader->ReadPreWorldCreationCatalog(LastCatalogSeq, NewCatalog);
		bStateRead = Reader->ReadPreWorldCreationState(LastStateSeq, NewState);
	}
	Advance(bSessionRead ? &NewSession : nullptr, bCatalogRead ? &NewCatalog : nullptr,
		bStateRead ? &NewState : nullptr, Dt);
	RefreshRetailSurface();
	if (PreviewStage)
	{
		// Size 1 without a player row, never the last player's size.
		const FAcAnimatedObjectPresentationFrameV1* Player =
			Ctx.bInWorld ? Ctx.PresentationFrame().FindObject(Ctx.PlayerGuid) : nullptr;
		PreviewStage->SetFigureScale(Player ? Player->Object.scale : 1.0f);
	}
	UpdatePreview(Dt);
	if (!bInWorld && !bWindowInjected)
	{
		TeardownWindow();
	}
}

void UAcBarberDomain::Advance(const FAcBarberSessionState* InSession, const FAcPreWorldCreationCatalogState* InCatalog,
	const FAcPreWorldCreationStateState* InState, float Dt)
{
	if (InSession)
	{
		ApplySession(*InSession);
	}
	if (InCatalog)
	{
		// The creator's catalog on the same channel (character select) is not the barber's.
		bHaveCatalog = InCatalog->bValid && InCatalog->bBarber;
		if (bHaveCatalog)
		{
			Catalog = *InCatalog;
		}
	}
	if (InState)
	{
		bHaveState = InState->bValid && InState->bBarber;
		if (bHaveState)
		{
			State = *InState;
			// A look published after the bridge took the edits shows what came of them.
			Confirming.Reset();
		}
	}
	Pump(Dt);
	RefreshWindow();
}

void UAcBarberDomain::ApplySession(const FAcBarberSessionState& InSession)
{
	const bool bNewSession = !bHaveSession || InSession.BridgeEpoch != Session.BridgeEpoch ||
		InSession.SessionGeneration != Session.SessionGeneration;
	if (bNewSession || !InSession.bOpen)
	{
		// A new opening starts from the bridge's look; a closed page takes its edits with it.
		ResetEdits();
		if (RetailSurface)
		{
			RetailSurface->Hide();
		}
	}
	Session = InSession;
	bHaveSession = true;
}

bool UAcBarberDomain::IsSessionOpen() const
{
	return bInWorld && bHaveSession && Session.bValid && Session.bOpen;
}

bool UAcBarberDomain::IsWindowShown() const
{
	return IsSessionOpen() &&
		!(ClosedBridgeEpoch == Session.BridgeEpoch && ClosedGeneration == Session.SessionGeneration);
}

bool UAcBarberDomain::IsReady() const
{
	// The look must be this character's (a barber state from an earlier opening is replaced on the next).
	return IsSessionOpen() && bHaveCatalog && bHaveState &&
		(Session.HeritageKey == 0u || State.Echo.heritage_key == Session.HeritageKey) &&
		(Session.GenderKey == 0u || State.Echo.gender_key == Session.GenderKey);
}

bool UAcBarberDomain::IsApplying() const
{
	return bApplyQueued || bApplyTaken || (InFlight.IsSet() && InFlight->Operation == AC_BARBER_OP_APPLY);
}

AcPreWorldCreationProposal UAcBarberDomain::GetPresentedLook() const
{
	AcPreWorldCreationProposal Look = State.Echo;
	const auto Lay = [&Look](const FBarberEdit& Edit)
	{
		if (Edit.Operation == AC_BARBER_OP_CHOOSE)
		{
			if (int32* Slot = BarberChoiceSlot(Look, Edit.Target))
			{
				*Slot = Edit.Value;
			}
		}
		else if (Edit.Operation == AC_BARBER_OP_SHADE)
		{
			if (float* Slot = BarberShadeSlot(Look, Edit.Target))
			{
				*Slot = Edit.Shade;
			}
		}
	};
	// Oldest first, so the newest edit of a target wins.
	for (const FBarberEdit& Edit : Confirming)
	{
		Lay(Edit);
	}
	if (InFlight.IsSet())
	{
		Lay(*InFlight);
	}
	for (const FBarberEdit& Edit : Pending)
	{
		Lay(Edit);
	}
	return Look;
}

bool UAcBarberDomain::IsOptionOn(int32 Option) const
{
	if (Option < 0 || Option >= static_cast<int32>(AC_BARBER_OPTION_MAX))
	{
		return false;
	}
	bool bOn = (Session.OptionState & (1u << Option)) != 0u;
	const auto Lay = [Option, &bOn](const FBarberEdit& Edit)
	{
		if (Edit.Operation == AC_BARBER_OP_OPTION && Edit.Target == static_cast<uint32>(Option))
		{
			bOn = Edit.Value != 0;
		}
	};
	for (const FBarberEdit& Edit : Confirming)
	{
		Lay(Edit);
	}
	if (InFlight.IsSet())
	{
		Lay(*InFlight);
	}
	for (const FBarberEdit& Edit : Pending)
	{
		Lay(Edit);
	}
	return bOn;
}

bool UAcBarberDomain::CanStep(EAcPreWorldCreationField Field, int32 Direction) const
{
	return IsReady() && !IsApplying() &&
		AcPreWorldCreationStep::Step(Catalog, GetPresentedLook(), Field, 0, Direction).IsSet();
}

FText UAcBarberDomain::GetStatus() const
{
	if (!Status.IsEmpty())
	{
		return Status;
	}
	return IsApplying() ? LOCTEXT("Applying", "Applying your new look...") : FText::GetEmpty();
}

const FAcPreWorldArtAppearance* UAcBarberDomain::GetAppearance() const
{
	if (AppearanceOverride.IsValid())
	{
		return AppearanceOverride.Get();
	}
	return PreWorldArt ? &PreWorldArt->GetAppearance() : nullptr;
}

UMaterialInterface* UAcBarberDomain::GetPreviewFigure() const
{
	return PreviewStage ? PreviewStage->GetFigureMaterial() : nullptr;
}

void UAcBarberDomain::Step(EAcPreWorldCreationField Field, int32 Direction)
{
	if (!IsReady() || IsApplying())
	{
		return;
	}
	if (const TOptional<AcPreWorldCreationProposal> Next =
		AcPreWorldCreationStep::Step(Catalog, GetPresentedLook(), Field, 0, Direction))
	{
		QueueChanges(*Next);
	}
}

void UAcBarberDomain::Choose(EAcPreWorldCreationField Field, int32 Value)
{
	if (!IsReady() || IsApplying())
	{
		return;
	}
	if (const TOptional<AcPreWorldCreationProposal> Next =
		AcPreWorldCreationStep::Choose(Catalog, GetPresentedLook(), Field, Value))
	{
		QueueChanges(*Next);
	}
}

void UAcBarberDomain::ChooseShade(EAcPreWorldCreationField Field, float Shade)
{
	if (!IsReady() || IsApplying())
	{
		return;
	}
	if (const TOptional<AcPreWorldCreationProposal> Next =
		AcPreWorldCreationStep::ChooseShade(GetPresentedLook(), Field, Shade))
	{
		QueueChanges(*Next);
	}
}

void UAcBarberDomain::SetOption(int32 Option, bool bOn)
{
	if (!IsReady() || IsApplying() || Option < 0 || Option >= static_cast<int32>(AC_BARBER_OPTION_MAX) ||
		(Session.OptionMask & (1u << Option)) == 0u || IsOptionOn(Option) == bOn)
	{
		return;
	}
	FBarberEdit Edit;
	Edit.Operation = AC_BARBER_OP_OPTION;
	Edit.Target = static_cast<uint32>(Option);
	Edit.Value = bOn ? 1 : 0;
	QueueEdit(Edit);
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	Pump(0.0f);
	RefreshWindow();
}

void UAcBarberDomain::QueueChanges(const AcPreWorldCreationProposal& Next)
{
	const AcPreWorldCreationProposal Shown = GetPresentedLook();
	for (const EAcPreWorldCreationField Field : AcAppearanceEditorRows::FaceAndHairFields)
	{
		FBarberEdit Edit;
		if (!BarberRequestFor(Field, Edit.Operation, Edit.Target))
		{
			continue;
		}
		if (Edit.Operation == AC_BARBER_OP_CHOOSE)
		{
			const int32* Before = BarberChoiceSlot(Shown, Edit.Target);
			const int32* After = BarberChoiceSlot(Next, Edit.Target);
			if (!Before || !After || *Before == *After)
			{
				continue;
			}
			Edit.Value = *After;
		}
		else
		{
			const float* Before = BarberShadeSlot(Shown, Edit.Target);
			const float* After = BarberShadeSlot(Next, Edit.Target);
			if (!Before || !After || *Before == *After)
			{
				continue;
			}
			Edit.Shade = *After;
		}
		QueueEdit(Edit);
	}
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	Pump(0.0f);
	RefreshWindow();
}

void UAcBarberDomain::QueueEdit(const FBarberEdit& Edit)
{
	// One per target: the newest wins and goes when the bridge is free.
	Pending.RemoveAll([&Edit](const FBarberEdit& Queued)
	{
		return Queued.Operation == Edit.Operation && Queued.Target == Edit.Target;
	});
	Pending.Add(Edit);
}

bool UAcBarberDomain::EchoShows(const FBarberEdit& Edit) const
{
	switch (Edit.Operation)
	{
	case AC_BARBER_OP_CHOOSE:
	{
		const int32* Slot = BarberChoiceSlot(State.Echo, Edit.Target);
		return Slot && *Slot == Edit.Value;
	}
	case AC_BARBER_OP_SHADE:
	{
		const float* Slot = BarberShadeSlot(State.Echo, Edit.Target);
		return Slot && *Slot == Edit.Shade;
	}
	case AC_BARBER_OP_OPTION:
		return ((Session.OptionState & (1u << Edit.Target)) != 0u) == (Edit.Value != 0);
	default:
		return false;
	}
}

bool UAcBarberDomain::IsNoOp(const FBarberEdit& Edit) const
{
	const auto SameTarget = [&Edit](const FBarberEdit& Other)
	{
		return Other.Operation == Edit.Operation && Other.Target == Edit.Target;
	};
	return EchoShows(Edit) && !(InFlight.IsSet() && SameTarget(*InFlight)) &&
		!Confirming.ContainsByPredicate(SameTarget);
}

void UAcBarberDomain::Pump(float Dt)
{
	if (!IsSessionOpen())
	{
		ResetEdits();
		return;
	}
	if (InFlight.IsSet())
	{
		if (Session.LastRequestSeq == InFlight->Seq)
		{
			const FBarberEdit Answered = *InFlight;
			InFlight.Reset();
			Resolve(Answered, Session.LastResult);
		}
		else if ((InFlight->Seconds += Dt) > GAcBarberInFlightTimeoutSeconds)
		{
			// No answer came: treat it as refused rather than hold every later edit.
			const FBarberEdit Lost = *InFlight;
			InFlight.Reset();
			Resolve(Lost, AC_BARBER_RESULT_REFUSED);
		}
	}
	Confirming.RemoveAll([this, Dt](FBarberEdit& Edit)
	{
		Edit.Seconds += Dt;
		return EchoShows(Edit) || Edit.Seconds > GAcBarberConfirmSeconds;
	});
	if (bCancelQueued)
	{
		// Cancel needs no answer: it goes as soon as the bridge has taken the last request.
		FBarberEdit CancelEdit;
		CancelEdit.Operation = AC_BARBER_OP_CANCEL;
		if (Send(CancelEdit))
		{
			bCancelQueued = false;
		}
		return;
	}
	if (InFlight.IsSet())
	{
		return;
	}
	while (!Pending.IsEmpty())
	{
		if (IsNoOp(Pending[0]))
		{
			Pending.RemoveAt(0);
			continue;
		}
		FBarberEdit Next = Pending[0];
		if (Send(Next))
		{
			Pending.RemoveAt(0);
			InFlight = Next;
		}
		return;
	}
	if (bApplyQueued)
	{
		FBarberEdit ApplyEdit;
		ApplyEdit.Operation = AC_BARBER_OP_APPLY;
		if (Send(ApplyEdit))
		{
			bApplyQueued = false;
			InFlight = ApplyEdit;
		}
	}
}

void UAcBarberDomain::Resolve(const FBarberEdit& Edit, uint32 Result)
{
	const bool bRefused = Result == AC_BARBER_RESULT_REFUSED;
	if (Edit.Operation == AC_BARBER_OP_APPLY)
	{
		bApplyTaken = !bRefused;
		if (bRefused)
		{
			SetStatus(LOCTEXT("ApplyRefused", "Your new look wasn't applied. Try again."), EAcUiTone::Warning);
		}
		return;
	}
	if (Edit.Operation == AC_BARBER_OP_CANCEL)
	{
		return;
	}
	if (bRefused)
	{
		// Back to the bridge's look: every edit behind the refused one was made on top of it.
		Pending.Reset();
		Confirming.Reset();
		bApplyQueued = false;
		SetStatus(LOCTEXT("EditRefused", "The barber didn't take that change."), EAcUiTone::Warning);
		return;
	}
	if (!EchoShows(Edit))
	{
		FBarberEdit Taken = Edit;
		Taken.Seconds = 0.0f;
		Confirming.Add(Taken);
	}
}

bool UAcBarberDomain::Send(FBarberEdit& Edit)
{
	FAcBarberRequest Request;
	Request.Operation = Edit.Operation;
	Request.Target = Edit.Target;
	Request.Value = Edit.Value;
	Request.Shade = Edit.Shade;
	uint32 Seq = 0u;
	bool bSent = false;
#if WITH_DEV_AUTOMATION_TESTS
	if (RequestSinkForTesting)
	{
		bSent = RequestSinkForTesting(Session.BridgeEpoch, Session.SessionGeneration, Request, Seq);
	}
	else
#endif
	{
		const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
		if (Reader && Reader->IsNative())
		{
			if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
			{
				AcBarberRequest NativeRequest{};
				NativeRequest.bridge_epoch = Session.BridgeEpoch;
				NativeRequest.session_generation = Session.SessionGeneration;
				NativeRequest.operation = Request.Operation;
				NativeRequest.target = Request.Target;
				NativeRequest.value = Request.Value;
				NativeRequest.shade = Request.Shade;
				bSent = AcLobbyNativeBarber::RequestBarber(*Lobby, NativeRequest, Seq);
			}
		}
		else
		{
			FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
			bSent = Writer && Writer->EnsureOpen() &&
				Writer->SubmitBarberRequest(Session.BridgeEpoch, Session.SessionGeneration, Request, Seq);
		}
	}
	if (bSent)
	{
		Edit.Seq = Seq;
		Edit.Seconds = 0.0f;
	}
	return bSent;
}

void UAcBarberDomain::Apply()
{
	if (!IsReady() || IsApplying())
	{
		return;
	}
	bApplyQueued = true;
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	Pump(0.0f);
	RefreshWindow();
}

bool UAcBarberDomain::Cancel()
{
	if (!IsWindowShown())
	{
		return false;
	}
	// Closed at once, with no question (the user's call: the player was warned when giving the note); retail's
	// Cancel follows as soon as the bridge takes it.
	ClosedBridgeEpoch = Session.BridgeEpoch;
	ClosedGeneration = Session.SessionGeneration;
	Pending.Reset();
	Confirming.Reset();
	bApplyQueued = false;
	bCancelQueued = true;
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	Pump(0.0f);
	RefreshWindow();
	RefreshRetailSurface();
	return true;
}

void UAcBarberDomain::ResetEdits()
{
	Pending.Reset();
	InFlight.Reset();
	Confirming.Reset();
	bApplyQueued = false;
	bApplyTaken = false;
	bCancelQueued = false;
	Status = FText::GetEmpty();
	StatusTone = EAcUiTone::Normal;
}

void UAcBarberDomain::SetStatus(const FText& Text, EAcUiTone Tone)
{
	Status = Text;
	StatusTone = Text.IsEmpty() ? EAcUiTone::Normal : Tone;
}

void UAcBarberDomain::RotatePreview(float DeltaDegrees)
{
	if (PreviewStage)
	{
		PreviewStage->Rotate(DeltaDegrees);
	}
}

void UAcBarberDomain::PanPreview(float DeltaHorizontal, float DeltaVertical)
{
	if (PreviewStage)
	{
		PreviewStage->Pan(DeltaHorizontal, DeltaVertical);
	}
}

void UAcBarberDomain::ZoomPreview(float Notches)
{
	if (PreviewStage)
	{
		PreviewStage->Zoom(Notches);
	}
}

float UAcBarberDomain::GetPreviewDistance() const
{
	return PreviewStage ? PreviewStage->GetDistance() : 0.0f;
}

void UAcBarberDomain::SetPreviewPresentedSize(const FVector2D& Pixels)
{
	if (PreviewStage)
	{
		PreviewStage->SetPresentedSize(static_cast<float>(Pixels.X), static_cast<float>(Pixels.Y));
	}
}

uint32 UAcBarberDomain::ComputeViewKey() const
{
	const AcPreWorldCreationProposal Look = GetPresentedLook();
	uint32 Options = 0u;
	for (int32 Option = 0; Option < static_cast<int32>(AC_BARBER_OPTION_MAX); ++Option)
	{
		Options |= IsOptionOn(Option) ? (1u << Option) : 0u;
	}
	const uint32 Words[] = {IsWindowShown() ? 1u : 0u, IsReady() ? 1u : 0u, IsApplying() ? 1u : 0u,
		Session.HeritageKey, Session.OptionMask, Options, static_cast<uint32>(Catalog.Generation),
		static_cast<uint32>(Catalog.Options.Num()), static_cast<uint32>(State.StateGeneration),
		PreWorldArt ? static_cast<uint32>(PreWorldArt->GetGeneration()) : 0u, static_cast<uint32>(GetStatusTone())};
	uint32 Key = FCrc::MemCrc32(&Look, sizeof(Look));
	Key = FCrc::MemCrc32(Words, sizeof(Words), Key);
	return FCrc::StrCrc32(*GetStatus().ToString(), Key);
}

void UAcBarberDomain::RefreshWindow()
{
	if (IsWindowShown())
	{
		EnsureWindow();
	}
	if (!Window)
	{
		return;
	}
	// Every tick asks; the window rebuilds its rows only when what it shows changed.
	const uint32 Key = ComputeViewKey();
	if (bViewKeyValid && Key == ViewKey)
	{
		return;
	}
	ViewKey = Key;
	bViewKeyValid = true;
	Window->Refresh();
}

void UAcBarberDomain::EnsureWindow()
{
	if (Window)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	Window = CreateWidget<UAcBarberWidget>(World, UAcBarberWidget::StaticClass());
	bViewKeyValid = false;
	if (Window)
	{
		Window->SetBarberDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Window);
	}
}

void UAcBarberDomain::TeardownWindow()
{
	if (Window && !bWindowInjected)
	{
		Window->RemoveFromParent();
		Window->SetBarberDomain(nullptr);
		Window = nullptr;
		bViewKeyValid = false;
	}
}

void UAcBarberDomain::RefreshRetailSurface()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = IsWindowShown() && Host && Host->IsHosting() && Legacy
		? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		if (RetailSurface)
		{
			RetailSurface->Hide();
			RetailSurface = nullptr;
		}
		return;
	}
	if (!RetailSurface)
	{
		RetailSurface = CreateWidget<UAcRetailBarberSurface>(Subsystem->GetWorld(), UAcRetailBarberSurface::StaticClass());
	}
	if (RetailSurface)
	{
		RetailSurface->Sync(*this, *Host, Appearance.ToSharedRef());
	}
}

void UAcBarberDomain::UpdatePreview(float Dt)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!PreviewStage)
	{
		return;
	}
	UMaterialInterface* const Shown = PreviewStage->GetFigureMaterial();
	const bool bStand = World && IsWindowShown() && IsReady() && State.bPreviewValid && State.PreviewSetupId != 0u;
	if (bStand)
	{
		// Framed on the face, as the creator's Appearance page frames it for the heritage (#2198).
		PreviewStage->SetFraming(EAcCharacterPreviewFraming::Face, State.Echo.heritage_key);
		PreviewStage->SetBarberEnvironment(RetailSurface ? RetailSurface->GetEnvironmentSetup() : 0);
		PreviewStage->Update(*World, *Subsystem, State.PreviewSetupId, State.StateGeneration,
			FAcCharacterPreviewComposition{State.PartSwaps, State.TextureOverrides, State.PaletteShifts, State.Palettes,
				State.PartTextureChanges},
			Dt);
	}
	else if (Shown || PreviewStage->GetActor())
	{
		PreviewStage->Teardown();
	}
	if (Window && PreviewStage->GetFigureMaterial() != Shown)
	{
		Window->SetPreviewFigure(PreviewStage->GetFigureMaterial());
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcBarberDomain::ConnectForTesting(UAcBarberWidget& InWindow,
	TFunction<bool(uint32 BridgeEpoch, uint32 SessionGeneration, const FAcBarberRequest& Request,
		uint32& OutPublishSeq)> RequestSink,
	TSharedPtr<const FAcPreWorldArtAppearance> InAppearance)
{
	Window = &InWindow;
	Window->SetBarberDomain(this);
	bWindowInjected = true;
	bViewKeyValid = false;
	RequestSinkForTesting = MoveTemp(RequestSink);
	AppearanceOverride = MoveTemp(InAppearance);
}

void UAcBarberDomain::ApplyForTesting(const FAcBarberSessionState* InSession,
	const FAcPreWorldCreationCatalogState* InCatalog, const FAcPreWorldCreationStateState* InState, bool bInWorldNow,
	float Dt)
{
	if (bInWorld && !bInWorldNow)
	{
		ResetEdits();
	}
	bInWorld = bInWorldNow;
	Advance(InSession, InCatalog, InState, Dt);
}
#endif

#undef LOCTEXT_NAMESPACE
