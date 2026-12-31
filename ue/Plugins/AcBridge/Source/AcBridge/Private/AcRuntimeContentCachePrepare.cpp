// Bodies for the off-thread payload-preparation helpers declared in AcRuntimeContentCachePrepare.h.
// Pure code motion split out of AcRuntimeContentCacheDomain.cpp -- behavior is unchanged.

#include "AcRuntimeContentCachePrepare.h"

#include "AcRuntimeContentCacheMeshRep.h"   // AcRuntimeContentCachePrivate::AddCharge
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeStaticMesh.h"
#include "AcRuntimeTexture.h"

namespace AcRuntimeContentCachePrivate
{
	namespace
	{
		uint16 ReadAcUr16(const uint8* Data)
		{
			return static_cast<uint16>(Data[0]) |
				(static_cast<uint16>(Data[1]) << 8);
		}

		uint32 ReadAcUr32(const uint8* Data)
		{
			return static_cast<uint32>(Data[0]) |
				(static_cast<uint32>(Data[1]) << 8) |
				(static_cast<uint32>(Data[2]) << 16) |
				(static_cast<uint32>(Data[3]) << 24);
		}

		uint64 EstimateMeshCharge(const FAcRuntimeStaticMeshData& Mesh)
		{
			uint64 Charge = MeshObjectChargeBytes;
			Charge = AddCharge(Charge, static_cast<uint64>(Mesh.Sections.GetAllocatedSize()));
			Charge = AddCharge(Charge, static_cast<uint64>(Mesh.Vertices.GetAllocatedSize()));
			return AddCharge(Charge, static_cast<uint64>(Mesh.Indices.GetAllocatedSize()));
		}

		uint64 EstimateTextureCharge(const FAcRuntimeTextureData& Texture)
		{
			uint64 Charge = TextureObjectChargeBytes +
				static_cast<uint64>(Texture.Mips.GetAllocatedSize());
			for (const FAcRuntimeTextureMipData& Mip : Texture.Mips)
			{
				Charge = AddCharge(Charge, static_cast<uint64>(Mip.Bytes.GetAllocatedSize()));
			}
			return Charge;
		}

		bool ReadWithinPreparedBudget(
			const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
			const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe>& PreparedBudget,
			EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant,
			uint64 ExistingCharge, TArray<uint8>& OutPayload, FPreparedBoundMesh& Out)
		{
			uint64 StoredBytes = 0;
			if (!Archive->GetPayloadBytes(Kind, SourceId, Variant, StoredBytes, Out.Error))
			{
				return false;
			}
			const uint64 LiveBudget = PreparedBudget->Load();
			if (ExistingCharge > LiveBudget || StoredBytes > LiveBudget - ExistingCharge)
			{
				Out.Error = TEXT("prepared runtime mesh exceeds the cache budget");
				Out.RejectedBudgetBytes = LiveBudget;
				Out.bBudgetRejected = true;
				return false;
			}
			return Archive->Read(Kind, SourceId, Variant, OutPayload, Out.Error);
		}
	}

	EUnsupportedStaticMeshRecord ReadUnsupportedStaticMesh(
		const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		uint32 SourceId, uint32 Variant, FString& OutReason,
		EUnsupportedStaticMeshReason* OutReasonCode)
	{
		if (OutReasonCode) { *OutReasonCode = EUnsupportedStaticMeshReason::None; }
		if (!Archive || !Archive->Contains(EAcRuntimeContentKind::Unsupported, SourceId, Variant))
		{
			return EUnsupportedStaticMeshRecord::Absent;
		}
		TArray<uint8> Payload;
		FString Error;
		if (!Archive->Read(EAcRuntimeContentKind::Unsupported, SourceId, Variant, Payload, Error) ||
			Payload.Num() != 32 || FMemory::Memcmp(Payload.GetData(), "ACUR", 4) != 0 ||
			ReadAcUr16(Payload.GetData() + 4) != 1 || ReadAcUr16(Payload.GetData() + 6) != 0 ||
			ReadAcUr32(Payload.GetData() + 8) != 32 ||
			ReadAcUr32(Payload.GetData() + 12) !=
				static_cast<uint32>(EAcRuntimeContentKind::StaticMesh))
		{
			OutReason = Error.IsEmpty()
				? TEXT("explicit unsupported-source record is malformed") : Error;
			return EUnsupportedStaticMeshRecord::Malformed;
		}
		for (int32 Index = 20; Index < 32; ++Index)
		{
			if (Payload[Index] != 0)
			{
				OutReason = TEXT("explicit unsupported-source record is malformed");
				return EUnsupportedStaticMeshRecord::Malformed;
			}
		}
		const EUnsupportedStaticMeshReason ReasonCode =
			static_cast<EUnsupportedStaticMeshReason>(ReadAcUr32(Payload.GetData() + 16));
		switch (ReasonCode)
		{
		case EUnsupportedStaticMeshReason::NoDrawableTriangles:
			OutReason = TEXT("source has no drawable triangles"); break;
		case EUnsupportedStaticMeshReason::MissingCellStructure:
			OutReason = TEXT("source cell structure is absent"); break;
		case EUnsupportedStaticMeshReason::MalformedSource:
			OutReason = TEXT("source mesh data is malformed"); break;
		default:
			OutReason = TEXT("explicit unsupported-source record is malformed");
			return EUnsupportedStaticMeshRecord::Malformed;
		}
		if (OutReasonCode) { *OutReasonCode = ReasonCode; }
		return EUnsupportedStaticMeshRecord::Valid;
	}

	void ApplyBuildingSurfacePolicy(bool bBuildingSource, FPreparedBoundMesh& Prepared)
	{
		if (!bBuildingSource)
		{
			return;
		}
		check(Prepared.Materials.Num() == Prepared.Mesh.Sections.Num());
		int32 VisibleSectionCount = 0;
		uint32 VisibleIndexCount = 0;
		for (int32 SectionIndex = 0; SectionIndex < Prepared.Mesh.Sections.Num(); ++SectionIndex)
		{
			// SurfaceType Base1Image (0x2) / Base1ClipMap (0x4), the same mask used by
			// retail DrawMesh while DrawBuilding's building-pass flag is set (#2249).
			// Colour and texture availability do not decide whether a surface is a helper.
			if ((Prepared.Materials[SectionIndex].Binding.SurfaceType & 0x6u) == 0)
			{
				continue;
			}
			FAcRuntimeStaticMeshSection Section = Prepared.Mesh.Sections[SectionIndex];
			for (uint32 Index = 0; Index < Section.IndexCount; ++Index)
			{
				Prepared.Mesh.Indices[VisibleIndexCount + Index] =
					Prepared.Mesh.Indices[Section.FirstIndex + Index];
			}
			Section.FirstIndex = VisibleIndexCount;
			VisibleIndexCount += Section.IndexCount;
			Prepared.Mesh.Sections[VisibleSectionCount] = Section;
			if (VisibleSectionCount != SectionIndex)
			{
				Prepared.Materials[VisibleSectionCount] = MoveTemp(Prepared.Materials[SectionIndex]);
			}
			++VisibleSectionCount;
		}
		// Keep allocations (and their existing budget charge). Unreferenced vertices do not
		// generate triangles; every geometry consumer uses the compacted index buffer.
		Prepared.Mesh.Indices.SetNum(VisibleIndexCount, EAllowShrinking::No);
		Prepared.Mesh.Sections.SetNum(VisibleSectionCount, EAllowShrinking::No);
		Prepared.Materials.SetNum(VisibleSectionCount, EAllowShrinking::No);
		if (VisibleSectionCount == 0)
		{
			Prepared.Error = TEXT("building source has no drawable image surfaces");
		}
	}

	void ApplyOwnLightShadowPolicy(TConstArrayView<FVector3f> LightPositions, FPreparedBoundMesh& Prepared)
	{
		check(Prepared.Materials.Num() == Prepared.Mesh.Sections.Num());
		constexpr uint32 LuminousSurface = 0x40u;
		constexpr int32 RayCount = 64;
		constexpr float RayLengthCm = 10000.0f;
		// A closed flame covers every direction from its own light. In retail's fixtures over 1.5 m, the size that
		// casts while lit, a flame covers at most a sixth.
		constexpr int32 ClosedRayCount = RayCount / 2;
		TArray<int32> Glowing;
		for (int32 SectionIndex = 0; SectionIndex < Prepared.Materials.Num(); ++SectionIndex)
		{
			const FAcRuntimeMaterialBindingData& Binding = Prepared.Materials[SectionIndex].Binding;
			if (Binding.Luminosity > 0.0f || (Binding.SurfaceType & LuminousSurface) != 0)
			{
				Glowing.Add(SectionIndex);
			}
		}
		if (Glowing.IsEmpty())
		{
			return;
		}
		for (const FVector3f& Light : LightPositions)
		{
			int32 BlockedRays = 0;
			TSet<int32> Blocking;
			for (int32 Ray = 0; Ray < RayCount; ++Ray)
			{
				// Evenly spread directions (a Fibonacci sphere).
				const float Height = 1.0f - (2.0f * Ray + 1.0f) / RayCount;
				const float Radius = FMath::Sqrt(1.0f - Height * Height);
				const float Angle = Ray * UE_PI * (3.0f - FMath::Sqrt(5.0f));
				const FVector End = FVector(Light) +
					FVector(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), Height) * RayLengthCm;
				bool bBlocked = false;
				for (const int32 SectionIndex : Glowing)
				{
					const FAcRuntimeStaticMeshSection& Section = Prepared.Mesh.Sections[SectionIndex];
					for (uint32 Index = Section.FirstIndex; Index + 2 < Section.FirstIndex + Section.IndexCount; Index += 3)
					{
						const auto Corner = [&Prepared, Index](uint32 Offset)
						{
							return FVector(Prepared.Mesh.Vertices[Prepared.Mesh.Indices[Index + Offset]].Position);
						};
						FVector Hit = FVector::ZeroVector;
						FVector Normal = FVector::ZeroVector;
						if (FMath::SegmentTriangleIntersection(FVector(Light), End, Corner(0), Corner(1), Corner(2), Hit, Normal))
						{
							bBlocked = true;
							Blocking.Add(SectionIndex);
							break;
						}
					}
				}
				BlockedRays += bBlocked ? 1 : 0;
			}
			if (BlockedRays >= ClosedRayCount)
			{
				for (const int32 SectionIndex : Blocking)
				{
					Prepared.Mesh.Sections[SectionIndex].bCastShadow = false;
				}
			}
		}
	}

	void ApplyCutoutTextureAddressing(FPreparedBoundMesh& Prepared)
	{
		check(Prepared.Materials.Num() == Prepared.Mesh.Sections.Num());
		// Authored cards land on 0 and 1 give or take float noise; real tiling starts well past this.
		constexpr float UvTolerance = 0.05f;
		TArray<bool> TextureClamps;
		TextureClamps.Init(true, Prepared.Textures.Num());
		for (int32 SectionIndex = 0; SectionIndex < Prepared.Mesh.Sections.Num(); ++SectionIndex)
		{
			const FPreparedMaterial& Material = Prepared.Materials[SectionIndex];
			if (!TextureClamps.IsValidIndex(Material.TextureIndex) || !TextureClamps[Material.TextureIndex])
			{
				continue;
			}
			bool bInsideUnitSquare = Material.Binding.BlendMode == EAcRuntimeMaterialBlendMode::Masked;
			const FAcRuntimeStaticMeshSection& Section = Prepared.Mesh.Sections[SectionIndex];
			for (uint32 Index = Section.FirstIndex;
				bInsideUnitSquare && Index < Section.FirstIndex + Section.IndexCount; ++Index)
			{
				const FVector2f& Uv = Prepared.Mesh.Vertices[Prepared.Mesh.Indices[Index]].Uv;
				bInsideUnitSquare = Uv.X >= -UvTolerance && Uv.X <= 1.0f + UvTolerance &&
					Uv.Y >= -UvTolerance && Uv.Y <= 1.0f + UvTolerance;
			}
			TextureClamps[Material.TextureIndex] = bInsideUnitSquare;
		}
		for (int32 TextureIndex = 0; TextureIndex < Prepared.Textures.Num(); ++TextureIndex)
		{
			Prepared.Textures[TextureIndex].bClampAddress = TextureClamps[TextureIndex];
		}
	}

	void PrepareBoundMesh(
		const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Cancellation,
		const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe>& PreparedBudget,
		uint64 Key, FPreparedBoundMesh& Out)
	{
		Out.Key = Key;
		const uint32 SourceId = static_cast<uint32>(Key >> 32);
		const uint32 Variant = static_cast<uint32>(Key);
		if (Cancellation->Load())
		{
			Out.bCancelled = true;
			return;
		}
		TArray<uint8> Payload;
		if (!ReadWithinPreparedBudget(Archive, PreparedBudget,
				EAcRuntimeContentKind::StaticMesh, SourceId, Variant, 0, Payload, Out) ||
			!FAcRuntimeStaticMesh::Decode(Payload, Out.Mesh, Out.Error))
		{
			return;
		}
		Out.ChargeBytes = EstimateMeshCharge(Out.Mesh);
		const uint64 MeshBudget = PreparedBudget->Load();
		if (Out.ChargeBytes > MeshBudget)
		{
			Out.Error = TEXT("prepared runtime mesh exceeds the cache budget");
			Out.RejectedBudgetBytes = MeshBudget;
			Out.bBudgetRejected = true;
			return;
		}
		Out.Materials.Reserve(Out.Mesh.Sections.Num());
		TMap<uint64, int32> TextureIndices;
		TMap<uint64, int32> IndexMapIndices;   // A2b-2b: dedup palette index buffers by texture key
		for (const FAcRuntimeStaticMeshSection& Section : Out.Mesh.Sections)
		{
			if (Cancellation->Load())
			{
				Out.bCancelled = true;
				return;
			}
			FPreparedMaterial& Prepared = Out.Materials.AddDefaulted_GetRef();
			Payload.Reset();
			if (!ReadWithinPreparedBudget(Archive, PreparedBudget,
					EAcRuntimeContentKind::MaterialBinding, Section.SurfaceId, 0,
					Out.ChargeBytes, Payload, Out) ||
				!FAcRuntimeMaterialBinding::Decode(Payload, Prepared.Binding, Out.Error) ||
				Prepared.Binding.SurfaceId != Section.SurfaceId)
			{
				if (Out.Error.IsEmpty())
				{
					Out.Error = TEXT("runtime material binding key disagrees with mesh section");
				}
				return;
			}
			Out.ChargeBytes = AddCharge(Out.ChargeBytes, MaterialObjectChargeBytes);
			if (Prepared.Binding.TextureSourceId != 0)
			{
				// Whatever this texture is: an override's can be recoloured where the original has no index map.
				TArray<FAcTextureCorner> Corners;
				Corners.Reserve(Section.IndexCount);
				for (uint32 Index = 0; Index < Section.IndexCount; ++Index)
				{
					const FAcRuntimeStaticMeshVertex& Vertex = Out.Mesh.Vertices[Out.Mesh.Indices[Section.FirstIndex + Index]];
					Corners.Add({ Vertex.Position, Vertex.Uv });
				}
				Prepared.BorderClamp = FAcTextureBorderClamp::Find(Corners);
				const uint64 TextureKey =
					(static_cast<uint64>(Prepared.Binding.TextureSourceId) << 32) |
					Prepared.Binding.TextureVariant;
				if (const int32* ExistingIndex = TextureIndices.Find(TextureKey))
				{
					Prepared.TextureIndex = *ExistingIndex;
				}
				else
				{
					Prepared.TextureIndex = Out.Textures.AddDefaulted();
					Payload.Reset();
					if (!ReadWithinPreparedBudget(Archive, PreparedBudget,
							EAcRuntimeContentKind::Texture2D,
							Prepared.Binding.TextureSourceId, Prepared.Binding.TextureVariant,
							Out.ChargeBytes, Payload, Out) ||
						!FAcRuntimeTexture::Decode(
							Payload, Out.Textures[Prepared.TextureIndex], Out.Error))
					{
						return;
					}
					TextureIndices.Add(TextureKey, Prepared.TextureIndex);
					Out.ChargeBytes = AddCharge(Out.ChargeBytes,
						EstimateTextureCharge(Out.Textures[Prepared.TextureIndex]));
				}
				// A2b-2b: decode this section's palette index buffer if the corpus carries one (same
				// texture key as the ACTX), so the game thread can recolor the section to a live palette.
				// Optional -- a legacy/unpaletted corpus leaves the section on its flattened ACTX.
				if (Archive->Contains(EAcRuntimeContentKind::PaletteIndex,
						Prepared.Binding.TextureSourceId, Prepared.Binding.TextureVariant))
				{
					if (const int32* ExistingIndexMap = IndexMapIndices.Find(TextureKey))
					{
						Prepared.PaletteIndexMap = *ExistingIndexMap;
					}
					else
					{
						Payload.Reset();
						FString MapError;
						FAcRuntimePaletteIndexMap Map;
						if (Archive->Read(EAcRuntimeContentKind::PaletteIndex,
								Prepared.Binding.TextureSourceId, Prepared.Binding.TextureVariant,
								Payload, MapError) &&
							FAcRuntimePaletteIndexMap::Decode(Payload, Map, MapError))
						{
							Out.ChargeBytes = AddCharge(Out.ChargeBytes,
								static_cast<uint64>(Map.Indices.Num()) * sizeof(uint16));
							Prepared.PaletteIndexMap = Out.IndexMaps.Add(MoveTemp(Map));
							IndexMapIndices.Add(TextureKey, Prepared.PaletteIndexMap);
						}
					}
				}
			}
			const uint64 SectionBudget = PreparedBudget->Load();
			if (Out.ChargeBytes > SectionBudget)
			{
				Out.Error = TEXT("prepared runtime mesh exceeds the cache budget");
				Out.RejectedBudgetBytes = SectionBudget;
				Out.bBudgetRejected = true;
				return;
			}
		}
		ApplyCutoutTextureAddressing(Out);
	}

	void PrepareStandaloneTexture(
		const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Cancellation,
		const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe>& PreparedBudget,
		uint64 Key, FPreparedBoundMesh& Out)
	{
		Out.Key = Key;
		Out.bTextureOnly = true;
		const uint32 SourceId = static_cast<uint32>(Key >> 32);
		const uint32 Variant = static_cast<uint32>(Key);
		if (Cancellation->Load())
		{
			Out.bCancelled = true;
			return;
		}
		TArray<uint8> Payload;
		const int32 TextureIndex = Out.Textures.AddDefaulted();
		if (!ReadWithinPreparedBudget(Archive, PreparedBudget,
				EAcRuntimeContentKind::Texture2D, SourceId, Variant, 0, Payload, Out) ||
			!FAcRuntimeTexture::Decode(Payload, Out.Textures[TextureIndex], Out.Error))
		{
			return;
		}
		Out.ChargeBytes = EstimateTextureCharge(Out.Textures[TextureIndex]);
		const uint64 TextureBudget = PreparedBudget->Load();
		if (Out.ChargeBytes > TextureBudget)
		{
			Out.Error = TEXT("prepared runtime texture exceeds the cache budget");
			Out.RejectedBudgetBytes = TextureBudget;
			Out.bBudgetRejected = true;
		}
	}
}
