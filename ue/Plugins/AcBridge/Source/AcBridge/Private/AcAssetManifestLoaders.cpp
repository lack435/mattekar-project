#include "AcAssetManifestLoaders.h"
#include "AcParticleProgramLoader.h"

#include "AcAssetLibraryUtilities.h" // AcAssetLibraryPrivate::ParseEmitterSpec
#include "AcBridgeLog.h"
#include "Util/AcManifest.h" // AcUtil::AcAuthoredManifestPath, LoadBoundedJsonText, AcLooseArtifactPath
#include "Async/Async.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Engine/Texture.h"

void AcAssetLibraryPrivate::LoadSetupLightManifest(TMap<uint32, TArray<FAcLight>>& OutSetupLightDefs)
{
	const FString Path = AcUtil::AcClassicRuntimeManifestPath(TEXT("setup_lights.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcAssets, Error, TEXT("no setup lights at %s; authored local lighting is unavailable"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
	const TSharedPtr<FJsonObject>* Setups = nullptr;
	if (!FJsonSerializer::Deserialize(R, Root) || !Root.IsValid() || !Root->TryGetObjectField(TEXT("setups"), Setups))
	{
		UE_LOG(LogAcAssets, Warning, TEXT("failed to parse setup lights %s (no 'setups')"), *Path);
		return;
	}
	double SchemaVersion = 0.0;
	if (!Root->TryGetNumberField(TEXT("schema_version"), SchemaVersion) || SchemaVersion != 2.0)
	{
		UE_LOG(LogAcAssets, Error,
			TEXT("setup lights %s is not schema v2; re-export assets (type and orientation are required)"), *Path);
		return;
	}

	TMap<uint32, TArray<FAcLight>> Parsed;
	bool bManifestValid = true;
	int32 Total = 0;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : (*Setups)->Values)
	{
		FString Key = Pair.Key; Key.RemoveFromStart(TEXT("0x"));
		const uint32 SetupId = static_cast<uint32>(FCString::Strtoui64(*Key, nullptr, 16));
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (SetupId == 0 || !Pair.Value->TryGetArray(Arr))
		{
			bManifestValid = false;
			break;
		}
		TArray<FAcLight> Lights;
		for (const TSharedPtr<FJsonValue>& LV : *Arr)
		{
			const TSharedPtr<FJsonObject>* LO = nullptr;
			if (!LV->TryGetObject(LO)) { bManifestValid = false; break; }
			const TArray<TSharedPtr<FJsonValue>>* P = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Q = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* C = nullptr;
			if (!(*LO)->TryGetArrayField(TEXT("pos"), P) || P->Num() != 3 ||
				!(*LO)->TryGetArrayField(TEXT("orientation"), Q) || Q->Num() != 4 ||
				!(*LO)->TryGetArrayField(TEXT("color"), C) || C->Num() != 3)
			{
				bManifestValid = false;
				break;
			}
			double TypeValue = -1.0, Intensity = 0.0, Falloff = 0.0, Cone = 0.0;
			if (!(*LO)->TryGetNumberField(TEXT("type"), TypeValue) ||
				!(*LO)->TryGetNumberField(TEXT("intensity"), Intensity) ||
				!(*LO)->TryGetNumberField(TEXT("falloff"), Falloff) ||
				!(*LO)->TryGetNumberField(TEXT("cone"), Cone))
			{
				bManifestValid = false;
				break;
			}
			const int32 Type = static_cast<int32>(TypeValue);
			const bool bFinite = FMath::IsFinite(TypeValue) && FMath::IsFinite(Intensity) &&
				FMath::IsFinite(Falloff) && FMath::IsFinite(Cone) &&
				FMath::IsFinite((*P)[0]->AsNumber()) && FMath::IsFinite((*P)[1]->AsNumber()) &&
				FMath::IsFinite((*P)[2]->AsNumber()) && FMath::IsFinite((*Q)[0]->AsNumber()) &&
				FMath::IsFinite((*Q)[1]->AsNumber()) && FMath::IsFinite((*Q)[2]->AsNumber()) &&
				FMath::IsFinite((*Q)[3]->AsNumber());
			if (!bFinite || TypeValue != static_cast<double>(Type) || Type < 0 || Type > 2 || Intensity < 0.0)
			{
				bManifestValid = false;
				break;
			}
			const bool bLocal = Type == static_cast<int32>(EAcSetupLightType::Point) ||
				Type == static_cast<int32>(EAcSetupLightType::Spot);
			if ((bLocal && Falloff <= 0.0) ||
				(Type == static_cast<int32>(EAcSetupLightType::Spot) && (Cone <= 0.0 || Cone > 2.0 * PI)))
			{
				bManifestValid = false;
				break;
			}
			FAcLight L;
			L.Type = static_cast<EAcSetupLightType>(Type);
			L.AcOffset = FVector((*P)[0]->AsNumber(), (*P)[1]->AsNumber(), (*P)[2]->AsNumber());
			L.AcOrientation = FQuat((*Q)[1]->AsNumber(), (*Q)[2]->AsNumber(),
				(*Q)[3]->AsNumber(), (*Q)[0]->AsNumber());
			if (L.AcOrientation.ContainsNaN() || L.AcOrientation.SizeSquared() < UE_SMALL_NUMBER)
			{
				bManifestValid = false;
				break;
			}
			if (!L.AcOrientation.IsNormalized()) { L.AcOrientation.Normalize(); }
			// acclient unpacks these bytes directly to fixed-function linear RGB factors.
			const int32 Red = static_cast<int32>((*C)[0]->AsNumber());
			const int32 Green = static_cast<int32>((*C)[1]->AsNumber());
			const int32 Blue = static_cast<int32>((*C)[2]->AsNumber());
			if (Red < 0 || Red > 255 || Green < 0 || Green > 255 || Blue < 0 || Blue > 255)
			{
				bManifestValid = false;
				break;
			}
			L.Color = FLinearColor(Red / 255.0f, Green / 255.0f, Blue / 255.0f);
			L.Intensity = static_cast<float>(Intensity);
			L.FalloffM = static_cast<float>(Falloff);
			L.ConeAngleRad = static_cast<float>(Cone);
			Lights.Add(L);
		}
		if (!bManifestValid) { break; }
		if (Lights.Num() > 0)
		{
			Total += Lights.Num();
			Parsed.Add(SetupId, MoveTemp(Lights));
		}
	}
	if (!bManifestValid)
	{
		OutSetupLightDefs.Reset();
		UE_LOG(LogAcAssets, Error, TEXT("setup lights %s contains an invalid descriptor; refusing partial lighting"), *Path);
		return;
	}
	OutSetupLightDefs = MoveTemp(Parsed);
	UE_LOG(LogAcAssets, Log, TEXT("loaded %d light source(s) across %d setups"), Total, OutSetupLightDefs.Num());
}

double AcAssetLibraryPrivate::FinestTileScaleMeters(const FJsonObject& Manifest)
{
	double Finest = 0.0;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Manifest.Values)
	{
		double Candidate = 0.0;
		const TSharedPtr<FJsonObject>* Child = nullptr;
		if (Field.Key == TEXT("tile_scale_m"))
		{
			Field.Value->TryGetNumber(Candidate);
		}
		else if (Field.Value->TryGetObject(Child))
		{
			Candidate = FinestTileScaleMeters(**Child);
		}
		if (Candidate > 0.0 && (Finest == 0.0 || Candidate < Finest))
		{
			Finest = Candidate;
		}
	}
	return Finest;
}

void AcAssetLibraryPrivate::LoadTerrainSplatManifest(
	TObjectPtr<UMaterialInterface>& OutSplatMaterial,
	TObjectPtr<UTexture>& OutClassicSplatArray,
	TObjectPtr<UTexture>& OutSplatArray,
	uint8& OutAppliedTerrainRendition,
	TObjectPtr<UMaterialParameterCollection>& OutWorldOriginMPC,
	float& OutTerrainRepeatCentimeters)
{
	// The authored terrain_splat.json (written by ue/Tools/import_assets.py): the splat material + the
	// per-type ground textures and per-landblock control maps it tiles/blends. Optional -- without it
	// terrain keeps the runtime mesh's plain default material. (The imported Classic manifest of the
	// same name is never read: DAT-derived Classic world art is runtime-only for every session kind.)
	const FString Path = AcUtil::AcAuthoredManifestPath(TEXT("terrain_splat.json"));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogAcAssets, Log, TEXT("no terrain splat manifest at %s; terrain uses default material"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(JsonReader, Root) || !Root.IsValid())
	{
		UE_LOG(LogAcAssets, Warning, TEXT("failed to parse terrain splat manifest %s"), *Path);
		return;
	}

	FString MaterialPath;
	if (Root->TryGetStringField(TEXT("material"), MaterialPath))
	{
		OutSplatMaterial = LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
	}
	// The splat tiles each authored ground layer by world position; its finest layer sets how
	// densely terrain streams them all (coarser and macro layers then over-ask, never under-ask).
	OutTerrainRepeatCentimeters = static_cast<float>(FinestTileScaleMeters(*Root) * 100.0);
	// The manifest's "array" (the imported Classic terrain array) is not read: the caller installs the
	// runtime-built Classic array (UAcAssetLibrary::LoadTerrainSplatManifest) after this returns. The
	// Restored array is DAT-derived Local content too: UAcAssetLibrary builds it from
	// runtime-terrain-array-restored.acta when a World Art commit first selects Restored (#1682).
	// Baseline: terrain renders Classic until a committed World Art transition elevates it.
	OutSplatArray = OutClassicSplatArray;
	OutAppliedTerrainRendition = 0; // EMattekarRenditionChoiceV1::Classic
	// Optional (older manifests lack it): the world-origin MPC the splat material reads. Without it
	// the material still works while the origin stays at (0,0,0), but rebases would slide the UVs.
	FString MpcPath;
	if (Root->TryGetStringField(TEXT("mpc"), MpcPath))
	{
		OutWorldOriginMPC = LoadObject<UMaterialParameterCollection>(nullptr, *MpcPath);
	}
	if (OutSplatMaterial && !OutWorldOriginMPC)
	{
		// A current M_AcTerrainSplat adds MPC_AcWorld.WorldOriginCm back to world position; without
		// the MPC loaded the runtime can't update it on rebases, so the first world-origin rebase
		// silently re-slides the splat UVs (the PR #201 regression). Stale manifest or partial import.
		UE_LOG(LogAcAssets, Warning,
			TEXT("terrain splat manifest has no loadable 'mpc' (%s): splat UVs will misalign after a world-origin rebase; re-run import_assets.py"),
			MpcPath.IsEmpty() ? TEXT("field missing") : *MpcPath);
	}

	// The manifest's "region" control maps (imported Classic payload, present in the AcAssets fallback
	// manifest AcAuthoredManifestPath can resolve to) are not read: per-landblock terrain reads
	// SplatArray directly through its own MID; there is no shared region MID.
	UE_LOG(LogAcAssets, Log, TEXT("loaded terrain splat manifest: material=%s array=%s mpc=%s"),
		OutSplatMaterial ? TEXT("ok") : TEXT("MISSING"), OutSplatArray ? TEXT("ok") : TEXT("MISSING"),
		OutWorldOriginMPC ? TEXT("ok") : TEXT("MISSING"));
}

namespace
{
	struct FParticleManifestFileStamp
	{
		FString Path;
		bool bValid = false;
		int64 FileSize = -1;
		FDateTime ModificationTime;

		bool operator==(const FParticleManifestFileStamp& Other) const
		{
			return bValid == Other.bValid && FileSize == Other.FileSize &&
				ModificationTime == Other.ModificationTime && Path == Other.Path;
		}
	};

	struct FParticleManifestTripletStamp
	{
		FParticleManifestFileStamp SetupStamp;
		FParticleManifestFileStamp ScriptStamp;
		FParticleManifestFileStamp ProgramStamp;

		bool HasAnyValid() const
		{
			return SetupStamp.bValid || ScriptStamp.bValid || ProgramStamp.bValid;
		}

		bool operator==(const FParticleManifestTripletStamp& Other) const
		{
			return SetupStamp == Other.SetupStamp &&
				ScriptStamp == Other.ScriptStamp &&
				ProgramStamp == Other.ProgramStamp;
		}
	};

	struct FParticleManifestCache
	{
		FCriticalSection Mutex;
		bool bShuttingDown = false;
		bool bPopulated = false;
		FParticleManifestTripletStamp Stamp;
		TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe> Data;
		FParticleManifestTripletStamp PendingStamp;
		TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>> PendingFuture;
		TArray<TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>>> InFlightFutures;
	};
}

static FParticleManifestFileStamp CaptureParticleManifestStamp(const FString& Path)
{
	FParticleManifestFileStamp Stamp;
	Stamp.Path = Path;
	const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
	Stamp.bValid = Stat.bIsValid && !Stat.bIsDirectory;
	if (Stamp.bValid)
	{
		Stamp.FileSize = Stat.FileSize;
		Stamp.ModificationTime = Stat.ModificationTime;
	}
	return Stamp;
}

static FParticleManifestTripletStamp CaptureParticleManifestTripletStamp(
	const FString& SpecPath, const FString& ScriptPath, const FString& ProgramPath)
{
	FParticleManifestTripletStamp Stamp;
	Stamp.SetupStamp = CaptureParticleManifestStamp(SpecPath);
	Stamp.ScriptStamp = CaptureParticleManifestStamp(ScriptPath);
	Stamp.ProgramStamp = CaptureParticleManifestStamp(ProgramPath);
	return Stamp;
}

static FParticleManifestCache& ParticleManifestCache()
{
	static FParticleManifestCache Cache;
	return Cache;
}

static TSharedRef<AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>
ParseParticleManifestData(const FString& SpecPath, const FString& ScriptPath, const FString& ProgramPath)
{
	// ADR 0028 section 9 (D5): frozen parse-bounds for the particle listed artifacts
	// (setup_particles / script_particles). Integrity rests on activation's
	// set hash (no re-verify on read); these bound a pathological (dev-authored)
	// manifest so a single load cannot exhaust memory or overflow the parser's recursion.
	// AcUtil::LoadBoundedJsonText rejects an oversized file by on-disk size BEFORE reading
	// it and preflights nesting depth; the member caps below bound the keyed maps and their
	// per-key arrays. Fail-dry: an out-of-bounds file or map entry is ignored (empty specs),
	// matching the existing corrupt-file behavior. Duplicate keys are already
	// deterministically deduped by JSON-object (last-wins) semantics.
	// Ceilings sit well above the real corpus (setup_particles ~8.7 MB / 2043 setups,
	// script_particles ~4.5 MB / 2111 scripts, <=335 meshes, 204 max emitters per key) so
	// production never trips them; they exist only to reject a pathological dev manifest.
	constexpr int64 MaxParticleManifestBytes = 32 * 1024 * 1024; // per file
	constexpr int32 MaxParticleManifestDepth = 32;
	constexpr int32 MaxParticleMapEntries = 131072;              // keys per setups/scripts/meshes map
	constexpr int32 MaxParticleArrayLen = 4096;                  // records per keyed array

	auto LoadBoundedManifest =
		[MaxParticleManifestBytes, MaxParticleManifestDepth](
			const TCHAR* Name, const FString& Path, FString& Out) -> bool
	{
		FString Error;
		if (AcUtil::LoadBoundedJsonText(
				Path, MaxParticleManifestBytes, MaxParticleManifestDepth, Out, Error))
		{
			return true;
		}
		// "unavailable" is the ordinary not-present case (some sets stage a subset); other
		// reasons flag a malformed or oversized file. Log either way, do not warn-spam.
		UE_LOG(LogAcAssets, Log, TEXT("particles: %s not loaded (%s)"), Name, *Error);
		return false;
	};
	auto ParseMeshFacts =
		[MaxParticleMapEntries](
			const TSharedPtr<FJsonObject>& Meshes,
			TArray<AcAssetLibraryPrivate::FParticleMeshFact>& OutFacts)
	{
		if (!Meshes.IsValid() || Meshes->Values.Num() > MaxParticleMapEntries)
		{
			return;
		}
		OutFacts.Reserve(Meshes->Values.Num());
		for (const TPair<FString, TSharedPtr<FJsonValue>>& M : Meshes->Values)
		{
			const TSharedPtr<FJsonObject>* MO = nullptr;
			if (!M.Value.IsValid() || !M.Value->TryGetObject(MO) || MO == nullptr)
			{
				continue;
			}
			AcAssetLibraryPrivate::FParticleMeshFact Fact;
			if (!AcAssetLibraryPrivate::ParseParticleMeshFact(M.Key, *MO, Fact))
			{
				// Facts are atomic: do not mix a partial draw policy with this record's
				// material/authorization facts. Surface malformed records explicitly.
				UE_LOG(LogAcAssets, Warning, TEXT("particles: rejected malformed mesh fact %s"), *M.Key);
				continue;
			}
			OutFacts.Add(MoveTemp(Fact));
		}
	};

	struct FScriptManifestResult
	{
		TArray<AcAssetLibraryPrivate::FParticleMeshFact> MeshFacts;
		TMap<uint32, TArray<FAcEmitterSpec>> ScriptParticleSpecs;
		TMap<uint32, TArray<UAcAssetLibrary::FAcTransparentRamp>> ScriptTransparentRamps;
		TMap<uint32, TArray<uint32>> ScriptStopEmitters;
		TMap<uint32, FVector2f> ScriptTextureVelocities;
		bool bParsed = false;
	};
	struct FProgramManifestResult
	{
		TArray<AcAssetLibraryPrivate::FParticleMeshFact> MeshFacts;
		TSharedPtr<const FAcParticleProgramLibrary> Programs;
	};

	// Parse script_particles.json and particle_programs_v1.json concurrently with setup_particles.json.
	TFuture<FScriptManifestResult> ScriptFuture = Async(EAsyncExecution::ThreadPool,
		[ScriptPath, LoadBoundedManifest, ParseMeshFacts, MaxParticleMapEntries, MaxParticleArrayLen]()
		{
			FScriptManifestResult Out;
			FString Text;
			if (!LoadBoundedManifest(TEXT("script_particles.json"), ScriptPath, Text))
			{
				return Out;
			}
			TSharedPtr<FJsonObject> Root;
			const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(Text);
			if (!FJsonSerializer::Deserialize(R, Root) || !Root.IsValid())
			{
				return Out;
			}
			Out.bParsed = true;
			const TSharedPtr<FJsonObject>* PMeshes = nullptr;
			if (Root->TryGetObjectField(TEXT("meshes"), PMeshes) && PMeshes != nullptr)
			{
				ParseMeshFacts(*PMeshes, Out.MeshFacts);
			}
			const TSharedPtr<FJsonObject>* Scripts = nullptr;
			if (Root->TryGetObjectField(TEXT("scripts"), Scripts) &&
				(*Scripts)->Values.Num() <= MaxParticleMapEntries)
			{
				Out.ScriptParticleSpecs.Reserve((*Scripts)->Values.Num());
				for (const TPair<FString, TSharedPtr<FJsonValue>>& S : (*Scripts)->Values)
				{
					FString Key = S.Key;
					Key.RemoveFromStart(TEXT("0x"));
					const uint32 ScriptId = FParse::HexNumber(*Key);
					const TArray<TSharedPtr<FJsonValue>>* Emitters = nullptr;
					if (ScriptId == 0 || !S.Value->TryGetArray(Emitters) ||
						Emitters->Num() > MaxParticleArrayLen)
					{
						continue;
					}
					TArray<FAcEmitterSpec>& Specs = Out.ScriptParticleSpecs.FindOrAdd(ScriptId);
					for (const TSharedPtr<FJsonValue>& EV : *Emitters)
					{
						const TSharedPtr<FJsonObject>* EO = nullptr;
						if (EV->TryGetObject(EO))
						{
							Specs.Add(AcAssetLibraryPrivate::ParseEmitterSpec(*EO));
						}
					}
				}
			}
			const TSharedPtr<FJsonObject>* Transparent = nullptr;
			if (Root->TryGetObjectField(TEXT("transparent"), Transparent))
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& S : (*Transparent)->Values)
				{
					FString Key = S.Key; Key.RemoveFromStart(TEXT("0x"));
					const uint32 ScriptId = FParse::HexNumber(*Key);
					const TArray<TSharedPtr<FJsonValue>>* Ramps = nullptr;
					if (ScriptId == 0 || !S.Value->TryGetArray(Ramps)) { continue; }
					TArray<UAcAssetLibrary::FAcTransparentRamp>& OutRamps = Out.ScriptTransparentRamps.FindOrAdd(ScriptId);
					for (const TSharedPtr<FJsonValue>& RV : *Ramps)
					{
						const TSharedPtr<FJsonObject>* RO = nullptr;
						if (!RV->TryGetObject(RO)) { continue; }
						UAcAssetLibrary::FAcTransparentRamp Ramp;
						Ramp.Start = static_cast<float>((*RO)->GetNumberField(TEXT("start")));
						Ramp.End = static_cast<float>((*RO)->GetNumberField(TEXT("end")));
						Ramp.Time = static_cast<float>((*RO)->GetNumberField(TEXT("time")));
						double Part = -1.0; (*RO)->TryGetNumberField(TEXT("part"), Part);
						Ramp.Part = (Part >= 0.0 && Part < 256.0) ? static_cast<int32>(Part) : -1;
						if (Ramp.Part >= 0 || OutRamps.Num() >= 1)
						{
							UE_LOG(LogAcAssets, Warning,
								TEXT("script 0x%08X: per-part/multi transparent ramp (part=%d) -- only "
									 "whole-object single-ramp dissolve is implemented; applied approximately"),
								ScriptId, Ramp.Part);
						}
						OutRamps.Add(Ramp);
					}
				}
			}
			const TSharedPtr<FJsonObject>* Stops = nullptr;
			if (Root->TryGetObjectField(TEXT("stops"), Stops))
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& S : (*Stops)->Values)
				{
					FString Key = S.Key; Key.RemoveFromStart(TEXT("0x"));
					const uint32 ScriptId = FParse::HexNumber(*Key);
					const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr;
					if (ScriptId == 0 || !S.Value->TryGetArray(Ids)) { continue; }
					TArray<uint32>& OutIds = Out.ScriptStopEmitters.FindOrAdd(ScriptId);
					for (const TSharedPtr<FJsonValue>& IV : *Ids) { OutIds.Add(static_cast<uint32>(IV->AsNumber())); }
				}
			}
			const TSharedPtr<FJsonObject>* Velocity = nullptr;
			if (Root->TryGetObjectField(TEXT("texture_velocity"), Velocity))
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& S : (*Velocity)->Values)
				{
					FString Key = S.Key; Key.RemoveFromStart(TEXT("0x"));
					const uint32 ScriptId = FParse::HexNumber(*Key);
					const TArray<TSharedPtr<FJsonValue>>* Rates = nullptr;
					if (ScriptId == 0 || !S.Value->TryGetArray(Rates)) { continue; }
					for (const TSharedPtr<FJsonValue>& RV : *Rates)
					{
						const TSharedPtr<FJsonObject>* RO = nullptr;
						double U = 0., V = 0.;
						if (!RV->TryGetObject(RO) || !(*RO)->TryGetNumberField(TEXT("u"), U) || !(*RO)->TryGetNumberField(TEXT("v"), V) ||
							!FMath::IsFinite(U) || !FMath::IsFinite(V))
						{
							continue;
						}
						const FVector2f Rate(static_cast<float>(U), static_cast<float>(V));
						double Part = -1.0; (*RO)->TryGetNumberField(TEXT("part"), Part);
						const FVector2f* Earlier = Out.ScriptTextureVelocities.Find(ScriptId);
						if (Part >= 0.0 || (Earlier && *Earlier != Rate))
						{
							UE_LOG(LogAcAssets, Warning,
								TEXT("script 0x%08X: per-part or multiple texture velocities (part=%d) -- only one "
									 "whole-object rate is implemented; the last one applies to every part"),
								ScriptId, static_cast<int32>(Part));
						}
						Out.ScriptTextureVelocities.Add(ScriptId, Rate);
					}
				}
			}
			return Out;
		});

	TFuture<FProgramManifestResult> ProgramFuture = Async(EAsyncExecution::ThreadPool,
		[ProgramPath, LoadBoundedManifest, ParseMeshFacts]()
		{
			FProgramManifestResult Out;
			FString Text;
			if (!LoadBoundedManifest(TEXT("particle_programs_v1.json"), ProgramPath, Text))
			{
				return Out;
			}
			TSharedPtr<FJsonObject> Root;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
			FString Schema;
			const TSharedPtr<FJsonObject>* Meshes = nullptr;
			if (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid() &&
				Root->TryGetStringField(TEXT("schema"), Schema) && Schema == TEXT("mattekar.particle-programs.v1") &&
				Root->TryGetObjectField(TEXT("meshes"), Meshes) && Meshes)
			{
				ParseMeshFacts(*Meshes, Out.MeshFacts);
				TSharedPtr<FAcParticleProgramLibrary> Programs = MakeShared<FAcParticleProgramLibrary>();
				FString Error;
				if (AcAssetLibraryPrivate::ParseParticleProgramLibrary(Root, *Programs, Error)) { Out.Programs = Programs; }
				else { UE_LOG(LogAcAssets, Warning, TEXT("particles: rejected source programs: %s"), *Error); }
			}
			else
			{
				UE_LOG(LogAcAssets, Warning, TEXT("particles: rejected canonical mesh catalog"));
			}
			return Out;
		});

	TSharedRef<AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe> Data =
		MakeShared<AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>();
	TArray<AcAssetLibraryPrivate::FParticleMeshFact> SetupMeshFacts;
	FString SetupText;
	if (LoadBoundedManifest(TEXT("setup_particles.json"), SpecPath, SetupText))
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> R = TJsonReaderFactory<>::Create(SetupText);
		if (FJsonSerializer::Deserialize(R, Root) && Root.IsValid())
		{
			const TSharedPtr<FJsonObject>* PMeshes = nullptr;
			if (Root->TryGetObjectField(TEXT("meshes"), PMeshes) && PMeshes != nullptr)
			{
				ParseMeshFacts(*PMeshes, SetupMeshFacts);
			}
			const TSharedPtr<FJsonObject>* Setups = nullptr;
			if (Root->TryGetObjectField(TEXT("setups"), Setups) &&
				(*Setups)->Values.Num() <= MaxParticleMapEntries)
			{
				Data->SetupParticleSpecs.Reserve((*Setups)->Values.Num());
				for (const TPair<FString, TSharedPtr<FJsonValue>>& S : (*Setups)->Values)
				{
					FString Key = S.Key;
					Key.RemoveFromStart(TEXT("0x"));
					const uint32 SetupId = FParse::HexNumber(*Key);
					const TArray<TSharedPtr<FJsonValue>>* Emitters = nullptr;
					if (SetupId == 0 || !S.Value->TryGetArray(Emitters) ||
						Emitters->Num() > MaxParticleArrayLen)
					{
						continue;
					}
					TArray<FAcEmitterSpec>& Specs = Data->SetupParticleSpecs.FindOrAdd(SetupId);
					for (const TSharedPtr<FJsonValue>& EV : *Emitters)
					{
						const TSharedPtr<FJsonObject>* EO = nullptr;
						if (!EV->TryGetObject(EO))
						{
							continue;
						}
						Specs.Add(AcAssetLibraryPrivate::ParseEmitterSpec(*EO));
					}
				}
			}
		}
	}

	FScriptManifestResult ScriptResult = ScriptFuture.Get();
	FProgramManifestResult ProgramResult = ProgramFuture.Get();

	auto MergeMeshFacts = [&Data](TArray<AcAssetLibraryPrivate::FParticleMeshFact>& Facts)
	{
		for (AcAssetLibraryPrivate::FParticleMeshFact& Fact : Facts)
		{
			Data->ParticleDrawPolicies.Add(Fact.GfxId, MoveTemp(Fact.DrawPolicy));
			if (!Data->ParticleMeshPaths.Contains(Fact.GfxId))
			{
				Data->ParticleMeshPaths.Add(Fact.GfxId, MoveTemp(Fact.AuthorizationPath));
			}
		}
	};
	MergeMeshFacts(SetupMeshFacts);
	MergeMeshFacts(ScriptResult.MeshFacts);
	MergeMeshFacts(ProgramResult.MeshFacts);

	Data->ScriptParticleSpecs = MoveTemp(ScriptResult.ScriptParticleSpecs);
	Data->ScriptTransparentRamps = MoveTemp(ScriptResult.ScriptTransparentRamps);
	Data->ScriptStopEmitters = MoveTemp(ScriptResult.ScriptStopEmitters);
	Data->ScriptTextureVelocities = MoveTemp(ScriptResult.ScriptTextureVelocities);
	Data->Programs = MoveTemp(ProgramResult.Programs);

	for (const TMap<uint32, TArray<FAcEmitterSpec>>* Specs : { &Data->SetupParticleSpecs, &Data->ScriptParticleSpecs })
	{
		for (const TPair<uint32, TArray<FAcEmitterSpec>>& Pair : *Specs)
		{
			for (const FAcEmitterSpec& Spec : Pair.Value)
			{
				if (Spec.bParentLocal)
				{
					Data->ParentLocalEmitterInfos.Add(Spec.EmitterInfoId);
				}
			}
		}
	}

	if (ScriptResult.bParsed)
	{
		UE_LOG(LogAcAssets, Log, TEXT("loaded %d script_id -> particle emitter mappings (%d transparent, %d stop, %d scroll)"),
			Data->ScriptParticleSpecs.Num(), Data->ScriptTransparentRamps.Num(), Data->ScriptStopEmitters.Num(),
			Data->ScriptTextureVelocities.Num());
	}
	UE_LOG(LogAcAssets, Log, TEXT("particles: %d setups with emitters, %d runtime particle identities"),
		Data->SetupParticleSpecs.Num(), Data->ParticleMeshPaths.Num());
	return Data;
}

TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>
AcAssetLibraryPrivate::FindCachedParticleManifestData(
	const FString& SpecPath, const FString& ScriptPath, const FString& ProgramPath)
{
	const FParticleManifestTripletStamp Stamp =
		CaptureParticleManifestTripletStamp(SpecPath, ScriptPath, ProgramPath);
	if (!Stamp.HasAnyValid())
	{
		return nullptr;
	}
	FParticleManifestCache& Cache = ParticleManifestCache();
	FScopeLock Lock(&Cache.Mutex);
	if (Cache.bPopulated && Cache.Stamp == Stamp && Cache.Data.IsValid())
	{
		UE_LOG(LogAcAssets, Log, TEXT("loaded %d script_id -> particle emitter mappings (%d transparent, %d stop, %d scroll) (cached)"),
			Cache.Data->ScriptParticleSpecs.Num(), Cache.Data->ScriptTransparentRamps.Num(),
			Cache.Data->ScriptStopEmitters.Num(), Cache.Data->ScriptTextureVelocities.Num());
		UE_LOG(LogAcAssets, Log, TEXT("particles: %d setups with emitters, %d runtime particle identities (cached)"),
			Cache.Data->SetupParticleSpecs.Num(), Cache.Data->ParticleMeshPaths.Num());
		return Cache.Data;
	}
	return nullptr;
}

TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>>
AcAssetLibraryPrivate::StartAsyncParticleManifestLoad(
	const FString& SpecPath, const FString& ScriptPath, const FString& ProgramPath)
{
	const FParticleManifestTripletStamp Stamp =
		CaptureParticleManifestTripletStamp(SpecPath, ScriptPath, ProgramPath);
	FParticleManifestCache& Cache = ParticleManifestCache();
	FScopeLock Lock(&Cache.Mutex);
	if (Stamp.HasAnyValid() && Cache.bPopulated && Cache.Stamp == Stamp && Cache.Data.IsValid())
	{
		TPromise<TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe>> Promise;
		Promise.SetValue(Cache.Data);
		return Promise.GetFuture().Share();
	}
	if (Stamp.HasAnyValid() && Cache.PendingFuture.IsValid() && Cache.PendingStamp == Stamp)
	{
		return Cache.PendingFuture;
	}
	if (!Stamp.HasAnyValid() || Cache.bShuttingDown)
	{
		TPromise<TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe>> Promise;
		Promise.SetValue(ParseParticleManifestData(SpecPath, ScriptPath, ProgramPath));
		return Promise.GetFuture().Share();
	}
	Cache.InFlightFutures.RemoveAll([](const auto& Entry) { return !Entry.IsValid() || Entry.IsReady(); });
	TSharedFuture<TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe>> Future =
		Async(EAsyncExecution::ThreadPool,
			[SpecPath, ScriptPath, ProgramPath, Stamp]() -> TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe>
			{
				TSharedRef<FAcParticleManifestData, ESPMode::ThreadSafe> Parsed =
					ParseParticleManifestData(SpecPath, ScriptPath, ProgramPath);
				const bool bHasContent = !Parsed->SetupParticleSpecs.IsEmpty() ||
					!Parsed->ScriptParticleSpecs.IsEmpty() || !Parsed->ParticleMeshPaths.IsEmpty();
				FParticleManifestCache& InnerCache = ParticleManifestCache();
				FScopeLock InnerLock(&InnerCache.Mutex);
				if (!InnerCache.bShuttingDown && Stamp.HasAnyValid() && bHasContent)
				{
					InnerCache.bPopulated = true;
					InnerCache.Stamp = Stamp;
					InnerCache.Data = Parsed;
				}
				if (InnerCache.PendingStamp == Stamp)
				{
					InnerCache.PendingFuture = {};
				}
				return Parsed;
			}).Share();
	Cache.PendingStamp = Stamp;
	Cache.PendingFuture = Future;
	Cache.InFlightFutures.Add(Future);
	return Future;
}

void AcAssetLibraryPrivate::WaitForParticleManifestLoads()
{
	FParticleManifestCache& Cache = ParticleManifestCache();
	TArray<TSharedFuture<TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe>>> Pending;
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.bShuttingDown = true;
		Pending = MoveTemp(Cache.InFlightFutures);
		if (Cache.PendingFuture.IsValid())
		{
			Pending.Add(Cache.PendingFuture);
		}
		Cache.PendingFuture = {};
	}
	for (TSharedFuture<TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe>>& Entry : Pending)
	{
		if (Entry.IsValid())
		{
			Entry.Wait();
		}
	}
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.Data.Reset();
		Cache.bPopulated = false;
	}
}

void AcAssetLibraryPrivate::LoadParticleManifests(
	TMap<uint32, FAcParticleDrawPolicy>& OutParticleDrawPolicies,
	TMap<uint32, TArray<FAcEmitterSpec>>& OutSetupParticleSpecs,
	TMap<uint32, TArray<FAcEmitterSpec>>& OutScriptParticleSpecs,
	TMap<uint32, TArray<UAcAssetLibrary::FAcTransparentRamp>>& OutScriptTransparentRamps,
	TMap<uint32, TArray<uint32>>& OutScriptStopEmitters,
	TMap<uint32, FVector2f>& OutScriptTextureVelocities,
	TMap<uint32, FString>& OutParticleMeshPaths,
	TSharedPtr<const FAcParticleProgramLibrary>& OutPrograms)
{
	const FString SpecPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("setup_particles.json"));
	const FString ScriptPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("script_particles.json"));
	const FString ProgramPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("particle_programs_v1.json"));
	const bool bCanCache = OutParticleDrawPolicies.IsEmpty() && OutSetupParticleSpecs.IsEmpty() &&
		OutScriptParticleSpecs.IsEmpty() && OutScriptTransparentRamps.IsEmpty() &&
		OutScriptStopEmitters.IsEmpty() && OutScriptTextureVelocities.IsEmpty() &&
		OutParticleMeshPaths.IsEmpty();
	if (bCanCache)
	{
		if (TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe> Cached =
			FindCachedParticleManifestData(SpecPath, ScriptPath, ProgramPath))
		{
			OutParticleDrawPolicies = Cached->ParticleDrawPolicies;
			OutSetupParticleSpecs = Cached->SetupParticleSpecs;
			OutScriptParticleSpecs = Cached->ScriptParticleSpecs;
			OutScriptTransparentRamps = Cached->ScriptTransparentRamps;
			OutScriptStopEmitters = Cached->ScriptStopEmitters;
			OutScriptTextureVelocities = Cached->ScriptTextureVelocities;
			OutParticleMeshPaths = Cached->ParticleMeshPaths;
			OutPrograms = Cached->Programs;
			return;
		}
	}
	const FParticleManifestTripletStamp Stamp = bCanCache
		? CaptureParticleManifestTripletStamp(SpecPath, ScriptPath, ProgramPath)
		: FParticleManifestTripletStamp{};
	TSharedRef<FAcParticleManifestData, ESPMode::ThreadSafe> Parsed =
		ParseParticleManifestData(SpecPath, ScriptPath, ProgramPath);
	OutParticleDrawPolicies = Parsed->ParticleDrawPolicies;
	OutSetupParticleSpecs = Parsed->SetupParticleSpecs;
	OutScriptParticleSpecs = Parsed->ScriptParticleSpecs;
	OutScriptTransparentRamps = Parsed->ScriptTransparentRamps;
	OutScriptStopEmitters = Parsed->ScriptStopEmitters;
	OutScriptTextureVelocities = Parsed->ScriptTextureVelocities;
	OutParticleMeshPaths = Parsed->ParticleMeshPaths;
	OutPrograms = Parsed->Programs;
	const bool bHasContent = !Parsed->SetupParticleSpecs.IsEmpty() ||
		!Parsed->ScriptParticleSpecs.IsEmpty() || !Parsed->ParticleMeshPaths.IsEmpty();
	if (bCanCache && Stamp.HasAnyValid() && bHasContent)
	{
		FParticleManifestCache& Cache = ParticleManifestCache();
		FScopeLock Lock(&Cache.Mutex);
		if (!Cache.bShuttingDown)
		{
			Cache.bPopulated = true;
			Cache.Stamp = Stamp;
			Cache.Data = Parsed;
		}
	}
}
