#include "AcCreaturePilotConsole.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCreaturePilotComponent.h"
#include "AcCreaturePilotOwnedParts.h"
#include "AcCreaturePilotRegistration.h"
#include "AcCreaturePilotSetComponent.h"
#include "AcCreatureVariantTint.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "AcPresentationFrameDomain.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

EAcCreaturePilotTarget AcClassifyCreaturePilotTarget(const FAcCoherentPresentationFrameV1* Frame, uint32 ObjectId,
	const AActor* Mirrored)
{
	if (!Frame || !Frame->bCoherent || !Frame->bInWorld) { return EAcCreaturePilotTarget::WorldNotStreamed; }
	if (!Frame->FindObject(ObjectId)) { return EAcCreaturePilotTarget::NotInFrame; }
	if (!Mirrored) { return EAcCreaturePilotTarget::NotMirrored; }
	const ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(Mirrored);
	if (!Skeletal) { return EAcCreaturePilotTarget::NotSkeletal; }
	const USkeletalMeshComponent* Driver = Skeletal->GetSkeletalMeshComponent();
	if (!Driver || !Driver->GetSkeletalMeshAsset()) { return EAcCreaturePilotTarget::MeshNotBuilt; }
	return EAcCreaturePilotTarget::Ready;
}

#if !UE_BUILD_SHIPPING
// Every outcome is one AC_CREATURE_PILOT line on the command's output, so a script driving the
// editor console (MCP ExecConsole returns that output) can tell what happened. A refusal is an
// error line: "refused object=0x... reason=<token> retry=<0|1>: <why>". retry=1 means the target
// may not have streamed in yet, so reissuing may succeed; not_in_frame also covers a wrong or gone
// id, so a script bounds its retries. retry=0 will not change by waiting (#4385).

static void RefuseCreaturePilot(FOutputDevice& Output, uint32 ObjectId, const TCHAR* Reason, bool bRetry, const FString& Why)
{
	Output.Log(ELogVerbosity::Error, FString::Printf(TEXT("AC_CREATURE_PILOT refused object=0x%08X reason=%s retry=%d: %s"),
		ObjectId, Reason, bRetry ? 1 : 0, *Why));
}

static void RefuseCreaturePilotTarget(FOutputDevice& Output, uint32 ObjectId, EAcCreaturePilotTarget Target)
{
	switch (Target)
	{
	case EAcCreaturePilotTarget::WorldNotStreamed:
		RefuseCreaturePilot(Output, ObjectId, TEXT("world_not_streamed"), true,
			TEXT("the presentation world is not in-world yet; retry once PIE has streamed the world"));
		return;
	case EAcCreaturePilotTarget::NotInFrame:
		// The frame is the client's current object walk, so a target still streaming in looks the
		// same as a wrong or gone id; a script retrying this should bound its attempts.
		RefuseCreaturePilot(Output, ObjectId, TEXT("not_in_frame"), true,
			TEXT("the current frame has no such object (not streamed in yet, gone, or a wrong id)"));
		return;
	case EAcCreaturePilotTarget::NotMirrored:
		RefuseCreaturePilot(Output, ObjectId, TEXT("not_mirrored"), true,
			TEXT("the object is not mirrored yet; retry once it has streamed in"));
		return;
	case EAcCreaturePilotTarget::NotSkeletal:
		RefuseCreaturePilot(Output, ObjectId, TEXT("not_skeletal"), false,
			TEXT("the object is not drawn as a skeletal creature"));
		return;
	case EAcCreaturePilotTarget::MeshNotBuilt:
		RefuseCreaturePilot(Output, ObjectId, TEXT("mesh_not_built"), true,
			TEXT("the creature's Local runtime mesh is not built yet; retry in a moment"));
		return;
	case EAcCreaturePilotTarget::Ready:
		return;
	}
}

static TWeakObjectPtr<AActor> GActiveCreaturePilot;

// Each audition loads its own payload (uncompressed 4K maps and a runtime mesh). Collect the
// replaced one on the next tick rather than at the periodic GC, or a run of reloads holds
// every copy in video memory at once (#4390).
static bool DestroyActiveCreaturePilot()
{
	if (!GActiveCreaturePilot.IsValid()) { return false; }
	GActiveCreaturePilot->Destroy();
	GActiveCreaturePilot.Reset();
	if (GEngine) { GEngine->ForceGarbageCollection(true); }
	return true;
}

static uint32 ParseCreaturePilotObjectId(const FString& Text)
{
	TCHAR* End = nullptr;
	const uint64 Id = FCString::Strtoui64(*Text, &End, 0);
	return End && *End == 0 && Id <= MAX_uint32 ? static_cast<uint32>(Id) : 0;
}

// Measure the template the art was painted against over each region's palette ranges; the
// regions' reach, authored colours and ranges come from the payload's palette.json.
static void RunCreaturePilotPalette(const TArray<FString>& Args, UWorld& World, FOutputDevice& Output)
{
	const uint32 ObjectId = Args.Num() == 3 ? ParseCreaturePilotObjectId(Args[1]) : 0;
	if (!ObjectId)
	{
		Output.Log(ELogVerbosity::Error, TEXT("Usage: ac.CreaturePilot palette <object id> <directory>"));
		return;
	}
	const UAcBridgeSubsystem* Bridge = World.GetSubsystem<UAcBridgeSubsystem>();
	const UAcCharacterPresentationDomain* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	TOptional<FAcCreaturePilotPalette> Existing;
	FString Error;
	if (!AcLoadCreaturePilotPalette(Args[2],Existing,Error) || !Existing.IsSet())
	{
		Output.Log(ELogVerbosity::Error, FString::Printf(TEXT("AC_CREATURE_PILOT palette: %s"),
			Error.IsEmpty() ? TEXT("the directory needs a palette.json with region ranges") : *Error));
		return;
	}
	FAcCreaturePilotPalette Palette = Existing.GetValue();
	// Measure as the payload is tinted: a range only its owned parts paint reads their live palette.
	FAcCreaturePilotOwnedParts Owned;
	TArray<int32> OwnedParts;
	if (AcLoadCreaturePilotOwnedParts(Args[2],Owned,Error))
	{
		Owned.GfxByPart.GetKeys(OwnedParts);
	}
	FString References;
	for (int32 Region = 0; Region <= FAcCreaturePilotPalette::RegionCount; ++Region)
	{
		// The eyes' tint comes after the mask's regions.
		const bool bEyes = Region == FAcCreaturePilotPalette::RegionCount;
		const TCHAR* Name = bEyes ? TEXT("eyes") : AcCreaturePilotTintRegionName(Region);
		FAcCreaturePilotTintRegion& Target = bEyes ? Palette.Eyes : Palette.Regions[Region];
		if (Target.Ranges.IsEmpty()) { continue; }
		const TOptional<FLinearColor> Live = Characters ? Characters->FindRuntimeColorMean(ObjectId,Target.Ranges,OwnedParts) : TOptional<FLinearColor>();
		if (!Live.IsSet())
		{
			Output.Log(ELogVerbosity::Error, FString::Printf(TEXT("AC_CREATURE_PILOT palette: 0x%08X has no measured Local colour in the %s ranges"),
				ObjectId,Name));
			return;
		}
		Target.Reference = FLinearColor(FMath::Clamp(Live->R,0.0001f,1.0f),FMath::Clamp(Live->G,0.0001f,1.0f),FMath::Clamp(Live->B,0.0001f,1.0f));
		References += FString::Printf(TEXT(" %s=(%.4f, %.4f, %.4f)"),
			Name,Target.Reference.R,Target.Reference.G,Target.Reference.B);
	}
	const FString Path = FPaths::Combine(Args[2],TEXT("palette.json"));
	if (!FFileHelper::SaveStringToFile(AcWriteCreaturePilotPalette(Palette),*Path))
	{
		Output.Log(ELogVerbosity::Error, FString::Printf(TEXT("AC_CREATURE_PILOT palette: cannot write %s"),*Path));
		return;
	}
	Output.Logf(TEXT("AC_CREATURE_PILOT palette object=0x%08X ->%s %s"),ObjectId,*References,*Path);
}

static void RunCreaturePilot(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (!Bridge)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CREATURE_PILOT requires a bridge world (start PIE)."));
		return;
	}
	if (!Args.IsEmpty() && Args[0] == TEXT("off"))
	{
		Output.Logf(TEXT("AC_CREATURE_PILOT off%s"), DestroyActiveCreaturePilot() ? TEXT("") : TEXT(" (no audition was active)"));
		return;
	}
	if (!Args.IsEmpty() && Args[0] == TEXT("palette"))
	{
		RunCreaturePilotPalette(Args, *World, Output);
		return;
	}
	const bool bSetup = !Args.IsEmpty() && Args[0] == TEXT("setup");
	const int32 FirstArg = bSetup ? 1 : 0;
	const uint32 ObjectId = Args.Num() == FirstArg+2 ? ParseCreaturePilotObjectId(Args[FirstArg]) : 0;
	if (!ObjectId)
	{
		Output.Log(ELogVerbosity::Error, TEXT("Usage: ac.CreaturePilot [setup] <object id> <authored intake directory> | off | palette <object id> <directory>"));
		return;
	}
	const FString& Directory = Args[FirstArg+1];
	const UAcPresentationFrameDomain* Presentation = Bridge->GetDomain<UAcPresentationFrameDomain>();
	UAcObjectMirror* Mirror = Bridge->GetDomain<UAcObjectMirror>();
	const auto Frame = Presentation ? Presentation->GetPresentationFrame() : nullptr;
	AActor* Mirrored = Mirror ? Mirror->FindMirroredActor(ObjectId) : nullptr;
	const EAcCreaturePilotTarget Target = AcClassifyCreaturePilotTarget(Frame.Get(), ObjectId, Mirrored);
	if (Target != EAcCreaturePilotTarget::Ready)
	{
		RefuseCreaturePilotTarget(Output, ObjectId, Target);
		return;
	}
	ASkeletalMeshActor* Actor = CastChecked<ASkeletalMeshActor>(Mirrored);
	const uint32 SetupId = Frame->FindObject(ObjectId)->Object.setup_id;
	const auto* Characters = Bridge->GetDomain<UAcCharacterPresentationDomain>();
	if (Characters && Characters->HasCreatureReplacement(SetupId))
	{
		RefuseCreaturePilot(Output, ObjectId, TEXT("registered"), false, FString::Printf(
			TEXT("setup 0x%08X already has a persistent registration; edit Saved/CreaturePilot/registrations.json and restart PIE"), SetupId));
		return;
	}
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	AActor* PilotHost = World->SpawnActor<AActor>(Spawn);
	if (!PilotHost)
	{
		RefuseCreaturePilot(Output, ObjectId, TEXT("spawn_failed"), false, TEXT("cannot spawn the audition host"));
		return;
	}
	FString Error;
	UActorComponent* Prepared = nullptr;
	if (bSetup)
	{
		auto* Set = NewObject<UAcCreaturePilotSetComponent>(PilotHost,NAME_None,RF_Transient);
		if (Set->Initialize(ObjectId,Directory,Error)) { Prepared = Set; }
	}
	else
	{
		auto* Pilot = NewObject<UAcCreaturePilotComponent>(PilotHost,NAME_None,RF_Transient);
		PilotHost->SetRootComponent(Pilot);
		if (Pilot->InitializePilot(*Actor->GetSkeletalMeshComponent(),ObjectId,Directory,Error)) { Prepared = Pilot; }
	}
	if (!Prepared)
	{
		// A refused binding may already have loaded the payload; release it the same way.
		PilotHost->Destroy();
		if (GEngine) { GEngine->ForceGarbageCollection(true); }
		RefuseCreaturePilot(Output, ObjectId, TEXT("bind_failed"), false, Error);
		return;
	}
	DestroyActiveCreaturePilot();
	Prepared->RegisterComponent();
	GActiveCreaturePilot = PilotHost;
	Output.Logf(TEXT("AC_CREATURE_PILOT attached object=0x%08X setup=0x%08X mode=%s scale=%.3f"), ObjectId, SetupId,
		bSetup ? TEXT("setup") : TEXT("single"), Actor->GetActorScale3D().X);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GCreaturePilotCommand(
	TEXT("ac.CreaturePilot"),
	TEXT("Local test: ac.CreaturePilot [setup] <object id> <authored intake directory>, or off. setup includes all matching instances and corpses. ")
		TEXT("ac.CreaturePilot palette <object id> <directory> records that Local creature's colour as the payload's tint reference. ")
		TEXT("Prints one AC_CREATURE_PILOT line; a refusal with retry=1 may succeed when reissued (the target may still be streaming in), so retry a bounded number of times."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCreaturePilot));
#endif
