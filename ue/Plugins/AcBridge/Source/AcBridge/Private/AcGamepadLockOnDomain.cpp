#include "AcGamepadLockOnDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcNameplateRoster.h"
#include "AcObjectMirror.h"
#include "AcSelectionIndicatorDomain.h"
#include "AcTargetHud.h"
#include "AcTargetHudDomain.h"
#include "AcTeleportGate.h"
#include "AcUiModel.h"
#include "AcWorldOverlayAnchor.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"

/** Between the eyes and the chest, on the player and the target alike. */
static constexpr double SightHeight = 0.8;

void UAcGamepadLockOnDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	UiModel = Owner.GetUiModel();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	TargetHud = Owner.GetDomain<UAcTargetHudDomain>();
	Markers = Owner.GetDomain<UAcSelectionIndicatorDomain>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
}

void UAcGamepadLockOnDomain::Deinitialize()
{
	OnBridgeLost();
	Subsystem = nullptr;
	UiModel = nullptr;
	Mirror = nullptr;
	TargetHud = nullptr;
	Markers = nullptr;
	TeleportGate = nullptr;
}

void UAcGamepadLockOnDomain::OnBridgeLost()
{
	if (UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->GetGamepadLockOn().Follow({}, 0.0f);
	}
	if (Markers)
	{
		Markers->SetLockedOn(false);
	}
}

bool UAcGamepadLockOnDomain::MayLockOn(const FAcNameplate& Plate, bool bInCombat)
{
	return Plate.Relation == EAcNameplateRelation::Hostile ? bInCombat || !Plate.bPlayer
		: !bInCombat && Plate.Relation == EAcNameplateRelation::Npc;
}

bool UAcGamepadLockOnDomain::IsInSight(const FAcFrameContextV2& Ctx, const AActor& Player, const AActor& Target) const
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcGamepadLockOnSight), /*bTraceComplex*/ true);
	Params.AddIgnoredActor(&Player);
	Params.AddIgnoredActor(&Target);
	return !Ctx.World->LineTraceTestByChannel(
		Player.GetActorLocation() + AcWorldOverlayAnchor::HeadOffset(Player) * SightHeight,
		Target.GetActorLocation() + AcWorldOverlayAnchor::HeadOffset(Target) * SightHeight, ECC_Camera, Params);
}

void UAcGamepadLockOnDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Input)
	{
		return;
	}
	FAcGamepadLockOn& LockOn = Input->GetGamepadLockOn();
	FAcGamepadLockOn::FFacts Facts;
	if (Ctx.bInWorld && Ctx.World && UiModel && Mirror && Input->CanUseGamepadLockOn())
	{
		const FAcUiVitals& Vitals = UiModel->GetVitals();
		Facts.bCanLock = !(TeleportGate && TeleportGate->IsHolding()) && !(Vitals.bValid && Vitals.HealthCurrent <= 0);
		Facts.bPadInUse = Input->GetLastInputDevice() == EAcInputDevice::Gamepad;
		Facts.bInCombat = Input->GetCombatMode() != EAcInputCombatModes::Peace;
		Facts.bHelping = Input->GetGamepadSides().IsHelping();
		Facts.bAutomatic = Input->GetGamepadSettings().bLockOnInCombat;
		const FAcUiSelection& Selection = UiModel->GetSelection();
		const uint32 SelectedId = Selection.bValid && Selection.bHasTarget ? static_cast<uint32>(Selection.SelectedIid) : 0;
		Facts.SelectedId = SelectedId;
		const FAcNameplate* const Plate = SelectedId == 0 ? nullptr : UiModel->GetNameplates().Entries.FindByPredicate(
			[SelectedId](const FAcNameplate& Entry) { return Entry.ObjectIid == SelectedId; });
		Facts.bRefused = Plate && Plate->Relation != EAcNameplateRelation::Unknown && !MayLockOn(*Plate, Facts.bInCombat);
		const AActor* const Player = Mirror->FindMirroredActor(Ctx.PlayerGuid);
		const AActor* const Target = Plate && MayLockOn(*Plate, Facts.bInCombat) ? Mirror->FindMirroredActor(SelectedId) : nullptr;
		if (Player && Target)
		{
			Facts.TargetId = SelectedId;
			Facts.Offset = Target->GetActorLocation() - Player->GetActorLocation();
			Facts.bInSight = Facts.bPadInUse && IsInSight(Ctx, *Player, *Target);
		}
	}
	LockOn.Follow(Facts, Dt);
	if (UAcTargetHudWidget* const Hud = TargetHud ? TargetHud->GetHudWidget() : nullptr)
	{
		Hud->SetLockedOn(LockOn.IsLocked());
	}
	if (Markers)
	{
		Markers->SetLockedOn(LockOn.IsLocked());
	}
}
