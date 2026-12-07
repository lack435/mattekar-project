// Restored Characters (issue #2722): the per-object choice between a Setup's Classic runtime rig
// and its Restored outfit. UAcCharacterPresentationDomain is declared once in the public header
// and implemented across several translation units; this one owns only the Restored state.

#include "AcCharacterPresentationDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCreatureAppearance.h"
#include "AcItemReplacement.h"
#include "AcRestoredOutfits.h"
#include "AcReviewHotkey.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "Algo/AllOf.h"
#include "Engine/SkeletalMesh.h"
#include "MattekarRenditionSubsystem.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Misc/Parse.h"
#include "ac_bridge_protocol.h"

// A/B review of Restored Characters while they animate (development builds only): 0 presents
// every character Classic without a rendition commit, 1 follows the Characters setting. The gate
// reads it each frame, so the swap is immediate. F1 flips it (AcPollRestoredCharactersHotkey); not
// F8, which ejects from the pawn in Play In Editor, nor F7, the Original View toggle.
#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarRestoredCharacters(TEXT("ac.RestoredCharacters"), 1,
	TEXT("1: Restored Characters follow the Characters setting. 0: present Classic (A/B review)."));

static void AcToggleRestoredCharacters()
{
	CVarRestoredCharacters->Set(CVarRestoredCharacters.GetValueOnGameThread() != 0 ? 0 : 1, ECVF_SetByConsole);
	UE_LOG(LogAcCharacter, Display, TEXT("Restored Characters: %s"),
		CVarRestoredCharacters.GetValueOnGameThread() != 0 ? TEXT("Restored") : TEXT("Classic"));
}

static FAutoConsoleCommand CmdRestoredCharactersToggle(TEXT("ac.RestoredCharacters.Toggle"),
	TEXT("Flip ac.RestoredCharacters between Classic and Restored."),
	FConsoleCommandDelegate::CreateStatic(&AcToggleRestoredCharacters));
#endif

#if !UE_BUILD_SHIPPING
static void AcReloadWornClothing(UWorld* World)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (UAcCharacterPresentationDomain* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr)
	{
		Characters->ReloadWornClothing();
	}
}

static FAutoConsoleCommandWithWorld CmdWornReload(TEXT("ac.WornReload"),
	TEXT("Read the worn registrations and payloads again (ADR 0056) and rebuild every outfit, without restarting Play."),
	FConsoleCommandWithWorldDelegate::CreateStatic(&AcReloadWornClothing));

static void AcWriteWornWidths(const TArray<FString>& Args, UWorld* World)
{
	// Exactly 0x and eight hex digits, so a mistyped argument never writes another Setup's widths.
	const FString Digits = Args.Num() == 1 && Args[0].Len() == 10 && Args[0].StartsWith(TEXT("0x")) ? Args[0].Mid(2) : FString();
	const bool bHex = !Digits.IsEmpty() && Algo::AllOf(Digits, [](TCHAR Character) { return FChar::IsHexDigit(Character); });
	const uint32 SetupId = bHex ? FParse::HexNumber(*Digits) : 0;
	if (SetupId >> 24 != 0x02)
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("usage: ac.WornWriteWidths 0x02xxxxxx (the Setup of a body wearing the garment)"));
		return;
	}
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (UAcCharacterPresentationDomain* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr)
	{
		Characters->WriteWornWidths(SetupId);
	}
}

static FAutoConsoleCommandWithWorldAndArgs CmdWornWriteWidths(TEXT("ac.WornWriteWidths"),
	TEXT("ac.WornWriteWidths 0x02xxxxxx: write widths.json into each garment drawn on that body, the reference it widens ")
	TEXT("against on broader bodies (#4892). Use the body the garment was made on."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&AcWriteWornWidths));
#endif

static bool AcRestoredCharactersReviewedOff()
{
#if !UE_BUILD_SHIPPING
	return CVarRestoredCharacters.GetValueOnGameThread() == 0;
#else
	return false;
#endif
}

void AcPollRestoredCharactersHotkey(UWorld* World)
{
#if !UE_BUILD_SHIPPING
	if (AcReviewHotkey::WasPressed(World, EKeys::F1)) { AcToggleRestoredCharacters(); }
#endif
}

uint8 UAcCharacterPresentationDomain::CurrentCharactersRequest() const
{
	if (bCreatureRenditionCommitted || RenditionSubsystem == nullptr)
	{
		return CommittedCharactersRequest;
	}
	// Bootstrap only, as AcCreaturePilotRemastered: a settled status's request.
	const FMattekarRenditionStatusSnapshot& Status = RenditionSubsystem->GetStatusSnapshotRef();
	if ((Status.State != EMattekarRenditionTransitionState::Idle &&
		Status.State != EMattekarRenditionTransitionState::Committed) ||
		Status.RequestedGeneration != Status.CommittedGeneration)
	{
		return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	}
	for (const auto& Family : Status.Families)
	{
		if (Family.Family == EMattekarRenditionFamily::Characters)
		{
			return static_cast<uint8>(Family.Requested);
		}
	}
	return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

bool UAcCharacterPresentationDomain::ResolvesToRestored(uint32 SetupId)
{
	const uint8 Request = CurrentCharactersRequest();
	if (Request == static_cast<uint8>(EMattekarRenditionChoiceV1::Classic) || RenditionSubsystem == nullptr)
	{
		return false;
	}
	// The catalog answer only moves with the plan inputs (a rendition commit or a reconfigured
	// corpus bumps RuntimePlanEpoch), so resolve once per Setup per epoch, not per object per frame.
	FRestoredResolution& Cached = RestoredResolutions.FindOrAdd(SetupId);
	if (Cached.PlanEpoch != RuntimePlanEpoch || Cached.Request != Request)
	{
		FMattekarRenditionAssetResolution Resolution;
		Cached.PlanEpoch = RuntimePlanEpoch;
		Cached.Request = Request;
		Cached.bRestored = RenditionSubsystem->ResolveAcPortalCharacterSkin(
				SetupId, static_cast<EMattekarRenditionChoiceV1>(Request), Resolution) &&
			Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Restored &&
			Resolution.ProviderRole == EMattekarRenditionPackRole::Local;
	}
	return Cached.bRestored;
}

USkeletalMesh* UAcCharacterPresentationDomain::PresentedRuntimeMesh(
	uint32 SetupId, uint32 MotionKey, USkeletalMesh* RigidMesh)
{
	if (RigidMesh == nullptr || PresentingObjectId == 0 || AcRestoredCharactersReviewedOff() ||
		!ResolvesToRestored(SetupId))
	{
		return RigidMesh;
	}
	const FFrameCustomizationIndexV1::FPartGfxV1* Swapped = CustomizationIndex.PartGfxByObject.Find(PresentingObjectId);
	const TArray<uint32>* SwapGfx = Swapped && Swapped->SetupId == SetupId ? &Swapped->Parts : nullptr;
	if (!RestoredOutfits)
	{
		RestoredOutfits = NewObject<UAcRestoredOutfits>(this);
	}
	// Per-part outfits (#2722) for every character and creature with a joint table, whatever it
	// wears, and for their corpses, which wear the same parts (#6057). The joint tables also cover
	// other animated Setups (doors, levers); those stay Classic.
	if (AcIsCreatureBody((PresentingObjectFlags & AC_OBJ_IS_CREATURE) != 0, PresentingWeenieClassId) &&
		RestoredOutfits->CoversSetup(SetupId))
	{
		const FAcRuntimeSkeletalCompose* Compose =
			RuntimeSkeletalCache != nullptr ? RuntimeSkeletalCache->FindCompose(SetupId, MotionKey) : nullptr;
		if (Compose == nullptr || RuntimeContentCache == nullptr)
		{
			return RigidMesh;
		}
		// Each part draws what the client resolved it to: a swapped GfxObj, else the Setup's own.
		TArray<uint32, TInlineAllocator<64>> PartGfx(Compose->PartGfx);
		for (int32 Part = 0; SwapGfx && Part < SwapGfx->Num() && Part < PartGfx.Num(); ++Part)
		{
			if ((*SwapGfx)[Part] != 0)
			{
				PartGfx[Part] = (*SwapGfx)[Part];
			}
		}
		USkeletalMesh* Outfit = nullptr;
		const bool bWornGarments = CurrentCharactersRequest() == static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered);
		// An object's texture set is unknown until this epoch has had a complete override frame: no piece then.
		static const TMap<uint32, uint32> NoOverrides;
		const TMap<uint32, uint32>* Retarget = nullptr;
		if (CustomizationIndex.bRetargetKnown)
		{
			Retarget = CustomizationIndex.RetargetByObject.Find(PresentingObjectId);
			Retarget = Retarget ? Retarget : &NoOverrides;
		}
		if (RestoredOutfits->FindOrBuild(SetupId, *Compose, *RigidMesh, PartGfx, *RuntimeContentCache, Outfit,
				bWornGarments, Retarget, PresentingPartTextureChanges) ==
				EAcRestoredOutfitResult::Pending && PresentingCellId != 0)
		{
			PendingRestoredLandblocks.Add(static_cast<uint16>(PresentingCellId >> 16));
		}
		return Outfit != nullptr ? Outfit : RigidMesh;
	}
	return RigidMesh;
}

const FAcRuntimeSkeletalBoundsBasis* UAcCharacterPresentationDomain::FindRestoredBoundsBasis(
	const USkeletalMesh& Mesh) const
{
	return RestoredOutfits ? RestoredOutfits->FindBoundsBasis(Mesh) : nullptr;
}

const FAcRestoredOutfitCompose* UAcCharacterPresentationDomain::FindRestoredOutfit(const USkeletalMesh& Mesh) const
{
	return RestoredOutfits ? RestoredOutfits->FindCompose(&Mesh) : nullptr;
}

bool UAcCharacterPresentationDomain::AllowsRemasteredCreature(uint32 ObjectId, const USkeletalMesh* DriverMesh) const
{
	const FFrameCustomizationIndexV1::FPartGfxV1* Swapped = CustomizationIndex.PartGfxByObject.Find(ObjectId);
	if (!Swapped || !Swapped->Parts.ContainsByPredicate([](uint32 Gfx) { return Gfx != 0; }))
	{
		return true;
	}
	const FAcRestoredOutfitCompose* Outfit = DriverMesh ? FindRestoredOutfit(*DriverMesh) : nullptr;
	return Outfit && Outfit->bEverySwapWorn;
}

TConstArrayView<uint32> UAcCharacterPresentationDomain::FindSwappedParts(uint32 ObjectId) const
{
	const FFrameCustomizationIndexV1::FPartGfxV1* Swapped = CustomizationIndex.PartGfxByObject.Find(ObjectId);
	return Swapped ? TConstArrayView<uint32>(Swapped->Parts) : TConstArrayView<uint32>();
}

TOptional<uint32> UAcCharacterPresentationDomain::FindDrawnTexture(uint32 ObjectId, uint32 Texture) const
{
	if (!CustomizationIndex.bRetargetKnown) { return {}; }
	const TMap<uint32, uint32>* Retargets = CustomizationIndex.RetargetByObject.Find(ObjectId);
	const uint32* Drawn = Retargets ? Retargets->Find(Texture) : nullptr;
	return Drawn ? *Drawn : Texture;
}

void UAcCharacterPresentationDomain::ReloadWornClothing()
{
	const TArray<FString> Directories = RestoredOutfits ? RestoredOutfits->ReloadWorn() : TArray<FString>();
	for (const FString& Directory : Directories)
	{
		AcItemReplacement::ForgetPayload(Directory);
	}
	WornGarmentMaterials.Reset();
	WornTintMaterials.Reset();
	UE_LOG(LogAcCharacter, Display, TEXT("AC_WORN reload: %d payload directories forgotten; outfits rebuild"),
		Directories.Num());
}

void UAcCharacterPresentationDomain::WriteWornWidths(uint32 SetupId)
{
	const int32 Written = RestoredOutfits ? RestoredOutfits->WriteWornWidths(SetupId) : 0;
	if (Written == 0)
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_WORN no garment has been drawn on setup 0x%08X since the last reload"), SetupId);
	}
}

void UAcCharacterPresentationDomain::ResetRestoredCharacters()
{
	RestoredResolutions.Reset();
	if (RestoredOutfits)
	{
		RestoredOutfits->Reset();
	}
}
