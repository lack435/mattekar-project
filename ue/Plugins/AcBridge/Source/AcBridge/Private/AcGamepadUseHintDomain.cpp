#include "AcGamepadUseHintDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepadSight.h"
#include "AcLobbyDomain.h"
#include "AcObjectMirror.h"
#include "AcTeleportGate.h"
#include "AcUiModel.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "AcGamepadUseHint"

void UAcGamepadUseHintDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	UiModel = Owner.GetUiModel();
}

void UAcGamepadUseHintDomain::Deinitialize()
{
	OnBridgeLost();
	Subsystem = nullptr;
	Mirror = nullptr;
	UiModel = nullptr;
}

void UAcGamepadUseHintDomain::OnBridgeLost()
{
	Hint.Reset();
	Revision = 0;
	Corpses.Reset();
}

bool UAcGamepadUseHintDomain::IsWanted(const FAcFrameContextV2& Ctx) const
{
	const UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	return Input && Ctx.bInWorld && Ctx.World && Mirror && Input->OffersGamepadUse() && IsWorldAtHand();
}

bool UAcGamepadUseHintDomain::IsWorldAtHand() const
{
	// The destination's things are there already while the portal tunnel still covers them or opens.
	const UAcTeleportGate* const Gate = Subsystem ? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	if (Gate && Gate->IsHolding())
	{
		return false;
	}
	const FAcUiVitals* const Vitals = UiModel ? &UiModel->GetVitals() : nullptr;
	return !Vitals || !Vitals->bValid || Vitals->HealthCurrent > 0;
}

void UAcGamepadUseHintDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLobbyDomain* const Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Lobby)
	{
		return;
	}
	const bool bWanted = IsWanted(Ctx);
	FAcNativeUseHint Answer;
	if (Lobby->CopyNativeUseHint(Revision, Answer) && bWanted)
	{
		Corpses = Answer.Corpses;
		Hint.Answer(Answer);
	}
	if (Hint.Tick(bWanted, Dt))
	{
		Ask(Ctx);
	}
}

void UAcGamepadUseHintDomain::Ask(const FAcFrameContextV2& Ctx)
{
	TArray<uint32> BehindWall;
	if (const AActor* const Player = Mirror->FindMirroredActor(Ctx.PlayerGuid))
	{
		BehindWall = Hint.FindBehindWalls(Corpses, Player->GetActorLocation(), FPlatformTime::Seconds(),
			[this, &Ctx, Player](uint32 Id)
			{
				const AActor* const Corpse = Mirror->FindMirroredActor(Id);
				return Corpse && AcGamepadSight::IsBehindWall(*Ctx.World, *Player, *Corpse);
			});
	}
	Subsystem->GetDomain<UAcLobbyDomain>()->AskNativeUseHint(MoveTemp(BehindWall), Hint.GetShown().ObjectId);
}

uint32 UAcGamepadUseHintDomain::TakePress()
{
	Hint.NotePressed();
	return Hint.GetShown().ObjectId;
}

FText UAcGamepadUseHintDomain::Describe(const FAcNativeUseHint& Shown)
{
	const FText Name = FText::FromString(Shown.Name);
	switch (Shown.Kind)
	{
	case EAcNativeUseKind::Talk:
		return FText::Format(LOCTEXT("Talk", "Talk to {0}"), Name);
	case EAcNativeUseKind::Open:
		return FText::Format(LOCTEXT("Open", "Open {0}"), Name);
	case EAcNativeUseKind::Enter:
		return FText::Format(LOCTEXT("Enter", "Enter {0}"), Name);
	case EAcNativeUseKind::PickUp:
		return FText::Format(LOCTEXT("PickUp", "Pick Up {0}"), Name);
	default:
		return FText::Format(LOCTEXT("Use", "Use {0}"), Name);
	}
}

#undef LOCTEXT_NAMESPACE
