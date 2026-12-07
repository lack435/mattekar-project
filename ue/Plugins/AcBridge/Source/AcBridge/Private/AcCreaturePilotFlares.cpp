// Stars of light on an authored creature (fx.json flares, fx-4): one shared Niagara flare per point, riding its bone
// while the pilot is drawn (the Virindi's crystal pendant).

#include "AcCreaturePilotComponent.h"
#include "AcBridgeLog.h"
#include "AcWorldPick.h"
#include "AnimationRuntime.h"
#include "Engine/SkinnedAsset.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

static const TCHAR* const FlareSystemPath =
	TEXT("/Game/Mattekar/RuntimeContent/Effects/Creatures/NS_AcCreatureFlare.NS_AcCreatureFlare");

static TAutoConsoleVariable<int32> CVarCreatureFlares(
	TEXT("ac.CreatureFlares"), 1,
	TEXT("1 draws authored creatures' fx.json flares (the Virindi's crystal); 0 hides them."));

void UAcCreaturePilotComponent::UpdateFlares()
{
	const bool bDraw = Fx && !Fx->Flares.IsEmpty() && !bFailed && IsVisible() && !LastPose.IsEmpty() &&
		CVarCreatureFlares.GetValueOnGameThread() != 0;
	if (!bDraw)
	{
		for (UNiagaraComponent* Flare : FlareComponents)
		{
			if (Flare && Flare->IsVisible()) { Flare->SetVisibility(false); }
		}
		return;
	}
	if (FlareComponents.IsEmpty())
	{
		UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr,FlareSystemPath);
		const USkinnedAsset* Asset = GetSkinnedAsset();
		if (!System || !Asset)
		{
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT object=0x%08X: no flare system"),TargetObjectId);
			Fx->Flares.Reset();
			return;
		}
		const FReferenceSkeleton& Reference = Asset->GetRefSkeleton();
		// The size is the creature's at scale 1; the flare keeps an absolute scale of 1, so it is drawn at the body's.
		const float Scale = static_cast<float>(GetComponentScale().X);
		for (const FAcCreaturePilotFlare& Point : Fx->Flares)
		{
			UNiagaraComponent* Flare = NewObject<UNiagaraComponent>(GetOwner() ? static_cast<UObject*>(GetOwner()) : this);
			Flare->SetFlags(RF_Transient);
			Flare->SetAutoActivate(false);
			Flare->SetAutoDestroy(false);
			// The pose is set during the pilot's tick; ticking last draws the flare where the bone is this frame.
			Flare->SetTickBehavior(ENiagaraTickBehavior::ForceTickLast);
			Flare->SetUsingAbsoluteScale(true);
			// An effect on the creature, not its body: never pick it (#3517).
			Flare->ComponentTags.Add(AcWorldPick::NoPickTag);
			// fx.json places the point in the bind pose; it rides its bone from there.
			Flare->SetupAttachment(this,Point.Bone);
			Flare->SetRelativeLocation(FAnimationRuntime::GetComponentSpaceTransformRefPose(Reference,
				Reference.FindBoneIndex(Point.Bone)).InverseTransformPosition(Point.Position));
			Flare->RegisterComponent();
			Flare->SetAsset(System);
			Flare->SetVariableLinearColor(TEXT("User.Tint"),Point.Colour);
			Flare->SetVariableFloat(TEXT("User.Size"),Point.SizeCm * Scale);
			Flare->SetVariableFloat(TEXT("User.Strength"),Point.Strength);
			Flare->Activate(true);
			FlareComponents.Add(Flare);
		}
	}
	for (UNiagaraComponent* Flare : FlareComponents)
	{
		if (Flare && !Flare->IsVisible()) { Flare->SetVisibility(true); }
	}
}

void UAcCreaturePilotComponent::DestroyFlares()
{
	for (UNiagaraComponent* Flare : FlareComponents)
	{
		if (Flare) { Flare->DestroyComponent(); }
	}
	FlareComponents.Reset();
}
