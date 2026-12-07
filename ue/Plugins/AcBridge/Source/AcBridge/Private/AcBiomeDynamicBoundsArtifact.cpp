#include "AcBiomeDressingArtifact.h"
#include "AcBiomeArtifactBinary.h"

#include "Containers/StringConv.h"

bool FAcBiomeDynamicBound::TransformToWorld(
	const FAcBiomeDynamicBoundTransform& Transform,
	int64 MaximumCoordinateMagnitudeCm, FAcBiomeDynamicWorldBound& OutBound,
	FString& OutError) const
{
	OutError.Reset();
	OutBound = {};
	if (!Transform.bUpright || !FMath::IsFinite(Transform.YawRadians) ||
		!FMath::IsFinite(Transform.UniformScale) || Transform.UniformScale <= 0.0 ||
		MaximumCoordinateMagnitudeCm <= 0 ||
		MaximumCoordinateMagnitudeCm > MAX_int64 / 2 || RadiusCm == 0 ||
		MinimumZcm > MaximumZcm ||
		(Shape != EAcBiomeDynamicBoundShape::Circle &&
			Shape != EAcBiomeDynamicBoundShape::Capsule))
	{
		OutError = TEXT("ACBO world transform or geometry is invalid");
		return false;
	}
	const double CosYaw = FMath::Cos(Transform.YawRadians);
	const double SinYaw = FMath::Sin(Transform.YawRadians);
	FAcBiomeDynamicWorldBound Candidate;
	auto TransformPoint = [&](int32 LocalXcm, int32 LocalYcm,
		int64& OutXcm, int64& OutYcm)
	{
		const double ScaledX = static_cast<double>(LocalXcm) * Transform.UniformScale;
		const double ScaledY = static_cast<double>(LocalYcm) * Transform.UniformScale;
		const double WorldX = static_cast<double>(Transform.WorldXcm) +
			ScaledX * CosYaw - ScaledY * SinYaw;
		const double WorldY = static_cast<double>(Transform.WorldYcm) +
			ScaledX * SinYaw + ScaledY * CosYaw;
		if (!FMath::IsFinite(WorldX) || !FMath::IsFinite(WorldY) ||
			FMath::Abs(WorldX) > MaximumCoordinateMagnitudeCm ||
			FMath::Abs(WorldY) > MaximumCoordinateMagnitudeCm)
		{
			return false;
		}
		OutXcm = static_cast<int64>(FMath::RoundToDouble(WorldX));
		OutYcm = static_cast<int64>(FMath::RoundToDouble(WorldY));
		return true;
	};
	const int32 StartLocalX = Shape == EAcBiomeDynamicBoundShape::Circle
		? CenterXcm : EndpointAXcm;
	const int32 StartLocalY = Shape == EAcBiomeDynamicBoundShape::Circle
		? CenterYcm : EndpointAYcm;
	const int32 EndLocalX = Shape == EAcBiomeDynamicBoundShape::Circle
		? CenterXcm : EndpointBXcm;
	const int32 EndLocalY = Shape == EAcBiomeDynamicBoundShape::Circle
		? CenterYcm : EndpointBYcm;
	if (!TransformPoint(StartLocalX, StartLocalY, Candidate.StartXcm, Candidate.StartYcm) ||
		!TransformPoint(EndLocalX, EndLocalY, Candidate.EndXcm, Candidate.EndYcm))
	{
		OutError = TEXT("ACBO transformed XY bounds exceed the runtime coordinate cap");
		return false;
	}
	const double ScaledRadius = static_cast<double>(RadiusCm) * Transform.UniformScale;
	const double WorldMinimumZ = static_cast<double>(Transform.WorldZcm) +
		static_cast<double>(MinimumZcm) * Transform.UniformScale;
	const double WorldMaximumZ = static_cast<double>(Transform.WorldZcm) +
		static_cast<double>(MaximumZcm) * Transform.UniformScale;
	if (!FMath::IsFinite(ScaledRadius) || !FMath::IsFinite(WorldMinimumZ) ||
		!FMath::IsFinite(WorldMaximumZ) || ScaledRadius <= 0.0 ||
		ScaledRadius + 1.0 > MaximumCoordinateMagnitudeCm ||
		ScaledRadius + 1.0 > static_cast<double>(MAX_uint32) ||
		FMath::Abs(WorldMinimumZ) > MaximumCoordinateMagnitudeCm ||
		FMath::Abs(WorldMaximumZ) > MaximumCoordinateMagnitudeCm)
	{
		OutError = TEXT("ACBO transformed radius or Z bounds exceed the runtime cap");
		return false;
	}
	const int64 MinimumZ = static_cast<int64>(FMath::FloorToDouble(WorldMinimumZ));
	int64 MaximumZ = static_cast<int64>(FMath::CeilToDouble(WorldMaximumZ));
	if (MaximumZ <= MinimumZ)
	{
		MaximumZ = MinimumZ + 1;
	}
	if (MinimumZ < MIN_int32 || MaximumZ > MAX_int32 ||
		MinimumZ < -MaximumCoordinateMagnitudeCm ||
		MaximumZ > MaximumCoordinateMagnitudeCm)
	{
		OutError = TEXT("ACBO transformed Z interval cannot be represented");
		return false;
	}
	Candidate.Shape = Shape;
	// One centimeter covers the maximum sub-centimeter endpoint rounding displacement.
	Candidate.RadiusCm = static_cast<uint32>(FMath::CeilToDouble(ScaledRadius + 1.0));
	const int64 MaximumEndpointMagnitude = MaximumCoordinateMagnitudeCm -
		static_cast<int64>(Candidate.RadiusCm);
	if (FMath::Abs(Candidate.StartXcm) > MaximumEndpointMagnitude ||
		FMath::Abs(Candidate.StartYcm) > MaximumEndpointMagnitude ||
		FMath::Abs(Candidate.EndXcm) > MaximumEndpointMagnitude ||
		FMath::Abs(Candidate.EndYcm) > MaximumEndpointMagnitude)
	{
		OutError = TEXT("ACBO expanded XY bounds exceed the runtime coordinate cap");
		return false;
	}
	Candidate.MinimumZcm = static_cast<int32>(MinimumZ);
	Candidate.MaximumZcm = static_cast<int32>(MaximumZ);
	OutBound = Candidate;
	return true;
}

TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>
FAcBiomeDynamicBoundsArtifact::Parse(TConstArrayView<uint8> Bytes, FString& OutError)
{
	using namespace AcBiomeDressingArtifactPrivate;
	OutError.Reset();
	if (Bytes.Num() < DynamicBoundsHeaderBytes ||
		static_cast<uint64>(Bytes.Num()) > MaximumArtifactBytes)
	{
		Fail(OutError, TEXT("ACBO is truncated or exceeds the file cap"));
		return nullptr;
	}
	const uint8* Data = Bytes.GetData();
	const uint32 RecordCount = ReadU32(Data + 20);
	const uint32 KeyCount = ReadU32(Data + 28);
	const uint64 KeyOffset = ReadU64(Data + 32);
	const uint64 KeyBytes = ReadU64(Data + 40);
	if (ReadU32(Data) != AcboMagic || ReadU16(Data + 4) != 1 || ReadU16(Data + 6) != 0 ||
		ReadU32(Data + 8) != DynamicBoundsHeaderBytes ||
		ReadU64(Data + 12) != static_cast<uint64>(Bytes.Num()) ||
		ReadU32(Data + 24) != DynamicBoundsRecordBytes || RecordCount != KeyCount ||
		RecordCount > MaximumSectionRecords || ReadU32(Data + 180) != 0 ||
		ReadU64(Data + 184) != 0)
	{
		Fail(OutError, TEXT("ACBO header is invalid"));
		return nullptr;
	}
	const uint64 RecordPayloadBytes =
		static_cast<uint64>(RecordCount) * DynamicBoundsRecordBytes;
	const uint64 RecordEnd = DynamicBoundsHeaderBytes + RecordPayloadBytes;
	if (!RangeFits(DynamicBoundsHeaderBytes, RecordPayloadBytes, Bytes.Num()) ||
		KeyOffset != Align8(RecordEnd) || !RangeFits(KeyOffset, KeyBytes, Bytes.Num()) ||
		KeyOffset + KeyBytes != static_cast<uint64>(Bytes.Num()) ||
		!IsZeroRange(Data + RecordEnd, KeyOffset - RecordEnd))
	{
		Fail(OutError, TEXT("ACBO spans, padding, or trailing bytes are invalid"));
		return nullptr;
	}
	if (HashBytes(Data + DynamicBoundsHeaderBytes, RecordPayloadBytes) !=
			ReadDigest(Data + 116) ||
		HashBytes(Data + KeyOffset, KeyBytes) != ReadDigest(Data + 148))
	{
		Fail(OutError, TEXT("ACBO payload hash mismatch"));
		return nullptr;
	}
	FAcBiomeSection KeySection;
	KeySection.Count = KeyCount;
	KeySection.Offset = KeyOffset;
	KeySection.Bytes = KeyBytes;
	TArray<FString> Keys;
	TArray<TArray<uint8>> RawKeys;
	if (!ParseKeys(Bytes, KeySection, Keys, RawKeys, OutError, TEXT("ACBO")))
	{
		return nullptr;
	}
	auto Result = MakeShared<FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>();
	Result->SourceIdentity = ReadDigest(Data + 48);
	Result->MeshCatalogIdentity = ReadDigest(Data + 80);
	Result->ProducerRevision = ReadU32(Data + 112);
	Result->ArtifactIdentity = HashBytes(Data, Bytes.Num());
	Result->Bounds.Reserve(RecordCount);
	static constexpr ANSICHAR BoundDomain[] = "MattekarBiomeDynamicBoundV1";
	for (uint32 Index = 0; Index < RecordCount; ++Index)
	{
		const uint8* Row = Data + DynamicBoundsHeaderBytes +
			static_cast<uint64>(Index) * DynamicBoundsRecordBytes;
		if (ReadU32(Row) != Index || ReadDigest(Row + 4) != HashBytes(
				RawKeys[Index].GetData(), RawKeys[Index].Num()))
		{
			Fail(OutError, TEXT("ACBO key references are not canonical and one-to-one"));
			return nullptr;
		}
		const uint32 RadiusCm = ReadU32(Row + 104);
		const uint32 ShapeValue = ReadU32(Row + 108);
		if (RadiusCm == 0 || ReadI32(Row + 96) > ReadI32(Row + 100) ||
			(ShapeValue != static_cast<uint32>(EAcBiomeDynamicBoundShape::Circle) &&
				ShapeValue != static_cast<uint32>(EAcBiomeDynamicBoundShape::Capsule)))
		{
			Fail(OutError, TEXT("ACBO geometry is invalid"));
			return nullptr;
		}
		SHA256_CTX Context;
		FAcBiomeDigest ExpectedBoundId;
		SHA256_Init(&Context);
		SHA256_Update(&Context, BoundDomain, sizeof(BoundDomain));
		SHA256_Update(&Context, RawKeys[Index].GetData(), RawKeys[Index].Num());
		SHA256_Update(&Context, Row + 112, 32);
		SHA256_Update(&Context, Row + 144, 8);
		SHA256_Update(&Context, Row + 68, 44);
		SHA256_Final(ExpectedBoundId.Bytes.GetData(), &Context);
		if (Result->IndexBySemanticKeyDigest.Contains(ReadDigest(Row + 4)))
		{
			Fail(OutError, TEXT("ACBO semantic-key digest collision is invalid"));
			return nullptr;
		}
		if (ReadDigest(Row + 36) != ExpectedBoundId ||
			Result->IndexByBoundId.Contains(ExpectedBoundId))
		{
			Fail(OutError, TEXT("ACBO BoundId does not reproduce or is duplicated"));
			return nullptr;
		}
		FAcBiomeDynamicBound& Bound = Result->Bounds.AddDefaulted_GetRef();
		Bound.SemanticKey = Keys[Index];
		Bound.SemanticKeyDigest = ReadDigest(Row + 4);
		Bound.BoundId = ExpectedBoundId;
		Bound.CenterXcm = ReadI32(Row + 68);
		Bound.CenterYcm = ReadI32(Row + 72);
		Bound.CenterZcm = ReadI32(Row + 76);
		Bound.EndpointAXcm = ReadI32(Row + 80);
		Bound.EndpointAYcm = ReadI32(Row + 84);
		Bound.EndpointBXcm = ReadI32(Row + 88);
		Bound.EndpointBYcm = ReadI32(Row + 92);
		Bound.MinimumZcm = ReadI32(Row + 96);
		Bound.MaximumZcm = ReadI32(Row + 100);
		Bound.RadiusCm = RadiusCm;
		Bound.Shape = static_cast<EAcBiomeDynamicBoundShape>(ShapeValue);
		Bound.SourceMeshIdentity = ReadDigest(Row + 112);
		Bound.ProducerRevision = ReadU32(Row + 144);
		Bound.ReviewRevision = ReadU32(Row + 148);
		Result->IndexBySemanticKeyDigest.Add(
			Bound.SemanticKeyDigest, Result->Bounds.Num() - 1);
		Result->IndexByBoundId.Add(Bound.BoundId, Result->Bounds.Num() - 1);
	}
	return Result;
}

const FAcBiomeDynamicBound* FAcBiomeDynamicBoundsArtifact::FindBySemanticKey(
	const FString& SemanticKey) const
{
	using namespace AcBiomeDressingArtifactPrivate;
	FTCHARToUTF8 RawKey(*SemanticKey);
	const FAcBiomeDigest KeyDigest = HashBytes(
		reinterpret_cast<const uint8*>(RawKey.Get()), RawKey.Length());
	const int32* Index = IndexBySemanticKeyDigest.Find(KeyDigest);
	return Index && Bounds[*Index].SemanticKey.Equals(
		SemanticKey, ESearchCase::CaseSensitive) ? &Bounds[*Index] : nullptr;
}

const FAcBiomeDynamicBound* FAcBiomeDynamicBoundsArtifact::FindByBoundId(
	const FAcBiomeDigest& BoundId) const
{
	const int32* Index = IndexByBoundId.Find(BoundId);
	return Index ? &Bounds[*Index] : nullptr;
}
