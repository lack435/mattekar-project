#include "AcAssetLibraryUtilities.h"

#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeTexture.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarContentBootstrap.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2DArray.h"
#include "Misc/SecureHash.h"
#include "TextureResource.h"
#include "UObject/Object.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"

namespace AcAssetLibraryPrivate
{
	UTexture2DArray* CreateBc1RuntimeTerrainArray(
		TConstArrayView<uint8> Bytes, const FRuntimeTerrainArrayHeader& Header, FName Name)
	{
		check(IsInGameThread());
		if (Header.Version != 2 || Header.Format != 2 || Header.MipCount == 0 ||
			static_cast<uint64>(Bytes.Num()) != Header.HeaderBytes + Header.PixelBytes)
		{
			return nullptr;
		}
		UTexture2DArray* Array = UTexture2DArray::CreateTransient(
			static_cast<int32>(Header.Width), static_cast<int32>(Header.Height),
			static_cast<int32>(Header.Slices), PF_DXT1, Name);
		if (Array == nullptr || Array->GetPlatformData() == nullptr ||
			Array->GetPlatformData()->Mips.Num() != 1)
		{
			return nullptr;
		}
		FillBc1RuntimeTerrainArrayMips(*Array->GetPlatformData(), Bytes, Header);
		Array->SRGB = true;
		Array->NeverStream = true;
		Array->Filter = TF_Default; // Honor the world's anisotropic texture-group sampler.
		// The upload takes the mips: the array costs video memory alone, not about 22 MB more in RAM (#4906).
		FAcRuntimeTexture::FreeMipsOnUpload(*Array->GetPlatformData());
		Array->UpdateResource();
		return Array;
	}

	void FillBc1RuntimeTerrainArrayMips(
		FTexturePlatformData& PlatformData, TConstArrayView<uint8> Bytes, const FRuntimeTerrainArrayHeader& Header)
	{
		uint64 Cursor = Header.HeaderBytes;
		uint32 MipWidth = Header.Width;
		uint32 MipHeight = Header.Height;
		for (uint32 MipIndex = 0; MipIndex < Header.MipCount; ++MipIndex)
		{
			const uint64 MipBytes = RuntimeTerrainArrayBc1MipBytes(MipWidth, MipHeight, Header.Slices);
			if (static_cast<int32>(MipIndex) >= PlatformData.Mips.Num())
			{
				PlatformData.Mips.Add(new FTexture2DMipMap(
					static_cast<int32>(MipWidth), static_cast<int32>(MipHeight),
					static_cast<int32>(Header.Slices)));
			}
			FTexture2DMipMap& Mip = PlatformData.Mips[static_cast<int32>(MipIndex)];
			Mip.BulkData.Lock(LOCK_READ_WRITE);
			void* Destination = Mip.BulkData.Realloc(static_cast<int64>(MipBytes));
			FMemory::Memcpy(Destination, Bytes.GetData() + Cursor, MipBytes);
			Mip.BulkData.Unlock();
			Cursor += MipBytes;
			MipWidth = FMath::Max(1u, MipWidth / 2);
			MipHeight = FMath::Max(1u, MipHeight / 2);
		}
	}

	EMattekarRepresentationFallbackReason RuntimeContentFallbackReason(
		EAcRuntimeContentRequestFailure Failure,
		EMattekarRepresentationFallbackReason DefaultReason)
	{
		switch (Failure)
		{
		case EAcRuntimeContentRequestFailure::BudgetPressure:
			return EMattekarRepresentationFallbackReason::RuntimeBudgetPressure;
		case EAcRuntimeContentRequestFailure::Unsupported:
			return EMattekarRepresentationFallbackReason::RuntimeSourceUnsupported;
		case EAcRuntimeContentRequestFailure::Construction:
			return EMattekarRepresentationFallbackReason::RuntimeConstructionFailure;
		default:
			return DefaultReason;
		}
	}

	bool EvictFailedRuntimeRoute(
		TMap<FString, TSet<FString>>& Failures,
		TMap<FString, EMattekarRepresentationFallbackReason>& Reasons,
		const FString& ProtectedKey)
	{
		auto EvictOne = [&Failures, &Reasons, &ProtectedKey](bool bAllowProtectedKey)
		{
			for (auto Entry = Failures.CreateIterator(); Entry; ++Entry)
			{
				if (!bAllowProtectedKey && Entry.Key() == ProtectedKey)
				{
					continue;
				}
				auto Route = Entry.Value().CreateIterator();
				if (!Route)
				{
					continue;
				}
				Route.RemoveCurrent();
				if (Entry.Value().IsEmpty())
				{
					Reasons.Remove(Entry.Key());
					Entry.RemoveCurrent();
				}
				return true;
			}
			return false;
		};
		return EvictOne(false) || EvictOne(true);
	}

	FString SetupMeshSemanticKey(uint32 SetupDid, TOptional<uint32> PlacementVariant)
	{
		return PlacementVariant.IsSet()
			? FString::Printf(TEXT("0x%08X_p%u"), SetupDid, PlacementVariant.GetValue())
			: FString::Printf(TEXT("0x%08X"), SetupDid);
	}

	uint64 SetupMeshResidentKey(uint32 SetupDid, TOptional<uint32> PlacementVariant)
	{
		return static_cast<uint64>(SetupDid) |
			(PlacementVariant.IsSet()
				? (static_cast<uint64>(PlacementVariant.GetValue()) + 1ull) << 32
				: 0ull);
	}

	bool DecodeSetupMeshResidentKey(
		uint64 ResidentKey,
		uint32& OutSetupDid,
		TOptional<uint32>& OutPlacementVariant)
	{
		OutSetupDid = static_cast<uint32>(ResidentKey);
		const uint64 EncodedPlacement = ResidentKey >> 32;
		OutPlacementVariant.Reset();
		if (OutSetupDid == 0)
		{
			return false;
		}
		if (EncodedPlacement != 0)
		{
			OutPlacementVariant = static_cast<uint32>(EncodedPlacement - 1);
		}
		return true;
	}

	uint64 ContextualMeshResidentKey(
		EMattekarRenditionContextualMeshKind Kind,
		uint32 Source)
	{
		return (static_cast<uint64>(static_cast<uint8>(Kind)) + 1ull) << 32 |
			static_cast<uint64>(Source);
	}

	bool DecodeContextualMeshResidentKey(
		uint64 ResidentKey,
		EMattekarRenditionContextualMeshKind& OutKind,
		uint32& OutSource)
	{
		const uint64 EncodedKind = ResidentKey >> 32;
		if (EncodedKind < 1 || EncodedKind > 2) { return false; }
		OutKind = static_cast<EMattekarRenditionContextualMeshKind>(EncodedKind - 1);
		OutSource = static_cast<uint32>(ResidentKey);
		return true;
	}

	bool IsContextualBundleComplete(
		TConstArrayView<FSoftObjectPath> Paths,
		TConstArrayView<FString> ExpectedClasses,
		TConstArrayView<bool> Required)
	{
		if (Paths.Num() != ExpectedClasses.Num() || Paths.Num() != Required.Num()) { return false; }
		for (int32 Index = 0; Index < Paths.Num(); ++Index)
		{
			if (!Required[Index]) { continue; }
			const UObject* Object = Paths[Index].ResolveObject();
			if (!Object || Object->GetClass()->GetPathName() != ExpectedClasses[Index]) { return false; }
		}
		return true;
	}

	bool ParseSetupMeshSemanticKey(
		const FString& SemanticKey,
		uint32& OutSetupDid,
		TOptional<uint32>& OutPlacementVariant)
	{
		FString SetupText = SemanticKey;
		FString PlacementText;
		const bool bPlacement = SemanticKey.Split(TEXT("_p"), &SetupText, &PlacementText);
		if (!SetupText.RemoveFromStart(TEXT("0x")) || SetupText.Len() != 8)
		{
			return false;
		}
		OutSetupDid = static_cast<uint32>(FCString::Strtoui64(*SetupText, nullptr, 16));
		OutPlacementVariant.Reset();
		if (OutSetupDid == 0)
		{
			return false;
		}
		if (bPlacement)
		{
			if (PlacementText.IsEmpty()) { return false; }
			OutPlacementVariant = static_cast<uint32>(FCString::Strtoui64(
				*PlacementText, nullptr, 10));
		}
		return true;
	}

	bool IsCurrentSetupMeshPlan(
		const FString& CandidateIdentity,
		uint64 CatalogEpoch,
		const FString& PlannedIdentity,
		uint64 PlannedEpoch)
	{
		return FMattekarRenditionCachePolicy::IsReusable(
			CandidateIdentity, CatalogEpoch, PlannedIdentity, PlannedEpoch);
	}

	bool ShouldRetrySetupMesh(
		bool bMeshLoaded,
		int32 AttemptIndex,
		EAcSetupMeshPlanSource Source)
	{
		return !bMeshLoaded && AttemptIndex < 2 &&
			Source != EAcSetupMeshPlanSource::None;
	}

	bool IsCurrentSetupMeshPrepareCompletion(
		uint64 OperationKey,
		uint64 LatestOperationKey,
		bool bTransitionActive,
		uint64 ActiveOperationKey)
	{
		return OperationKey == LatestOperationKey && bTransitionActive &&
			OperationKey == ActiveOperationKey;
	}

	bool ParseParticleMeshFact(
		const FString& GfxKey,
		const TSharedPtr<FJsonObject>& Object,
		FParticleMeshFact& Out)
	{
		Out = {};
		if (!Object.IsValid())
		{
			return false;
		}
		FString Key = GfxKey;
		Key.RemoveFromStart(TEXT("0x"));
		if (Key.IsEmpty() || Key.Len() > 8)
		{
			return false;
		}
		for (const TCHAR Character : Key)
		{
			if (!FChar::IsHexDigit(Character))
			{
				return false;
			}
		}
		Out.GfxId = FParse::HexNumber(*Key);
		if (Out.GfxId == 0)
		{
			return false;
		}
		const FString Did = FString::Printf(TEXT("0x%08X"), Out.GfxId);
		Out.AuthorizationPath = FString::Printf(
			TEXT("/Game/AcAssets/gfxobj_%s/gfxobj_%s/StaticMeshes/gfxobj_%s.gfxobj_%s"),
			*Did, *Did, *Did, *Did);
		auto ReadUnsigned = [](const FJsonObject& Source, const TCHAR* Field, uint32& OutValue)
		{
			double Value = 0.0;
			if (!Source.TryGetNumberField(Field, Value) || !(Value >= 0.0 && Value <= MAX_uint32))
			{
				return false;
			}
			OutValue = static_cast<uint32>(Value);
			return Value == static_cast<double>(OutValue);
		};
		if (Object->HasField(TEXT("facing_mode")))
		{
			uint32 Mode = 0;
			if (!ReadUnsigned(*Object, TEXT("facing_mode"), Mode) || Mode < 1 || Mode > 5)
			{
				return false;
			}
			Out.DrawPolicy.FacingMode = static_cast<EAcParticleFacingMode>(Mode);
		}
		else
		{
			// Older accepted Local sets only carry the legacy full-facing boolean. New exports
			// always supply an explicit mode, which must win even when the old boolean disagrees.
			bool bLegacyBillboard = false;
			Object->TryGetBoolField(TEXT("billboard"), bLegacyBillboard);
			Out.DrawPolicy.FacingMode = bLegacyBillboard
				? EAcParticleFacingMode::Full : EAcParticleFacingMode::Fixed;
		}
		if (Object->HasField(TEXT("degrade_id")) &&
			!ReadUnsigned(*Object, TEXT("degrade_id"), Out.DrawPolicy.DegradeId))
		{
			return false;
		}
		if (Object->HasField(TEXT("sort_center")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Center = nullptr;
			if (!Object->TryGetArrayField(TEXT("sort_center"), Center) || Center->Num() != 3)
			{
				return false;
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				double Value = 0.0;
				if (!(*Center)[Axis].IsValid() || !(*Center)[Axis]->TryGetNumber(Value) || !FMath::IsFinite(Value))
				{
					return false;
				}
				Out.DrawPolicy.AcSortCenter[Axis] = Value;
			}
		}
		if (Object->HasField(TEXT("degrade_levels")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Levels = nullptr;
			if (!Object->TryGetArrayField(TEXT("degrade_levels"), Levels) || Levels->Num() > 64)
			{
				return false;
			}
			for (const TSharedPtr<FJsonValue>& Value : *Levels)
			{
				const TSharedPtr<FJsonObject>* LevelObject = nullptr;
				if (!Value.IsValid() || !Value->TryGetObject(LevelObject) || !LevelObject->IsValid())
				{
					return false;
				}
				FAcParticleDegradeLevel Level;
				auto ReadDistance = [&LevelObject](const TCHAR* Field, float& OutDistance)
				{
					double Distance = 0.0;
					if (!(*LevelObject)->TryGetNumberField(Field, Distance))
					{
						return false;
					}
					// The exporter rounds float.MaxValue to 3.4028235E+38 in JSON; cast before
					// checking finiteness so the authored unlimited-distance sentinel survives.
					OutDistance = static_cast<float>(Distance);
					return FMath::IsFinite(OutDistance);
				};
				if (!ReadUnsigned(**LevelObject, TEXT("gfx_id"), Level.GfxId) ||
					!ReadUnsigned(**LevelObject, TEXT("facing_mode"), Level.FacingMode) ||
					!ReadDistance(TEXT("min_distance"), Level.MinDistance) ||
					!ReadDistance(TEXT("ideal_distance"), Level.IdealDistance) ||
					!ReadDistance(TEXT("max_distance"), Level.MaxDistance))
				{
					return false;
				}
				Out.DrawPolicy.DegradeLevels.Add(Level);
			}
		}
		bool bAdditive = true;
		if (!Object->TryGetBoolField(TEXT("additive"), bAdditive))
		{
			Object->TryGetBoolField(TEXT("luminous"), bAdditive);
		}
		Out.bAlphaBlend = !bAdditive;
		if (Out.bAlphaBlend)
		{
			double Value = 0.0;
			if (Object->TryGetNumberField(TEXT("translucency"), Value) && Value > 0.0)
			{
				Out.Translucency = static_cast<float>(Value);
			}
		}
		return true;
	}

	// Parse one emitter parameter record (raw AC values) into an FAcEmitterSpec. The SAME record
	// shape appears in setup_particles.json (DefaultScript emitters) and in setup_skeletal.json's
	// anim_hooks (anim-frame CreateParticle hooks) -- datpipe writes both with one serializer
	// (Particles.EmitterRecord), so one parser serves both loaders.
	FAcEmitterSpec ParseEmitterSpec(const TSharedPtr<FJsonObject>& E)
	{
		auto Vec3 = [&E](const TCHAR* Field) -> FVector
		{
			const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
			if (E->TryGetArrayField(Field, Arr) && Arr->Num() == 3)
			{
				return FVector((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), (*Arr)[2]->AsNumber());
			}
			return FVector::ZeroVector;
		};
		FAcEmitterSpec Spec;
		FString GfxKey = E->GetStringField(TEXT("gfx"));
		GfxKey.RemoveFromStart(TEXT("0x"));
		Spec.GfxId = FParse::HexNumber(*GfxKey);
		FString InfoKey;
		if (E->TryGetStringField(TEXT("emitter_info"), InfoKey))
		{
			InfoKey.RemoveFromStart(TEXT("0x"));
			Spec.EmitterInfoId = FParse::HexNumber(*InfoKey);
		}
		const TArray<TSharedPtr<FJsonValue>>* Off = nullptr;
		if (E->TryGetArrayField(TEXT("offset"), Off) && Off->Num() == 7)
		{
			Spec.AcOffset = FVector((*Off)[0]->AsNumber(), (*Off)[1]->AsNumber(), (*Off)[2]->AsNumber());
			Spec.AcRot = FQuat((*Off)[4]->AsNumber(), (*Off)[5]->AsNumber(), (*Off)[6]->AsNumber(), (*Off)[3]->AsNumber());
		}
		const TArray<TSharedPtr<FJsonValue>>* PartOff = nullptr;
		if (E->TryGetArrayField(TEXT("part_offset"), PartOff) && PartOff->Num() == 7)
		{
			Spec.AcPartOffset = FVector((*PartOff)[0]->AsNumber(), (*PartOff)[1]->AsNumber(), (*PartOff)[2]->AsNumber());
			Spec.AcPartRot = FQuat((*PartOff)[4]->AsNumber(), (*PartOff)[5]->AsNumber(), (*PartOff)[6]->AsNumber(), (*PartOff)[3]->AsNumber());
			Spec.bHasPartOffset = true;
		}
		Spec.EmitterType = E->GetIntegerField(TEXT("emitter_type"));
		Spec.ParticleType = E->GetIntegerField(TEXT("particle_type"));
		Spec.Birthrate = E->GetNumberField(TEXT("birthrate"));
		Spec.MaxParticles = E->GetIntegerField(TEXT("max_particles"));
		Spec.InitialParticles = E->GetIntegerField(TEXT("initial_particles"));
		Spec.TotalParticles = E->GetIntegerField(TEXT("total_particles"));
		Spec.TotalSeconds = E->GetNumberField(TEXT("total_seconds"));
		Spec.Lifespan = E->GetNumberField(TEXT("lifespan"));
		Spec.LifespanRand = E->GetNumberField(TEXT("lifespan_rand"));
		Spec.OffsetDir = Vec3(TEXT("offset_dir"));
		Spec.MinOffset = E->GetNumberField(TEXT("min_offset"));
		Spec.MaxOffset = E->GetNumberField(TEXT("max_offset"));
		Spec.A = Vec3(TEXT("a")); Spec.MinA = E->GetNumberField(TEXT("min_a")); Spec.MaxA = E->GetNumberField(TEXT("max_a"));
		Spec.B = Vec3(TEXT("b")); Spec.MinB = E->GetNumberField(TEXT("min_b")); Spec.MaxB = E->GetNumberField(TEXT("max_b"));
		Spec.C = Vec3(TEXT("c")); Spec.MinC = E->GetNumberField(TEXT("min_c")); Spec.MaxC = E->GetNumberField(TEXT("max_c"));
		Spec.StartScale = E->GetNumberField(TEXT("start_scale"));
		Spec.FinalScale = E->GetNumberField(TEXT("final_scale"));
		Spec.ScaleRand = E->GetNumberField(TEXT("scale_rand"));
		Spec.StartTrans = E->GetNumberField(TEXT("start_trans"));
		Spec.FinalTrans = E->GetNumberField(TEXT("final_trans"));
		Spec.TransRand = E->GetNumberField(TEXT("trans_rand"));
		Spec.bParentLocal = E->GetBoolField(TEXT("is_parent_local"));
		// Attach part (script_particles records; the hook offset is relative to THIS part's frame).
		// The DAT stores "no part / object origin" as uint -1 (0xFFFFFFFF -- most scripted effects),
		// which must NOT format into a bone socket name; normalize it (and any non-part value) to
		// -1 = root mount. Read as double: the JSON value 4294967295 doesn't fit an int32 field.
		double PartIdx = -1.0;
		E->TryGetNumberField(TEXT("part_index"), PartIdx);
		Spec.PartIndex = (PartIdx >= 0.0 && PartIdx < 256.0) ? static_cast<int32>(PartIdx) : -1;
		// Emitter instance id (script_particles only; DefaultScript emitters omit it -> 0). Lets a later
		// StopParticle script end a persistent emitter keyed by (object_id, emitter_id).
		double EmitterId = 0.0;
		E->TryGetNumberField(TEXT("emitter_id"), EmitterId);
		Spec.EmitterId = static_cast<int32>(EmitterId);
		return Spec;
	}

	bool DecodeAcAssetHexDigest(const FString& Hex, TArray<uint8>& Out)
	{
		Out.Reset();
		if (Hex.Len() == 0 || (Hex.Len() % 2) != 0)
		{
			return false;
		}
		auto Nibble = [](TCHAR Ch) -> int32
		{
			if (Ch >= '0' && Ch <= '9') { return Ch - '0'; }
			if (Ch >= 'a' && Ch <= 'f') { return Ch - 'a' + 10; }
			if (Ch >= 'A' && Ch <= 'F') { return Ch - 'A' + 10; }
			return -1;
		};
		Out.Reserve(Hex.Len() / 2);
		for (int32 Index = 0; Index < Hex.Len(); Index += 2)
		{
			const int32 High = Nibble(Hex[Index]);
			const int32 Low = Nibble(Hex[Index + 1]);
			if (High < 0 || Low < 0) { Out.Reset(); return false; }
			Out.Add(static_cast<uint8>((High << 4) | Low));
		}
		return true;
	}

	// Zero-cook world-art A1: assemble the runtime setup-mesh corpus artifact from the accepted Local
	// set, so the self-contained ResolveRuntimeSetupMesh route can bind any Setup DID present in the
	// broadened corpus without a per-Setup catalog record. Returns false unless a set is accepted and
	// lists the corpus (dev/editor with no accepted set simply has no runtime route -- the legacy
	// setup-mesh path serves), exactly as the rendition module's representative route sources it.
	bool BuildSetupMeshCorpusArtifact(FMattekarExactArchiveArtifactV1& OutArtifact)
	{
		OutArtifact = {};
		const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
		const FMattekarLocalLooseArtifactSnapshot* Artifact =
			Snapshot.FindLooseArtifact(TEXT("AcAssets/runtime-bound-mesh-corpus.accontent"));
		if (!Snapshot.HasAcceptedLocal() || Artifact == nullptr || Artifact->Bytes == 0)
		{
			return false;
		}
		TArray<uint8> ContentId;
		TArray<uint8> ArtifactSha;
		if (!DecodeAcAssetHexDigest(Snapshot.ContentId, ContentId) ||
			!DecodeAcAssetHexDigest(Artifact->Sha256, ArtifactSha))
		{
			return false;
		}
		OutArtifact.PackContentId.Append(ContentId);
		OutArtifact.Sha256.Append(ArtifactSha);
		OutArtifact.PackRole = static_cast<uint8>(EMattekarRenditionPackRole::Local);
		OutArtifact.SetRelativePath = Artifact->SetRelativePath;
		OutArtifact.Bytes = Artifact->Bytes;
		return true;
	}

}
