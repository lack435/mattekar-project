#include "MattekarRenditionProviderTestSupport.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/SecureHash.h"

namespace MattekarRenditionProviderTestSupport
{
TArray<uint8> MakeTestSpellIconKey(uint32 IconDid)
{
	const uint8 Prefix[] = {
		1, 0, // key schema
		0, 7, 0, 0, // ac.portal, icon, Did32, reserved
		1, 0, // qualifier count
		0, 0, // language locale bytes
	};
	TArray<uint8> Key(Prefix, UE_ARRAY_COUNT(Prefix));
	Key.Add(static_cast<uint8>(IconDid));
	Key.Add(static_cast<uint8>(IconDid >> 8));
	Key.Add(static_cast<uint8>(IconDid >> 16));
	Key.Add(static_cast<uint8>(IconDid >> 24));
	const uint8 Usage[] = {6, 0, 2, 0, 5, 0, 's', 'p', 'e', 'l', 'l'};
	Key.Append(Usage, UE_ARRAY_COUNT(Usage));
	return Key;
}

FMattekarRenditionProviderRecord MakeTestIconProvider(
	uint32 IconDid,
	EMattekarRenditionPackRole Role,
	EMattekarRenditionChoiceV1 Rendition,
	const TCHAR* PackId,
	const TCHAR* CandidateId,
	const TCHAR* Path)
{
	FMattekarRenditionProviderRecord Provider;
	Provider.TargetKey = MakeTestSpellIconKey(IconDid);
	Provider.ExpectedClass = TEXT("/Script/Engine.Texture2D");
	Provider.ObjectPaths.Add(Path);
	FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
	Object.PayloadKey = Provider.TargetKey;
	Object.TargetKey = Provider.TargetKey;
	Object.ExpectedClass = Provider.ExpectedClass;
	Object.ObjectPaths = Provider.ObjectPaths;
	Object.bRequired = true;
	Provider.PackId = PackId;
	Provider.ProviderCandidateId = CandidateId;
	Provider.Role = Role;
	Provider.Family = EMattekarRenditionFamily::InterfaceArt;
	Provider.Rendition = Rendition;
	return Provider;
}

FMattekarRenditionProviderRecord MakeTestWaveProvider(
	uint32 WaveDid, EMattekarRenditionChoiceV1 Rendition,
	const TCHAR* CandidateId, const TCHAR* Path)
{
	FMattekarRenditionProviderRecord Provider;
	Provider.TargetKey = {1, 0, 0, 6, 0, 0, 0, 0, 0, 0,
		static_cast<uint8>(WaveDid), static_cast<uint8>(WaveDid >> 8),
		static_cast<uint8>(WaveDid >> 16), static_cast<uint8>(WaveDid >> 24)};
	Provider.ExpectedClass = TEXT("/Script/Engine.SoundWave");
	Provider.ObjectPaths.Add(Path);
	FMattekarRenditionProviderObject& Object =
		Provider.BundleObjects.AddDefaulted_GetRef();
	Object.PayloadKey = Provider.TargetKey;
	Object.TargetKey = Provider.TargetKey;
	Object.ExpectedClass = Provider.ExpectedClass;
	Object.ObjectPaths = Provider.ObjectPaths;
	Object.bRequired = true;
	Provider.PackId = TEXT("classic-audio");
	Provider.ProviderCandidateId = CandidateId;
	Provider.Role = EMattekarRenditionPackRole::Local;
	Provider.Family = EMattekarRenditionFamily::AudioSources;
	Provider.Rendition = Rendition;
	return Provider;
}

FMattekarRenditionProviderRecord MakeTestParticleTextureProvider(
	uint32 GfxDid, EMattekarRenditionChoiceV1 Rendition,
	const TCHAR* CandidateId, const TCHAR* Path)
{
	FMattekarRenditionProviderRecord Provider;
	Provider.TargetKey = {1, 0, 0, 3, 0, 0, 1, 0, 0, 0,
		static_cast<uint8>(GfxDid), static_cast<uint8>(GfxDid >> 8),
		static_cast<uint8>(GfxDid >> 16), static_cast<uint8>(GfxDid >> 24),
		6, 0, 2, 0, 19, 0};
	static const uint8 Usage[] = {
		'p', 'a', 'r', 't', 'i', 'c', 'l', 'e', '-', 'a', 's', 's', 'e', 't', 's', '-', 't', 'e', 'x'};
	Provider.TargetKey.Append(Usage, UE_ARRAY_COUNT(Usage));
	Provider.ExpectedClass = TEXT("/Script/Engine.Texture2D");
	Provider.ObjectPaths.Add(Path);
	FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
	Object.PayloadKey = Provider.TargetKey;
	Object.TargetKey = Provider.TargetKey;
	Object.ExpectedClass = Provider.ExpectedClass;
	Object.ObjectPaths = Provider.ObjectPaths;
	Object.bRequired = true;
	Provider.PackId = TEXT("effects-test");
	Provider.ProviderCandidateId = CandidateId;
	Provider.Role = EMattekarRenditionPackRole::Local;
	Provider.Family = EMattekarRenditionFamily::Effects;
	Provider.Rendition = Rendition;
	return Provider;
}

FMattekarRenditionProviderRecord MakeTestCelestialTextureProvider(
	uint32 GfxDid, EMattekarRenditionChoiceV1 Rendition,
	const TCHAR* CandidateId, const TCHAR* Path)
{
	FMattekarRenditionProviderRecord Provider =
		MakeTestParticleTextureProvider(GfxDid, Rendition, CandidateId, Path);
	static const uint8 Usage[] = {
		'c', 'e', 'l', 'e', 's', 't', 'i', 'a', 'l', '-', 't', 'e', 'x'};
	Provider.TargetKey.SetNum(18);
	Provider.TargetKey.Add(static_cast<uint8>(UE_ARRAY_COUNT(Usage)));
	Provider.TargetKey.Add(0);
	Provider.TargetKey.Append(Usage, UE_ARRAY_COUNT(Usage));
	Provider.BundleObjects[0].PayloadKey = Provider.TargetKey;
	Provider.BundleObjects[0].TargetKey = Provider.TargetKey;
	Provider.PackId = TEXT("environment-test");
	Provider.Family = EMattekarRenditionFamily::Environment;
	return Provider;
}

TArray<uint8> MakeTestSetupMeshKey(
	uint32 SetupDid,
	TOptional<uint32> PlacementVariant)
{
	const uint8 Prefix[] = {
		1, 0, // key schema
		0, 0, 0, 0, // ac.portal, setup, Did32, reserved
		static_cast<uint8>(PlacementVariant.IsSet() ? 1 : 0), 0,
		0, 0, // language locale bytes
	};
	TArray<uint8> Key(Prefix, UE_ARRAY_COUNT(Prefix));
	Key.Add(static_cast<uint8>(SetupDid));
	Key.Add(static_cast<uint8>(SetupDid >> 8));
	Key.Add(static_cast<uint8>(SetupDid >> 16));
	Key.Add(static_cast<uint8>(SetupDid >> 24));
	if (PlacementVariant.IsSet())
	{
		const uint32 Placement = PlacementVariant.GetValue();
		const uint8 Qualifier[] = {
			0, 0, 0, 0,
			static_cast<uint8>(Placement),
			static_cast<uint8>(Placement >> 8),
			static_cast<uint8>(Placement >> 16),
			static_cast<uint8>(Placement >> 24),
		};
		Key.Append(Qualifier, UE_ARRAY_COUNT(Qualifier));
	}
	return Key;
}

FMattekarRenditionProviderRecord MakeTestSetupMeshProvider(
	uint32 SetupDid,
	TOptional<uint32> PlacementVariant,
	EMattekarRenditionPackRole Role,
	EMattekarRenditionChoiceV1 Rendition,
	const TCHAR* PackId,
	const TCHAR* CandidateId,
	const TCHAR* Path)
{
	FMattekarRenditionProviderRecord Provider;
	Provider.SemanticCandidateCoreId.Init(0x5A, SHA256_DIGEST_LENGTH);
	Provider.TargetKey = MakeTestSetupMeshKey(SetupDid, PlacementVariant);
	Provider.ExpectedClass = TEXT("/Script/Engine.StaticMesh");
	Provider.ObjectPaths.Add(Path);
	FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
	Object.PayloadKey = Provider.TargetKey;
	Object.TargetKey = Provider.TargetKey;
	Object.ExpectedClass = Provider.ExpectedClass;
	Object.ObjectPaths = Provider.ObjectPaths;
	Object.bRequired = true;
	Provider.PackId = PackId;
	Provider.ProviderCandidateId = CandidateId;
	Provider.Role = Role;
	Provider.Family = EMattekarRenditionFamily::WorldArt;
	Provider.Rendition = Rendition;
	return Provider;
}

void AppendTestContextU16(TArray<uint8>& Out, uint16 Value)
{
	Out.Add(static_cast<uint8>(Value));
	Out.Add(static_cast<uint8>(Value >> 8));
}

void AppendTestContextU32(TArray<uint8>& Out, uint32 Value)
{
	Out.Add(static_cast<uint8>(Value));
	Out.Add(static_cast<uint8>(Value >> 8));
	Out.Add(static_cast<uint8>(Value >> 16));
	Out.Add(static_cast<uint8>(Value >> 24));
}

TArray<uint8> MakeTestContextualMeshPreimage(
	const ANSICHAR* Recipe,
	const ANSICHAR* Source)
{
	static constexpr ANSICHAR Domain[] = "MattekarCompositeKeyV1";
	TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Domain), UE_ARRAY_COUNT(Domain));
	const int32 RecipeBytes = FCStringAnsi::Strlen(Recipe);
	AppendTestContextU16(Out, static_cast<uint16>(RecipeBytes));
	Out.Append(reinterpret_cast<const uint8*>(Recipe), RecipeBytes);
	AppendTestContextU32(Out, 1);
	AppendTestContextU32(Out, 0);
	AppendTestContextU32(Out, 1);
	static constexpr ANSICHAR Name[] = "source";
	AppendTestContextU16(Out, UE_ARRAY_COUNT(Name) - 1);
	Out.Append(reinterpret_cast<const uint8*>(Name), UE_ARRAY_COUNT(Name) - 1);
	const int32 SourceBytes = FCStringAnsi::Strlen(Source);
	AppendTestContextU16(Out, static_cast<uint16>(SourceBytes));
	Out.Append(reinterpret_cast<const uint8*>(Source), SourceBytes);
	return Out;
}

FMattekarRenditionProviderRecord MakeTestContextualMeshProvider(
	EMattekarRenditionContextualMeshKind Kind,
	uint32 Source,
	EMattekarRenditionPackRole Role,
	const TCHAR* PackId,
	const TCHAR* CandidateId,
	const TCHAR* Path)
{
	FMattekarRenditionProviderRecord Provider;
	const FString SourceText = Kind == EMattekarRenditionContextualMeshKind::Landblock
		? FString::Printf(TEXT("0x%04x"), Source)
		: FString::Printf(TEXT("0x%08x"), Source);
	const FTCHARToUTF8 SourceUtf8(*SourceText);
	Provider.TargetCompositePreimage = MakeTestContextualMeshPreimage(
		Kind == EMattekarRenditionContextualMeshKind::Landblock
			? "landblock-mesh" : "envcell-shape",
		SourceUtf8.Get());
	Provider.ExpectedClass = TEXT("/Script/Engine.StaticMesh");
	Provider.ObjectPaths.Add(Path);
	FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
	Object.PayloadKey = Provider.TargetKey;
	Object.TargetKey = Provider.TargetKey;
	Object.ExpectedClass = Provider.ExpectedClass;
	Object.ObjectPaths = Provider.ObjectPaths;
	Object.bRequired = true;
	Provider.PackId = PackId;
	Provider.ProviderCandidateId = CandidateId;
	Provider.Role = Role;
	Provider.Family = EMattekarRenditionFamily::WorldArt;
	Provider.Rendition = EMattekarRenditionChoiceV1::Classic;
	return Provider;
}

TArray<uint8> MakeTestPreWorldArtPreimage(const ANSICHAR* PointerHash)
{
	static constexpr ANSICHAR Domain[] = "MattekarCompositeKeyV1";
	static constexpr ANSICHAR Recipe[] = "preworld-art";
	static constexpr ANSICHAR Parameter[] = "pointer";
	TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Domain), UE_ARRAY_COUNT(Domain));
	AppendTestContextU16(Out, UE_ARRAY_COUNT(Recipe) - 1);
	Out.Append(reinterpret_cast<const uint8*>(Recipe), UE_ARRAY_COUNT(Recipe) - 1);
	AppendTestContextU32(Out, 1);
	AppendTestContextU32(Out, 0);
	AppendTestContextU32(Out, 1);
	AppendTestContextU16(Out, UE_ARRAY_COUNT(Parameter) - 1);
	Out.Append(reinterpret_cast<const uint8*>(Parameter), UE_ARRAY_COUNT(Parameter) - 1);
	const int32 HashBytes = FCStringAnsi::Strlen(PointerHash);
	AppendTestContextU16(Out, static_cast<uint16>(HashBytes));
	Out.Append(reinterpret_cast<const uint8*>(PointerHash), HashBytes);
	return Out;
}

FMattekarRenditionProviderRecord MakeTestPreWorldArtProvider(
	const ANSICHAR* PointerHash,
	EMattekarRenditionChoiceV1 Rendition,
	EMattekarRenditionPackRole Role,
	const TCHAR* PackId,
	const TCHAR* CandidateId,
	const TCHAR* Path)
{
	FMattekarRenditionProviderRecord Provider;
	Provider.TargetCompositePreimage = MakeTestPreWorldArtPreimage(PointerHash);
	Provider.ExpectedClass = TEXT("/Script/Engine.Texture2D");
	Provider.ObjectPaths.Add(Path);
	FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
	Object.PayloadKey = Provider.TargetKey;
	Object.TargetKey = Provider.TargetKey;
	Object.ExpectedClass = Provider.ExpectedClass;
	Object.ObjectPaths = Provider.ObjectPaths;
	Object.bRequired = true;
	Provider.PackId = PackId;
	Provider.ProviderCandidateId = CandidateId;
	Provider.Role = Role;
	Provider.Family = EMattekarRenditionFamily::InterfaceArt;
	Provider.Rendition = Rendition;
	return Provider;
}

FMattekarRenditionAuthorityPolicySummary MakeTestAuthority(
	TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs,
	EMattekarRenditionAuthorityMode Mode)
{
	FMattekarRenditionAuthorityPolicySummary Authority;
	for (const FMattekarRenditionCatalogSummary& Catalog : Catalogs)
	{
		for (const FMattekarRenditionCatalogSummary::FRuntimeRecord& Record :
			Catalog.RuntimeRecords)
		{
			if (!Catalog.CanonicalKeys.IsValidIndex(Record.TargetKeyIndex))
			{
				continue;
			}
			FMattekarRenditionAuthorityExact& Exact = Authority.ExactOverrides.AddDefaulted_GetRef();
			Exact.TargetKey = Catalog.CanonicalKeys[Record.TargetKeyIndex];
			Exact.Family = Record.Family;
			Exact.Rendition = Record.Rendition;
			Exact.Mode = Mode;
		}
	}
	return Authority;
}
}

#endif
