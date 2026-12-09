#include "AcCreaturePilotRegistration.h"
#include "AcBridgeReader.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCreatureAppearance.h"
#include "AcCreaturePilotMeshBin.h"
#include "AcCreaturePilotSetComponent.h"
#include "ac_bridge_protocol.h"
#include "Algo/AllOf.h"
#include "Misc/Crc.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "MattekarRenditionSubsystem.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "AcCharacterLod.h"
#include "AcCharacterLodDomain.h"
#include "AcCreaturePilotPayloadLoads.h"
#include "AcVideoMemory.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarCreaturePayloadNearBudget(
	TEXT("ac.CreaturePayload.NearBudgetMB"),
	-1,
	TEXT("Megabytes remastered creature payloads may hold Near together before the least prominent go Far (ADR 0057); ")
	TEXT("-1 (default) the Character Detail tier's. The video memory headroom caps it either way."),
	ECVF_Default);

bool AcReadCreaturePilotRegistrations(const FString& Json, TMap<uint64,FAcCreaturePilotRegistration>& Out, FString& Error)
{
	Out.Reset();
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	double Version = 0;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root) || !Root ||
		!Root->HasTypedField<EJson::Number>(TEXT("version")) ||
		!Root->TryGetNumberField(TEXT("version"),Version) || Version < 1 || Version > 5 || Version != FMath::FloorToDouble(Version) ||
		!Root->TryGetArrayField(TEXT("replacements"),Rows) || Root->Values.Num() != 2)
	{ Error = TEXT("expected version 1 to 5 and a replacements array"); return false; }
	TMap<uint64,FAcCreaturePilotRegistration> Parsed;
	for (const auto& Value : *Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FString Setup, Directory;
		if (!Value || !Value->TryGetObject(Row) || !Row || !Row->IsValid())
		{ Error = TEXT("each replacement must be an object"); return false; }
		const bool bSetupRow = Version == 1 || (Version == 5 && !(*Row)->HasField(TEXT("weenie_class_id")));
		const bool bStaysLocal = Version == 5 && !bSetupRow && (*Row)->HasTypedField<EJson::Null>(TEXT("directory"));
		const int32 Fields = bSetupRow ? 2 : Version >= 4 ? 4 + ((*Row)->HasField(TEXT("corpse_scale")) ? 1 : 0)
			: static_cast<int32>(Version) + 1;
		if (!(*Row)->TryGetStringField(TEXT("setup_id"),Setup) ||
			(!bStaysLocal && (!(*Row)->TryGetStringField(TEXT("directory"),Directory) || Directory.TrimStartAndEnd().IsEmpty())) ||
			(*Row)->Values.Num() != Fields)
		{ Error = TEXT("each replacement needs setup_id and directory strings"); return false; }
		if (Setup.Len() != 10 || !Setup.StartsWith(TEXT("0x")))
		{ Error = TEXT("setup_id must be 0x followed by eight hex digits"); return false; }
		for (int32 Index = 2; Index < Setup.Len(); ++Index)
		{
			if (!FChar::IsHexDigit(Setup[Index]))
			{ Error = TEXT("invalid setup_id hex digit"); return false; }
		}
		const uint32 Id = static_cast<uint32>(FCString::Strtoui64(*Setup,nullptr,16));
		double Class = 0;
		if (Version >= 2 && !bSetupRow && (!(*Row)->HasTypedField<EJson::Number>(TEXT("weenie_class_id")) ||
			!(*Row)->TryGetNumberField(TEXT("weenie_class_id"),Class) ||
			!FMath::IsFinite(Class) || Class < 1 || Class > MAX_uint32 || Class != FMath::FloorToDouble(Class) ||
			Class == AcCorpseWeenieClassId))
		{ Error = TEXT("versions 2+ require a positive uint32 creature weenie_class_id"); return false; }
		const uint64 Key = AcCreaturePilotRegistrationKey(Id,static_cast<uint32>(Class));
		if ((Id >> 24) != 2 || Parsed.Contains(Key))
		{ Error = TEXT("expected unique setup/template selectors (setup 0x02xxxxxx)"); return false; }
		FAcCreaturePilotRegistration Registration{Directory,{},{},bStaysLocal};
		if (Version >= 4 && !bSetupRow && (*Row)->HasField(TEXT("corpse_scale")))
		{
			double Scale = 0;
			if (!(*Row)->HasTypedField<EJson::Number>(TEXT("corpse_scale")) ||
				!(*Row)->TryGetNumberField(TEXT("corpse_scale"),Scale) ||
				!FMath::IsFinite(Scale) || Scale <= 0 || Scale > MAX_flt || static_cast<float>(Scale) <= 0)
			{ Error = TEXT("corpse_scale must be a positive finite float32"); return false; }
			Registration.CorpseScale = static_cast<float>(Scale);
		}
		if (Version >= 3 && !bSetupRow)
		{
			// The row records the corpse's own appearance and scale (not always the living
			// creature's). An unqualified legacy row overlaps every scale; qualified rows must
			// not share a scale.
			FString Appearance;
			if (!(*Row)->TryGetStringField(TEXT("corpse_appearance"),Appearance) ||
				Appearance.Len() != FSHAHash::GetStringLen() ||
				!Algo::AllOf(Appearance,[](TCHAR C) { return FChar::IsDigit(C) || (C >= TEXT('a') && C <= TEXT('f')); }))
			{ Error = TEXT("versions 3+ require a 40-digit lowercase hex corpse_appearance"); return false; }
			FSHAHash Hash;
			Hash.FromString(Appearance);
			Registration.CorpseAppearance = Hash;
			for (const auto& Existing : Parsed)
			{
				const auto& Owner = Existing.Value;
				// Templates in one retail look share an appearance; that is only ambiguous when
				// their corpses would draw different payloads. Two Local rows draw the same (none).
				const bool bSamePayload = (Owner.bStaysLocal && Registration.bStaysLocal) ||
					(!Owner.bStaysLocal && !Registration.bStaysLocal &&
					Owner.Directory == Registration.Directory && Owner.CorpseScale == Registration.CorpseScale);
				if (static_cast<uint32>(Existing.Key) == Id && Owner.CorpseAppearance.IsSet() &&
					Owner.CorpseAppearance == Registration.CorpseAppearance && !bSamePayload &&
					(!Owner.CorpseScale.IsSet() || !Registration.CorpseScale.IsSet() || Owner.CorpseScale == Registration.CorpseScale))
				{ Error = TEXT("two templates on one setup share a corpse appearance and scale but not a payload"); return false; }
			}
		}
		Parsed.Add(Key,MoveTemp(Registration));
	}
	for (const auto& Entry : Parsed)
	{
		if (Entry.Value.bStaysLocal && !Parsed.Contains(AcCreaturePilotRegistrationKey(static_cast<uint32>(Entry.Key),0)))
		{ Error = TEXT("a Local exception needs a setup row on the same setup"); return false; }
	}
	Out = MoveTemp(Parsed);
	return true;
}

TArray<FAcCreaturePilotException> AcCreaturePilotSetupExceptions(const TMap<uint64,FAcCreaturePilotRegistration>& Registrations,
	uint32 SetupId)
{
	TArray<FAcCreaturePilotException> Exceptions;
	for (const auto& Entry : Registrations)
	{
		const uint32 ClassId = static_cast<uint32>(Entry.Key >> 32);
		if (static_cast<uint32>(Entry.Key) == SetupId && ClassId != 0)
		{ Exceptions.Add({ClassId,Entry.Value.CorpseAppearance,Entry.Value.CorpseScale}); }
	}
	return Exceptions;
}

bool AcCreaturePilotClaimsCorpses(const TMap<uint64,FAcCreaturePilotRegistration>& Registrations, uint64 Key)
{
	const FAcCreaturePilotRegistration* Row = Registrations.Find(Key);
	if (!Row || !Row->CorpseAppearance.IsSet()) { return false; }
	const uint32 SetupId = static_cast<uint32>(Key);
	const uint32 ClassId = static_cast<uint32>(Key >> 32);
	for (const auto& Entry : Registrations)
	{
		const uint32 OtherClassId = static_cast<uint32>(Entry.Key >> 32);
		if (static_cast<uint32>(Entry.Key) == SetupId && OtherClassId != 0 && OtherClassId < ClassId &&
			Entry.Value.CorpseAppearance == Row->CorpseAppearance && Entry.Value.CorpseScale == Row->CorpseScale)
		{ return false; }
	}
	return true;
}

void AcMergeCreaturePilotRegistrations(TMap<uint64,FAcCreaturePilotRegistration>& Existing,
	const TMap<uint64,FAcCreaturePilotRegistration>& Incoming)
{
	// A local setup group replaces that whole promoted group, keeping a setup row and
	// its exceptions together. Include every desired sibling.
	TSet<uint32> Setups;
	for (const auto& Entry : Incoming) { Setups.Add(static_cast<uint32>(Entry.Key)); }
	for (auto It = Existing.CreateIterator(); It; ++It)
	{ if (Setups.Contains(static_cast<uint32>(It.Key()))) { It.RemoveCurrent(); } }
	for (const auto& Entry : Incoming) { Existing.Add(Entry.Key,Entry.Value); }
}

bool AcCreaturePilotRemastered(const FMattekarRenditionStatusSnapshot& Status)
{
	// Bootstrap only. After startup, the CharacterPresentation participant owns
	// this value at its commit fence, preserving the old choice during prepare/abort.
	if ((Status.State != EMattekarRenditionTransitionState::Idle &&
		Status.State != EMattekarRenditionTransitionState::Committed) ||
		Status.RequestedGeneration != Status.CommittedGeneration) { return false; }
	for (const auto& Family : Status.Families)
	{
		if (Family.Family == EMattekarRenditionFamily::Characters)
		{ return Family.Requested == EMattekarRenditionChoiceV1::Remastered; }
	}
	return false;
}

bool AcCreaturePilotRemastered(const UWorld* World)
{
	const auto* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const auto* Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	return Characters && Characters->IsCreatureReplacementRemastered();
}

bool UAcCharacterPresentationDomain::HasCreatureReplacement(uint32 SetupId) const
{
	for (const auto& Entry : CreatureReplacements)
	{ if (static_cast<uint32>(Entry.Key) == SetupId && Entry.Value.IsValid()) { return true; } }
	return false;
}

void UAcCharacterPresentationDomain::LoadCreatureReplacements()
{
	bCreatureReplacementsLoaded = true;
	if (!bCreatureRenditionCommitted && RenditionSubsystem)
	{ bCreatureReplacementRemastered = AcCreaturePilotRemastered(RenditionSubsystem->GetStatusSnapshotRef()); }
	const FString AuthoredRoot = FPaths::Combine(FPaths::ProjectContentDir(),TEXT("Mattekar/CreaturePayloads"));
	TMap<uint64,FAcCreaturePilotRegistration> Registrations;
	FString Error;
	auto Read = [&Registrations](const FString& Path, const FString& Root, bool bLocal)
	{
		if (!FPaths::FileExists(Path)) { return; }
		FString Json, ReadError;
		TMap<uint64,FAcCreaturePilotRegistration> Parsed;
		if (!FFileHelper::LoadFileToString(Json,*Path) || !AcReadCreaturePilotRegistrations(Json,Parsed,ReadError))
		{ UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT registration rejected: %s"),*ReadError); return; }
		for (auto& Entry : Parsed)
		{
			// Promoted registrations are directory names within the authored payload
			// root. Only explicit developer overrides can reference local paths.
			FString& Directory = Entry.Value.Directory;
			if (!bLocal && (Directory.Contains(TEXT("/")) || Directory.Contains(TEXT("\\")) ||
				Directory.Contains(TEXT(":")) || Directory == TEXT(".") || Directory.Contains(TEXT(".."))))
			{ UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT promoted directory must be a simple name")); return; }
			Directory = FPaths::IsRelative(Directory) ? FPaths::ConvertRelativePathToFull(Root,Directory) : Directory;
		}
		AcMergeCreaturePilotRegistrations(Registrations,Parsed);
	};
	Read(FPaths::Combine(AuthoredRoot,TEXT("registrations.json")),AuthoredRoot,false);
#if !UE_BUILD_SHIPPING
	Read(FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("CreaturePilot/registrations.json")),FPaths::ProjectDir(),true);
#endif
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World) { return; }
	// Templates of one look name one payload directory; each directory loads once (#4390), and only when a creature
	// it draws first appears (#4776): loading every payload here held the first frame for most of a minute and kept
	// every creature's maps in video memory whether or not one was near.
	CreaturePayloads = MakeShared<FAcCreaturePilotPayloadLoads>();
	for (const auto& Entry : Registrations)
	{
		const FAcCreaturePilotRegistration& Registration = Entry.Value;
		if (Registration.bStaysLocal) { continue; }
		// A row naming a payload that does not ship is reported now, as when payloads loaded here; one that ships but
		// does not load reports at first sight.
		// A game build ships the baked mesh.bin alone (ADR 0057); the editor reads mesh.json when it is not baked.
		if (!FPaths::FileExists(FPaths::Combine(Registration.Directory,AcCreaturePilotMeshBin::FileName)) &&
			!FPaths::FileExists(FPaths::Combine(Registration.Directory,TEXT("mesh.json"))))
		{
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT registration setup=0x%08X template=%u unavailable: no mesh.bin or mesh.json in %s"),
				static_cast<uint32>(Entry.Key),static_cast<uint32>(Entry.Key >> 32),*Registration.Directory);
			continue;
		}
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags |= RF_Transient;
		AActor* Host = World->SpawnActor<AActor>(Spawn);
		if (!Host) { continue; }
		auto* Set = NewObject<UAcCreaturePilotSetComponent>(Host,NAME_None,RF_Transient);
		const uint32 SetupId = static_cast<uint32>(Entry.Key);
		const uint32 ClassId = static_cast<uint32>(Entry.Key >> 32);
		// One row claims the corpses of templates that share a look and a payload.
		const FSHAHash* CorpseAppearance = AcCreaturePilotClaimsCorpses(Registrations,Entry.Key)
			? Registration.CorpseAppearance.GetPtrOrNull() : nullptr;
		const TArray<FAcCreaturePilotException> Exceptions = ClassId == 0
			? AcCreaturePilotSetupExceptions(Registrations,SetupId) : TArray<FAcCreaturePilotException>();
		if (!Set->InitializeSetup(SetupId,Registration.Directory,CreaturePayloads.ToSharedRef(),Error,ClassId,CorpseAppearance,
			Registration.CorpseScale,Exceptions))
		{
			UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT registration setup=0x%08X template=%u unavailable: %s"),SetupId,ClassId,*Error);
			Set->DestroyComponent(); Host->Destroy(); continue;
		}
		Host->AddInstanceComponent(Set);
		Set->RegisterComponent();
		CreatureReplacements.Add(Entry.Key,Host);
		UE_LOG(LogAcCharacter,Verbose,TEXT("AC_CREATURE_PILOT registered setup=0x%08X template=%u corpse=%s exceptions=%d (Remastered only; loads on first sight)"),
			SetupId,ClassId,CorpseAppearance ? *CorpseAppearance->ToString() : ClassId ? TEXT("none") : TEXT("setup"),Exceptions.Num());
		if (ClassId != 0 && !Registration.CorpseAppearance.IsSet())
		{ UE_LOG(LogAcCharacter,Warning,TEXT("AC_CREATURE_PILOT setup=0x%08X template=%u has no corpse_appearance; its corpses keep Local presentation (register it in catalog v3)"),SetupId,ClassId); }
	}
}

void UAcCharacterPresentationDomain::RefreshCorpseAppearances(const AcBridgeFrame& Frame,
	const FAcCoherentPresentationFrameV1& Presentation)
{
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const FAcNativeOriginalViewFrame* NativeFrame = Presentation.bNativeSource && Reader
		? Reader->ReadNativePresentation(Frame.header.frame_index) : nullptr;
	TMap<uint32,FCorpseAppearanceV1> Next;
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Presentation.Objects)
	{
		const AcObject& Object = Published.Object;
		if (Object.weenie_class_id != AcCorpseWeenieClassId || Object.cell_id == 0 ||
			!HasCreatureReplacement(Object.setup_id)) { continue; }
		const FCorpseAppearanceV1* Last = CorpseAppearances.Find(Object.object_id);
		if (Last && Last->ObjectEpoch != Published.ObjectEpoch) { Last = nullptr; }
		FAcCreatureAppearanceInput Input;
		if ((Presentation.bNativeSource && !NativeFrame) ||
			!AcGatherCreatureAppearance(Frame,Object.object_id,Input,NativeFrame))
		{
			// An incomplete frame cannot describe the corpse. Keep the last complete identity
			// of this same object lifetime, or wait.
			if (Last) { Next.Add(Object.object_id,*Last); }
			continue;
		}
		uint32 Key = FCrc::MemCrc32(Input.Textures.GetData(),Input.Textures.Num() * Input.Textures.GetTypeSize());
		Key = FCrc::MemCrc32(Input.PartSwaps.GetData(),Input.PartSwaps.Num() * Input.PartSwaps.GetTypeSize(),Key);
		for (const FAcCreatureAppearanceInput::FPalette& Palette : Input.Palettes)
		{
			const uint32 Summary[3] = {Palette.PartIndex,Palette.BaseDid,
				CustomizationIndex.PalHashes.IsValidIndex(Palette.PaletteIndex) ? CustomizationIndex.PalHashes[Palette.PaletteIndex]
					: FCrc::MemCrc32(Palette.Colors.GetData(),Palette.Colors.Num() * sizeof(uint32))};
			Key = FCrc::MemCrc32(Summary,sizeof(Summary),Key);
		}
		if (Last && Last->Key == Key) { Next.Add(Object.object_id,*Last); continue; }
		Next.Add(Object.object_id,{Published.ObjectEpoch,Key,AcHashCreatureAppearance(MoveTemp(Input))});
	}
	CorpseAppearances = MoveTemp(Next);
}

void UAcCharacterPresentationDomain::UpdateCreaturePayloads()
{
	if (!CreaturePayloads) { return; }
	const double Now = FPlatformTime::Seconds();
	// A creature that left before its payload was built stops asking; its read goes on the same window as a
	// registration's loaded payload.
	CreaturePayloads->DropUnrequestedReads(Now,UAcCreaturePilotSetComponent::ReleaseSeconds);
	// ADR 0057 phase 3: the Near budget, the Character Detail tier's capped by the video memory headroom (#4679).
	const UAcCharacterLodDomain* Lod = Subsystem ? Subsystem->GetDomain<UAcCharacterLodDomain>() : nullptr;
	int64 TierBytes = AcCharacterLod::TierFor(Lod ? Lod->GetCharacterDetail() : EAcCharacterDetail::High).NearPayloadBytes;
	if (const int32 Megabytes = CVarCreaturePayloadNearBudget.GetValueOnGameThread(); Megabytes >= 0)
	{
		TierBytes = static_cast<int64>(Megabytes) << 20;
	}
	CreaturePayloads->Update(Now,AcCreaturePilotPayload::NearBudgetBytes(TierBytes,AcVideoMemory::Read(),
		CreaturePayloads->ResidentNearBytes()));
}

void UAcCharacterPresentationDomain::ClearCreatureReplacements()
{
	for (const auto& Entry : CreatureReplacements)
	{ if (Entry.Value.IsValid()) { Entry.Value->Destroy(); } }
	CreatureReplacements.Reset();
	bCreatureReplacementsLoaded = false;
}
