// Restored Characters (issue #2722): the per-object choice between a Setup's Classic runtime rig
// and its Restored outfit. UAcCharacterPresentationDomain is declared once in the public header
// and implemented across several translation units; this one owns only the Restored state.

#include "AcCharacterPresentationDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterReads.h"
#include "AcCharacterTextureRemaps.h"
#include "AcCreatureAppearance.h"
#include "AcDomainProfile.h"
#include "AcItemReplacement.h"
#include "AcRestoredOutfits.h"
#include "AcReviewHotkey.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcTeleportGate.h"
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

/** The game thread's share of a frame for all new characters' reads together: a warm or fast disk answers within it, and
 *  a slow one no longer holds the frame (#9434). */
static constexpr double AcReadWaitSecondsPerFrame = 0.002;

USkeletalMesh* UAcCharacterPresentationDomain::PresentedRuntimeMesh(
	uint32 SetupId, uint32 MotionKey, USkeletalMesh* RigidMesh)
{
	if (RigidMesh == nullptr || PresentingObjectId == 0)
	{
		return RigidMesh;
	}
	// Its colours are composed in the frame it is first drawn, from palette records a worker reads meanwhile. An
	// existing character without an outfit cannot wait (bPresentingMayAwaitPalettes).
	const auto IsReadingPalettes = [this, SetupId, MotionKey]
	{
		AcDomainProfile::FStep Step(TEXT("palette wait"));
		const FAcRuntimeSkeletalCompose* Compose =
			bPresentingMayAwaitPalettes && RuntimeSkeletalCache && RuntimeContentCache
			? RuntimeSkeletalCache->FindCompose(SetupId, MotionKey) : nullptr;
		const FAcCharacterTextureRemaps Remaps(FindPresentingRetarget(), PresentingPartTextureChanges);
		while (Compose && !ArePresentingPalettesRead(Compose->IndexMaps, Remaps))
		{
			if (!WaitForPresentingReads())
			{
				return true;
			}
		}
		return false;
	};
	if (AcRestoredCharactersReviewedOff() || !ResolvesToRestored(SetupId))
	{
		bPresentingOutfitBuilding |= IsReadingPalettes();
		return RigidMesh;
	}
	const FFrameCustomizationIndexV1::FPartGfxV1* Swapped = CustomizationIndex.PartGfxByObject.Find(PresentingObjectId);
	const TArray<uint32>* SwapGfx = Swapped && Swapped->SetupId == SetupId ? &Swapped->Parts : nullptr;
	EnsureRestoredOutfits();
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
		const TMap<uint32, uint32>* Retarget = FindPresentingRetarget();
		// Painting a remastered creature's markings reads the outfit it follows (AcCreaturePilotMarkings.cpp), and the
		// editor's creature tools read any. Everyone else's is only drawn.
		const bool bKeepGeometry = GIsEditor || !bCreatureReplacementsLoaded || HasCreatureReplacement(SetupId);
		const auto FindOrBuild = [&]
		{
			return RestoredOutfits->FindOrBuild(SetupId, *Compose, *RigidMesh, PartGfx, *RuntimeContentCache, Outfit,
				bWornGarments, Retarget, PresentingPartTextureChanges, bKeepGeometry);
		};
		EAcRestoredOutfitResult Result = FindOrBuild();
		bPresentingAwaitedPieces |= RestoredOutfits->IsReadingPieces();
		while (RestoredOutfits->IsReadingInputs() && WaitForPresentingReads())
		{
			Result = FindOrBuild();
		}
		bPresentingReadsInputs = RestoredOutfits->IsReadingInputs();
		if (bPresentingReadsInputs && bPresentingUnseen && !bPresentingMayAwaitPalettes)
		{
			// It has waited as long as it may. Read now, as before #9434, rather than show the Classic body for a slow disk.
			AcCharacterReads::FinishAll();
			Result = FindOrBuild();
		}
		// An outfit already drawn has its colours.
		if ((!Outfit || Outfit != PresentingHeldOutfit) && IsReadingPalettes())
		{
			Result = EAcRestoredOutfitResult::Building;
			Outfit = nullptr;
		}
		else if (Result == EAcRestoredOutfitResult::Building && bPresentingUnseen && bPresentingAwaitedPieces &&
			!RestoredOutfits->IsReadingInputs() && RestoredOutfits->HasRoundedPiece(PartGfx))
		{
			// It has waited for the reads alone. A character whose pieces were still to be rounded when it came into view
			// shows its Classic body meanwhile, so it does not go on to wait for the outfit's build as well.
			Result = EAcRestoredOutfitResult::Pending;
		}
		bPresentingOutfitBuilding |= Result == EAcRestoredOutfitResult::Building;
		if (Result == EAcRestoredOutfitResult::Pending || Result == EAcRestoredOutfitResult::Building)
		{
			if (PresentingCellId != 0)
			{
				PendingRestoredLandblocks.Add(static_cast<uint16>(PresentingCellId >> 16));
			}
			// A change of clothes keeps the whole previous look until the new one is ready (#9280).
			if (PresentingHeldOutfit && PresentingHeldOutfit->GetSkeleton() == RigidMesh->GetSkeleton())
			{
				bPresentedHeldOutfit = true;
				return PresentingHeldOutfit;
			}
		}
		return Outfit != nullptr ? Outfit : RigidMesh;
	}
	bPresentingOutfitBuilding |= IsReadingPalettes();
	return RigidMesh;
}

void UAcCharacterPresentationDomain::EnsureRestoredOutfits()
{
	if (!RestoredOutfits)
	{
		RestoredOutfits = NewObject<UAcRestoredOutfits>(this);
		// TickDomain paces an existing instance; a new one takes this frame's hold pacing too (#8607).
		RestoredOutfits->SetHoldBuildPacing(TeleportGate && TeleportGate->IsHolding(),
			TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0);
	}
}

const TMap<uint32, uint32>* UAcCharacterPresentationDomain::FindPresentingRetarget() const
{
	// An object's texture set is unknown until this epoch has had a complete override frame: no piece then.
	static const TMap<uint32, uint32> NoOverrides;
	if (!CustomizationIndex.bRetargetKnown)
	{
		return nullptr;
	}
	const TMap<uint32, uint32>* Retarget = CustomizationIndex.RetargetByObject.Find(PresentingObjectId);
	return Retarget ? Retarget : &NoOverrides;
}

bool UAcCharacterPresentationDomain::WaitForPresentingReads()
{
	if (!bPresentingUnseen)
	{
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	if (ReadWaitFrame != GFrameCounter)
	{
		ReadWaitFrame = GFrameCounter;
		ReadWaitEndSeconds = Now + AcReadWaitSecondsPerFrame;
	}
	if (Now >= ReadWaitEndSeconds)
	{
		return false;
	}
	// Never by waiting on a read's task: that can run the read here, for as long as the disk takes.
	FPlatformProcess::Yield();
	return true;
}

void UAcCharacterPresentationDomain::PrefetchPresentingOutfit(uint32 SetupId)
{
	if (!RuntimeContentCache || !AcIsCreatureBody((PresentingObjectFlags & AC_OBJ_IS_CREATURE) != 0, PresentingWeenieClassId) ||
		AcRestoredCharactersReviewedOff() || !ResolvesToRestored(SetupId))
	{
		return;
	}
	EnsureRestoredOutfits();
	if (!RestoredOutfits->CoversSetup(SetupId))
	{
		return;
	}
	const FFrameCustomizationIndexV1::FPartGfxV1* Swapped = CustomizationIndex.PartGfxByObject.Find(PresentingObjectId);
	RestoredOutfits->Prefetch(SetupId,
		Swapped && Swapped->SetupId == SetupId ? TConstArrayView<uint32>(Swapped->Parts) : TConstArrayView<uint32>());
	ArePresentingPalettesRead({}, FAcCharacterTextureRemaps(FindPresentingRetarget(), PresentingPartTextureChanges));
}

bool UAcCharacterPresentationDomain::ArePresentingPalettesRead(
	TConstArrayView<FAcRuntimePaletteIndexMap> IndexMaps, const FAcCharacterTextureRemaps& Remaps)
{
	TArray<uint32, TInlineAllocator<64>> Textures;
	Remaps.ForEach([&Textures](int32 Part, uint32 Source, uint32 Target)
	{
		if (Source != 0)
		{
			Textures.Add(Target);
		}
	});
	TArray<uint32, TInlineAllocator<32>> Palettes;
	for (const FAcRuntimePaletteIndexMap& Map : IndexMaps)
	{
		Palettes.Add(Map.BasePaletteId);
	}
	return RuntimeContentCache->PreparePaletteRecords(Textures, Palettes);
}

void UAcCharacterPresentationDomain::HideCharactersAwaitingOutfits(const FAcCoherentPresentationFrameV1& Presentation)
{
	TSet<uint32> Awaiting;
	for (const TPair<uint32, FAcActorMirrorState>& Entry : PresentationStates)
	{
		if (Entry.Value.OutfitAwaitedSinceSeconds != 0.0)
		{
			Awaiting.Add(Entry.Key);
		}
	}
	if (Awaiting.IsEmpty() && HiddenForOutfit.IsEmpty())
	{
		return;
	}
	// What it holds waits with it: a sword must not hang in the air where its bearer is about to stand.
	for (const FAcObjectAttachmentV1& Attachment : Presentation.Attachments)
	{
		if (Awaiting.Contains(Attachment.ParentId))
		{
			Awaiting.Add(Attachment.ObjectId);
		}
	}
	for (auto It = HiddenForOutfit.CreateIterator(); It; ++It)
	{
		// A corpse that got its outfit while the creature still lies dying waits for that, as the mirror would hold it.
		if (!Awaiting.Contains(*It) && !Mirror->IsCorpseHeldForDeath(Presentation, *It))
		{
			Mirror->ShowMirroredActor(*It);
			It.RemoveCurrent();
		}
	}
	for (const uint32 ObjectId : Awaiting)
	{
		// An actor something else hides stays that owner's to show.
		if (AActor* Actor = Mirror->FindMirroredActor(ObjectId); Actor && !Actor->IsHidden())
		{
			Actor->SetActorHiddenInGame(true);
			HiddenForOutfit.Add(ObjectId);
		}
	}
}

void UAcCharacterPresentationDomain::PrewarmWornGarments()
{
	// Out of the world (character select), so the first Enter World's outfits do not read the garments on the game
	// thread in portal space (#8607). Only Characters Remastered wears them.
	if (CurrentCharactersRequest() != static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered) ||
		AcRestoredCharactersReviewedOff())
	{
		return;
	}
	if (!RestoredOutfits)
	{
		RestoredOutfits = NewObject<UAcRestoredOutfits>(this);
	}
	RestoredOutfits->PrewarmWornGarments();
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
