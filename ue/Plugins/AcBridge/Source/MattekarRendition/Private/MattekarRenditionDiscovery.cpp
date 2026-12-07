#include "MattekarRenditionSubsystem.h"

#include "MattekarRenditionCatalog.h"
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <openssl/sha.h>

DEFINE_LOG_CATEGORY_STATIC(LogMattekarRenditionDiscovery, Log, All);

namespace
{
	void AppendU32(TArray<uint8>& Out, uint32 Value)
	{
		Out.Add(static_cast<uint8>(Value));
		Out.Add(static_cast<uint8>(Value >> 8));
		Out.Add(static_cast<uint8>(Value >> 16));
		Out.Add(static_cast<uint8>(Value >> 24));
	}

	FString Hex(TArrayView<const uint8> Bytes)
	{
		static constexpr TCHAR Digits[] = TEXT("0123456789abcdef");
		FString Result;
		Result.Reserve(Bytes.Num() * 2);
		for (uint8 Byte : Bytes)
		{
			Result.AppendChar(Digits[Byte >> 4]);
			Result.AppendChar(Digits[Byte & 0x0F]);
		}
		return Result;
	}

	bool DecodeDiscoveryHex32(const FString& Text, TArray<uint8>& Out)
	{
		if (Text.Len() != 64)
		{
			return false;
		}
		Out.Reset(32);
		for (int32 Index = 0; Index < 64; Index += 2)
		{
			auto Nibble = [](TCHAR Character) -> int32
			{
				if (Character >= '0' && Character <= '9') { return Character - '0'; }
				if (Character >= 'a' && Character <= 'f') { return Character - 'a' + 10; }
				return -1;
			};
			const int32 High = Nibble(Text[Index]);
			const int32 Low = Nibble(Text[Index + 1]);
			if (High < 0 || Low < 0)
			{
				return false;
			}
			Out.Add(static_cast<uint8>((High << 4) | Low));
		}
		return true;
	}

	FString Sha256(TArrayView<const uint8> Bytes)
	{
		uint8 Digest[SHA256_DIGEST_LENGTH];
		SHA256(Bytes.GetData(), Bytes.Num(), Digest);
		return Hex(MakeArrayView(Digest, SHA256_DIGEST_LENGTH));
	}

	int32 CompareDiscoveryBytes(TArrayView<const uint8> Left, TArrayView<const uint8> Right)
	{
		const int32 Common = FMath::Min(Left.Num(), Right.Num());
		for (int32 Index = 0; Index < Common; ++Index)
		{
			if (Left[Index] != Right[Index])
			{
				return Left[Index] < Right[Index] ? -1 : 1;
			}
		}
		return Left.Num() == Right.Num() ? 0 : (Left.Num() < Right.Num() ? -1 : 1);
	}

	void AppendProviderDiagnostic(FString& OutDiagnostic, const FString& Message)
	{
		static constexpr int32 MaxDiagnosticCharacters = 4096;
		if (OutDiagnostic.Len() >= MaxDiagnosticCharacters) { return; }
		if (!OutDiagnostic.IsEmpty()) { OutDiagnostic += TEXT("; "); }
		OutDiagnostic += Message.Left(MaxDiagnosticCharacters - OutDiagnostic.Len());
	}

	struct FResolvedDependencyBinding
	{
		FString Label;
		TArray<uint8> BundleKey;
		uint8 Rendition = 0;
		FString PackContentId;
		FString ProviderCandidateId;
		int32 ChildNodeIndex = INDEX_NONE;
	};

	bool ResolvedDependencyLess(
		const FResolvedDependencyBinding& Left,
		const FResolvedDependencyBinding& Right)
	{
		const int32 LabelCompare = Left.Label.Compare(Right.Label, ESearchCase::CaseSensitive);
		if (LabelCompare != 0) { return LabelCompare < 0; }
		const int32 KeyCompare = CompareDiscoveryBytes(Left.BundleKey, Right.BundleKey);
		if (KeyCompare != 0) { return KeyCompare < 0; }
		if (Left.Rendition != Right.Rendition) { return Left.Rendition < Right.Rendition; }
		const int32 PackCompare = Left.PackContentId.Compare(
			Right.PackContentId, ESearchCase::CaseSensitive);
		if (PackCompare != 0) { return PackCompare < 0; }
		return Left.ProviderCandidateId.Compare(
			Right.ProviderCandidateId, ESearchCase::CaseSensitive) < 0;
	}

	bool ProviderCandidateId(
		TArrayView<const uint8> CandidateCoreId,
		const FString& PackContentId,
		TConstArrayView<FResolvedDependencyBinding> Dependencies,
		FString& OutProviderCandidateId)
	{
		TArray<uint8> PackContentBytes;
		if (CandidateCoreId.Num() != SHA256_DIGEST_LENGTH ||
			!DecodeDiscoveryHex32(PackContentId, PackContentBytes) ||
			Dependencies.Num() > static_cast<int32>(FMattekarRenditionLimits::GraphEdges))
		{
			return false;
		}
		TArray<uint8> Preimage;
		static constexpr ANSICHAR Domain[] = "MattekarProviderCandidateV1";
		Preimage.Append(reinterpret_cast<const uint8*>(Domain), UE_ARRAY_COUNT(Domain) - 1);
		Preimage.Add(0);
		AppendU32(Preimage, 3 + Dependencies.Num());
		auto AddField = [&Preimage](TArrayView<const uint8> Field)
		{
			AppendU32(Preimage, Field.Num());
			Preimage.Append(Field.GetData(), Field.Num());
		};
		AddField(CandidateCoreId);
		AddField(PackContentBytes);
		TArray<uint8> DependencyCount;
		AppendU32(DependencyCount, Dependencies.Num());
		AddField(DependencyCount);
		for (const FResolvedDependencyBinding& Dependency : Dependencies)
		{
			TArray<uint8> PackBytes;
			TArray<uint8> ProviderBytes;
			if (!DecodeDiscoveryHex32(Dependency.PackContentId, PackBytes) ||
				!DecodeDiscoveryHex32(Dependency.ProviderCandidateId, ProviderBytes))
			{
				return false;
			}
			TArray<uint8> Row;
			const FTCHARToUTF8 LabelUtf8(*Dependency.Label);
			AppendU32(Row, LabelUtf8.Length());
			Row.Append(reinterpret_cast<const uint8*>(LabelUtf8.Get()), LabelUtf8.Length());
			AppendU32(Row, Dependency.BundleKey.Num());
			Row.Append(Dependency.BundleKey);
			Row.Add(Dependency.Rendition);
			Row.Append(PackBytes);
			Row.Append(ProviderBytes);
			AddField(Row);
		}
		OutProviderCandidateId = Sha256(Preimage);
		return true;
	}

	struct FProviderNode
	{
		const FMattekarRenditionPackStatus* Pack = nullptr;
		const FMattekarRenditionCatalogSummary* Catalog = nullptr;
		const FMattekarRenditionCatalogSummary::FRuntimeCandidate* Candidate = nullptr;
		const FMattekarCandidateRepresentationsV2* Representations = nullptr;
		FString ProviderCandidateId;
		TArray<FMattekarRenditionProviderObject> BundleObjects;
		uint8 VisitState = 0;
		bool bUsable = false;
		int32 AuthorityPriority = -1;
	};

	struct FDiscoveryDigestKey32
	{
		uint8 Data[SHA256_DIGEST_LENGTH] = {};

		static bool FromBytes(TArrayView<const uint8> Value, FDiscoveryDigestKey32& OutKey)
		{
			if (Value.Num() != SHA256_DIGEST_LENGTH)
			{
				return false;
			}
			FMemory::Memcpy(OutKey.Data, Value.GetData(), SHA256_DIGEST_LENGTH);
			return true;
		}

		bool operator==(const FDiscoveryDigestKey32& Other) const
		{
			return FMemory::Memcmp(Data, Other.Data, SHA256_DIGEST_LENGTH) == 0;
		}

		friend uint32 GetTypeHash(const FDiscoveryDigestKey32& Key)
		{
			uint64 Head = 0;
			FMemory::Memcpy(&Head, Key.Data, sizeof(Head));
			return ::GetTypeHash(Head);
		}
	};

	// Projects every accepted, authorized, fully covered runtime candidate into a provider
	// node with its authority priority. False (OutDiagnostic set) on a malformed projection
	// or when the snapshot exceeds the graph bounds.
	bool ProjectDiscoveryProviderNodes(
		TConstArrayView<FMattekarRenditionPackStatus> Packs,
		TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs,
		bool bAllowDevelopmentPreview,
		const FMattekarRenditionAuthorityPolicySummary& Authority,
		TArray<FProviderNode>& OutNodes,
		uint64& OutDependencyEdges,
		FString& OutDiagnostic)
	{
		int32 EstimatedNodes = 0;
		for (int32 PackIndex = 0; PackIndex < Packs.Num(); ++PackIndex)
		{
			const FMattekarRenditionPackStatus& Pack = Packs[PackIndex];
			const bool bAuthorizedRole = Pack.Role != EMattekarRenditionPackRole::Development ||
				bAllowDevelopmentPreview;
			if (Pack.State == EMattekarRenditionPackState::Accepted && bAuthorizedRole)
			{
				EstimatedNodes += Catalogs[PackIndex].RuntimeCandidates.Num();
			}
		}
		OutNodes.Reserve(EstimatedNodes);
		for (int32 PackIndex = 0; PackIndex < Packs.Num(); ++PackIndex)
		{
			const FMattekarRenditionPackStatus& Pack = Packs[PackIndex];
			const FMattekarRenditionCatalogSummary& Catalog = Catalogs[PackIndex];
			const bool bAuthorizedRole = Pack.Role != EMattekarRenditionPackRole::Development ||
				bAllowDevelopmentPreview;
			if (Pack.State != EMattekarRenditionPackState::Accepted || !bAuthorizedRole)
			{
				continue;
			}
			TMap<FDiscoveryDigestKey32, const FMattekarCandidateRepresentationsV2*> RepresentationsBySemanticId;
			RepresentationsBySemanticId.Reserve(Catalog.RepresentationCandidates.Num());
			for (const FMattekarCandidateRepresentationsV2& Representations :
				Catalog.RepresentationCandidates)
			{
				FDiscoveryDigestKey32 Key;
				if (FDiscoveryDigestKey32::FromBytes(Representations.SemanticCandidateCoreId, Key))
				{
					RepresentationsBySemanticId.Add(Key, &Representations);
				}
			}
			for (const FMattekarRenditionCatalogSummary::FRuntimeCandidate& Candidate :
				Catalog.RuntimeCandidates)
			{
				// Every produced rendition is eligible here. Authority and the candidate's
				// compatibility tuples decide whether it can serve a particular request.
				if (Candidate.Coverage != 1)
				{
					continue;
				}
				if (Candidate.CandidateCoreId.Num() != SHA256_DIGEST_LENGTH ||
					!Catalog.CanonicalKeys.IsValidIndex(Candidate.BundleKeyIndex) ||
					!Catalog.Strings.IsValidIndex(Candidate.RecipeStringIndex) ||
					Candidate.Members.IsEmpty())
				{
					OutDiagnostic = FString::Printf(
						TEXT("accepted pack %s has an invalid runtime candidate projection"),
						*Pack.PackId);
					return false;
				}
				FProviderNode& Node = OutNodes.AddDefaulted_GetRef();
				Node.Pack = &Pack;
				Node.Catalog = &Catalog;
				Node.Candidate = &Candidate;
				FDiscoveryDigestKey32 CandidateKey;
				if (FDiscoveryDigestKey32::FromBytes(Candidate.CandidateCoreId, CandidateKey))
				{
					if (const FMattekarCandidateRepresentationsV2* const* Found =
						RepresentationsBySemanticId.Find(CandidateKey))
					{
						Node.Representations = *Found;
					}
				}
				if (Node.Representations == nullptr && Catalog.SchemaVersion == 2)
				{
					OutDiagnostic = TEXT("schema-v2 provider candidate has no representation closure");
					return false;
				}
				Node.AuthorityPriority = 1;
				for (const FMattekarRenditionCatalogSummary::FRuntimeBundleMember& Member :
					Candidate.Members)
				{
					if (!Catalog.RuntimeRecords.IsValidIndex(Member.RecordIndex))
					{
						OutDiagnostic = TEXT("accepted catalog has an invalid authority member projection");
						return false;
					}
					const FMattekarRenditionCatalogSummary::FRuntimeRecord& Record =
						Catalog.RuntimeRecords[Member.RecordIndex];
					if (!Catalog.CanonicalKeys.IsValidIndex(Record.TargetKeyIndex))
					{
						OutDiagnostic = TEXT("accepted catalog has an invalid authority target projection");
						return false;
					}
					const int32 Priority = Authority.EvaluateProvider(
						Catalog.CanonicalKeys[Record.TargetKeyIndex], Record.Family,
						Record.Rendition, static_cast<uint8>(Pack.Role),
						bAllowDevelopmentPreview);
					if (Priority < 0)
					{
						Node.AuthorityPriority = -1;
						break;
					}
					Node.AuthorityPriority = FMath::Min(Node.AuthorityPriority, Priority);
				}
				if (Node.AuthorityPriority < 0)
				{
					OutNodes.Pop(EAllowShrinking::No);
					continue;
				}
				OutDependencyEdges += Candidate.Dependencies.Num();
				if (OutNodes.Num() > static_cast<int32>(FMattekarRenditionLimits::GraphNodes) ||
					OutDependencyEdges > FMattekarRenditionLimits::GraphEdges)
				{
					OutDiagnostic = TEXT("provider snapshot exceeds graph bounds");
					return false;
				}
			}
		}
		return true;
	}

	// Binds each of Node's dependencies to its unique highest-priority provider, resolving
	// that provider first. False when Node is quarantined or (bOutFatalProjectionError set)
	// the catalog projection is malformed; either way Node's visit state is final.
	bool ResolveDiscoveryProviderDependencies(
		const TArray<FProviderNode>& Nodes,
		const TMap<FString, TArray<int32>>& NodesByBundleKeyDigest,
		FProviderNode& Node,
		int32 Depth,
		const TFunction<bool(int32, int32)>& ResolveNode,
		TArray<FResolvedDependencyBinding>& OutBindings,
		bool& bOutFatalProjectionError,
		FString& OutDiagnostic)
	{
		for (const FMattekarRenditionCatalogSummary::FRuntimeDependency& Dependency :
			Node.Candidate->Dependencies)
		{
			if (!Node.Catalog->CanonicalKeys.IsValidIndex(Dependency.BundleKeyIndex) ||
				!Node.Catalog->Strings.IsValidIndex(Dependency.LabelStringIndex))
			{
				OutDiagnostic = TEXT("accepted catalog has an invalid runtime dependency projection");
				bOutFatalProjectionError = true;
				Node.VisitState = 2;
				return false;
			}
			const TArray<uint8>& RequiredKey =
				Node.Catalog->CanonicalKeys[Dependency.BundleKeyIndex];
			int32 WinningPriority = -1;
			int32 WinningCount = 0;
			int32 Winner = INDEX_NONE;
			const TArray<int32>* CandidateIndices =
				NodesByBundleKeyDigest.Find(Sha256(RequiredKey));
			if (CandidateIndices)
			{
				for (int32 CandidateIndex : *CandidateIndices)
				{
					const FProviderNode& CandidateNode = Nodes[CandidateIndex];
					if (CandidateNode.Candidate->Rendition < Dependency.MinimumRendition ||
						CandidateNode.Candidate->Rendition > Dependency.MaximumRendition ||
						CandidateNode.Catalog->CanonicalKeys[
							CandidateNode.Candidate->BundleKeyIndex] != RequiredKey)
					{
						continue;
					}
					const int32 Priority = CandidateNode.AuthorityPriority;
					if (Priority > WinningPriority)
					{
						WinningPriority = Priority;
						WinningCount = 1;
						Winner = CandidateIndex;
					}
					else if (Priority == WinningPriority)
					{
						++WinningCount;
					}
				}
			}
			if (Winner == INDEX_NONE || WinningCount != 1 ||
				!ResolveNode(Winner, Depth + 1))
			{
				AppendProviderDiagnostic(OutDiagnostic, FString::Printf(
					TEXT("quarantined provider %s: dependency %s is missing, ambiguous, or unusable"),
					*Node.Pack->PackId,
					*Node.Catalog->Strings[Dependency.LabelStringIndex]));
				Node.VisitState = 2;
				Node.bUsable = false;
				return false;
			}
			const FProviderNode& Child = Nodes[Winner];
			OutBindings.Add({
				Node.Catalog->Strings[Dependency.LabelStringIndex],
				RequiredKey,
				Child.Candidate->Rendition,
				Child.Pack->ContentId,
				Child.ProviderCandidateId,
				Winner,
			});
		}
		return true;
	}

	// Appends Node's own bundle members as provider objects. False (bOutFatalProjectionError
	// set) when the catalog projection of a member is malformed.
	bool ProjectDiscoveryProviderBundleObjects(
		FProviderNode& Node,
		bool& bOutFatalProjectionError,
		FString& OutDiagnostic)
	{
		for (const FMattekarRenditionCatalogSummary::FRuntimeBundleMember& Member :
			Node.Candidate->Members)
		{
			if (!Node.Catalog->RuntimeRecords.IsValidIndex(Member.RecordIndex))
			{
				OutDiagnostic = TEXT("accepted catalog has an invalid runtime member projection");
				bOutFatalProjectionError = true;
				Node.VisitState = 2;
				return false;
			}
			const FMattekarRenditionCatalogSummary::FRuntimeRecord& Record =
				Node.Catalog->RuntimeRecords[Member.RecordIndex];
			if (!Node.Catalog->CanonicalKeys.IsValidIndex(Record.PayloadKeyIndex) ||
				!Node.Catalog->CanonicalKeys.IsValidIndex(Record.TargetKeyIndex) ||
				!Node.Catalog->Strings.IsValidIndex(Record.ExpectedClassIndex) ||
				!Node.Catalog->Strings.IsValidIndex(Record.ProvidesContractStringIndex) ||
				Record.FirstPathReference > static_cast<uint32>(Node.Catalog->PathReferences.Num()) ||
				Record.PathCount > static_cast<uint32>(Node.Catalog->PathReferences.Num()) -
					Record.FirstPathReference)
			{
				OutDiagnostic = TEXT("accepted catalog has an invalid runtime object projection");
				bOutFatalProjectionError = true;
				Node.VisitState = 2;
				return false;
			}
			FMattekarRenditionProviderObject Object;
			Object.SemanticCoreId.Append(Record.RecordCoreId);
			Object.PayloadKey = Node.Catalog->CanonicalKeys[Record.PayloadKeyIndex];
			Object.TargetKey = Node.Catalog->CanonicalKeys[Record.TargetKeyIndex];
			Object.TargetCompositePreimage =
				Node.Catalog->CompositePreimages[Record.TargetKeyIndex];
			Object.ExpectedClass = Node.Catalog->Strings[Record.ExpectedClassIndex];
			Object.ProvidesContract =
				Node.Catalog->Strings[Record.ProvidesContractStringIndex];
			Object.ProvidesContractRevision = Record.ProvidesContractRevision;
			Object.Relation = Record.Relation;
			Object.Family = static_cast<EMattekarRenditionFamily>(Record.Family);
			Object.Rendition = static_cast<EMattekarRenditionChoiceV1>(Record.Rendition);
			Object.bRequired = Member.Kind == 0;
			for (uint32 PathOffset = 0; PathOffset < Record.PathCount; ++PathOffset)
			{
				const uint32 StringIndex = Node.Catalog->PathReferences[
					Record.FirstPathReference + PathOffset];
				if (!Node.Catalog->Strings.IsValidIndex(StringIndex))
				{
					OutDiagnostic = TEXT("accepted catalog has an invalid runtime path projection");
					bOutFatalProjectionError = true;
					Node.VisitState = 2;
					return false;
				}
				Object.ObjectPaths.Add(Node.Catalog->Strings[StringIndex]);
			}
			Node.BundleObjects.Add(MoveTemp(Object));
		}
		return true;
	}

	// Emits one provider record for each of a usable node's members that covers the
	// candidate's rendition in its coverage role.
	void AppendDiscoveryProviderRecords(
		const FProviderNode& Node,
		TArray<FMattekarRenditionProviderRecord>& OutProviders)
	{
		const FMattekarRenditionProviderObjectCollection SharedBundleObjects(
			Node.BundleObjects);
		for (const FMattekarRenditionCatalogSummary::FRuntimeBundleMember& Member :
			Node.Candidate->Members)
		{
			const FMattekarRenditionCatalogSummary::FRuntimeRecord& Record =
				Node.Catalog->RuntimeRecords[Member.RecordIndex];
			if (Record.Rendition != Node.Candidate->Rendition || Record.Coverage != 1 ||
				Record.CoverageRole != Member.CoverageRole)
			{
				continue;
			}
			FMattekarRenditionProviderRecord Provider;
			Provider.SemanticCandidateCoreId.Append(Node.Candidate->CandidateCoreId);
			Provider.PayloadKey = Node.Catalog->CanonicalKeys[Record.PayloadKeyIndex];
			Provider.TargetKey = Node.Catalog->CanonicalKeys[Record.TargetKeyIndex];
			Provider.TargetCompositePreimage =
				Node.Catalog->CompositePreimages[Record.TargetKeyIndex];
			Provider.ExpectedClass = Node.Catalog->Strings[Record.ExpectedClassIndex];
			Provider.ProvidesContract =
				Node.Catalog->Strings[Record.ProvidesContractStringIndex];
			Provider.ProvidesContractRevision = Record.ProvidesContractRevision;
			Provider.Relation = Record.Relation;
			for (uint32 PathOffset = 0; PathOffset < Record.PathCount; ++PathOffset)
			{
				Provider.ObjectPaths.Add(Node.Catalog->Strings[
					Node.Catalog->PathReferences[Record.FirstPathReference + PathOffset]]);
			}
			Provider.PackId = Node.Pack->PackId;
			Provider.ProviderCandidateId = Node.ProviderCandidateId;
			Provider.BundleKey =
				Node.Catalog->CanonicalKeys[Node.Candidate->BundleKeyIndex];
			Provider.Recipe = Node.Catalog->Strings[Node.Candidate->RecipeStringIndex];
			Provider.RecipeRevision = Node.Candidate->RecipeRevision;
			Provider.BundleFamilyMask = Node.Candidate->FamilyMask;
			for (const FMattekarRenditionCatalogSummary::FRuntimeCompatibility& Row :
				Node.Candidate->Compatibility)
			{
				FMattekarRenditionCompatibilityTuple& Tuple =
					Provider.Compatibility.AddDefaulted_GetRef();
				for (int32 FamilyIndex = 0; FamilyIndex < 8; ++FamilyIndex)
				{
					Tuple.Requested.Families[FamilyIndex] =
						static_cast<EMattekarRenditionChoiceV1>(Row.Requested[FamilyIndex]);
					Tuple.Effective.Families[FamilyIndex] =
						static_cast<EMattekarRenditionChoiceV1>(Row.Effective[FamilyIndex]);
				}
			}
			Provider.BundleObjects = SharedBundleObjects;
			Provider.Role = Node.Pack->Role;
			Provider.Family = static_cast<EMattekarRenditionFamily>(Record.Family);
			Provider.Rendition = static_cast<EMattekarRenditionChoiceV1>(Record.Rendition);
			Provider.AuthorityPriority = static_cast<int8>(Node.AuthorityPriority);
			if (Node.Representations != nullptr)
			{
				Provider.Representations = *Node.Representations;
			}
			OutProviders.Add(MoveTemp(Provider));
		}
	}

	bool BuildProviderRecords(
		TConstArrayView<FMattekarRenditionPackStatus> Packs,
		TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs,
		bool bAllowDevelopmentPreview,
		const FMattekarRenditionAuthorityPolicySummary& Authority,
		TArray<FMattekarRenditionProviderRecord>& OutProviders,
		FString& OutDiagnostic)
	{
		const double ProjectionStarted = FPlatformTime::Seconds();
		OutProviders.Reset();
		OutDiagnostic.Reset();
		if (Packs.Num() != Catalogs.Num())
		{
			OutDiagnostic = TEXT("provider snapshot pack/catalog cardinality mismatch");
			return false;
		}
		TArray<FProviderNode> Nodes;
		uint64 DependencyEdges = 0;
		if (!ProjectDiscoveryProviderNodes(Packs, Catalogs, bAllowDevelopmentPreview, Authority,
				Nodes, DependencyEdges, OutDiagnostic))
		{
			return false;
		}
		UE_LOG(LogMattekarRenditionDiscovery, Display,
			TEXT("Rendition provider projection nodes: nodes=%d edges=%llu ms=%.3f"),
			Nodes.Num(), DependencyEdges,
			(FPlatformTime::Seconds() - ProjectionStarted) * 1000.0);
		const double DigestIndexStarted = FPlatformTime::Seconds();
		TMap<FString, TArray<int32>> NodesByBundleKeyDigest;
		if (DependencyEdges > 0)
		{
			NodesByBundleKeyDigest.Reserve(Nodes.Num());
			for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
			{
				const FProviderNode& Node = Nodes[NodeIndex];
				NodesByBundleKeyDigest.FindOrAdd(Sha256(
					Node.Catalog->CanonicalKeys[Node.Candidate->BundleKeyIndex])).Add(NodeIndex);
			}
		}
		UE_LOG(LogMattekarRenditionDiscovery, Display,
			TEXT("Rendition provider projection digest index: keys=%d ms=%.3f"),
			NodesByBundleKeyDigest.Num(),
			(FPlatformTime::Seconds() - DigestIndexStarted) * 1000.0);

		const double ResolveStarted = FPlatformTime::Seconds();
		uint64 ResolvedObjectRows = 0;
		if (DependencyEdges == 0)
		{
			struct FFlatNodeResult
			{
				bool bFatal = false;
				FString Diagnostic;
				TArray<FMattekarRenditionProviderRecord> Records;
			};
			TArray<FFlatNodeResult> Results;
			Results.SetNum(Nodes.Num());
			const TArray<FResolvedDependencyBinding> EmptyBindings;
			ParallelFor(Nodes.Num(), [&](int32 NodeIndex)
			{
				FProviderNode& Node = Nodes[NodeIndex];
				FFlatNodeResult& Result = Results[NodeIndex];
				if (!ProviderCandidateId(
						MakeArrayView(Node.Candidate->CandidateCoreId.GetData(),
							Node.Candidate->CandidateCoreId.Num()),
						Node.Pack->ContentId, EmptyBindings, Node.ProviderCandidateId))
				{
					Result.Diagnostic = FString::Printf(
						TEXT("accepted pack %s has an invalid provider candidate identity"),
						*Node.Pack->PackId);
					Result.bFatal = true;
					Node.VisitState = 2;
					return;
				}
				if (!ProjectDiscoveryProviderBundleObjects(Node, Result.bFatal, Result.Diagnostic))
				{
					return;
				}
				if (Node.BundleObjects.Num() <=
					static_cast<int32>(FMattekarRenditionLimits::ParticipantCacheEntries))
				{
					AppendDiscoveryProviderRecords(Node, Result.Records);
				}
				Node.VisitState = 2;
				Node.bUsable = true;
			});

			int32 TotalProviders = 0;
			for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
			{
				FProviderNode& Node = Nodes[NodeIndex];
				const FFlatNodeResult& Result = Results[NodeIndex];
				if (Result.bFatal)
				{
					OutDiagnostic = Result.Diagnostic;
					return false;
				}
				if (Node.BundleObjects.Num() >
						static_cast<int32>(FMattekarRenditionLimits::ParticipantCacheEntries) ||
					ResolvedObjectRows + Node.BundleObjects.Num() >
						FMattekarRenditionLimits::TotalCacheEntries)
				{
					AppendProviderDiagnostic(OutDiagnostic,
						TEXT("quarantined provider whose transitive object closure exceeds bounds"));
					Node.BundleObjects.Reset();
					Node.bUsable = false;
					continue;
				}
				ResolvedObjectRows += Node.BundleObjects.Num();
				TotalProviders += Result.Records.Num();
			}
			OutProviders.Reserve(TotalProviders);
			for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
			{
				if (!Nodes[NodeIndex].bUsable)
				{
					continue;
				}
				for (FMattekarRenditionProviderRecord& Record : Results[NodeIndex].Records)
				{
					OutProviders.Add(MoveTemp(Record));
				}
			}
		}
		else
		{
			bool bFatalProjectionError = false;
			TFunction<bool(int32, int32)> ResolveNode = [&](int32 NodeIndex, int32 Depth)
			{
				FProviderNode& Node = Nodes[NodeIndex];
				if (Node.VisitState == 2) { return Node.bUsable; }
				if (Node.VisitState == 1 || Depth > static_cast<int32>(FMattekarRenditionLimits::GraphDepth))
				{
					AppendProviderDiagnostic(OutDiagnostic,
						TEXT("quarantined provider dependency cycle or excessive depth"));
					Node.VisitState = 2;
					Node.bUsable = false;
					return false;
				}
				Node.VisitState = 1;
				TArray<FResolvedDependencyBinding> Bindings;
				if (!ResolveDiscoveryProviderDependencies(Nodes, NodesByBundleKeyDigest, Node, Depth,
						ResolveNode, Bindings, bFatalProjectionError, OutDiagnostic))
				{
					return false;
				}
				Bindings.Sort(ResolvedDependencyLess);
				for (int32 Index = 1; Index < Bindings.Num(); ++Index)
				{
					const FResolvedDependencyBinding& Previous = Bindings[Index - 1];
					const FResolvedDependencyBinding& Current = Bindings[Index];
					if (!ResolvedDependencyLess(Previous, Current) &&
						!ResolvedDependencyLess(Current, Previous))
					{
						AppendProviderDiagnostic(OutDiagnostic,
							TEXT("quarantined provider with duplicate resolved dependency"));
						Node.VisitState = 2;
						Node.bUsable = false;
						return false;
					}
				}
				if (!ProviderCandidateId(
						MakeArrayView(Node.Candidate->CandidateCoreId.GetData(),
							Node.Candidate->CandidateCoreId.Num()),
						Node.Pack->ContentId, Bindings, Node.ProviderCandidateId))
				{
					OutDiagnostic = FString::Printf(
						TEXT("accepted pack %s has an invalid provider candidate identity"),
						*Node.Pack->PackId);
					bFatalProjectionError = true;
					Node.VisitState = 2;
					return false;
				}
				if (!ProjectDiscoveryProviderBundleObjects(Node, bFatalProjectionError, OutDiagnostic))
				{
					return false;
				}
				for (const FResolvedDependencyBinding& Binding : Bindings)
				{
					Node.BundleObjects.Append(Nodes[Binding.ChildNodeIndex].BundleObjects);
				}
				if (Node.BundleObjects.Num() >
						static_cast<int32>(FMattekarRenditionLimits::ParticipantCacheEntries) ||
					ResolvedObjectRows + Node.BundleObjects.Num() >
						FMattekarRenditionLimits::TotalCacheEntries)
				{
					AppendProviderDiagnostic(OutDiagnostic,
						TEXT("quarantined provider whose transitive object closure exceeds bounds"));
					Node.BundleObjects.Reset();
					Node.VisitState = 2;
					Node.bUsable = false;
					return false;
				}
				ResolvedObjectRows += Node.BundleObjects.Num();
				Node.VisitState = 2;
				Node.bUsable = true;
				return true;
			};

			for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
			{
				if (!ResolveNode(NodeIndex, 1))
				{
					if (bFatalProjectionError) { return false; }
					continue;
				}
				const FProviderNode& Node = Nodes[NodeIndex];
				AppendDiscoveryProviderRecords(Node, OutProviders);
			}
		}
		UE_LOG(LogMattekarRenditionDiscovery, Display,
			TEXT("Rendition provider projection resolved: objects=%llu providers=%d resolve_ms=%.3f total_ms=%.3f"),
			ResolvedObjectRows, OutProviders.Num(),
			(FPlatformTime::Seconds() - ResolveStarted) * 1000.0,
			(FPlatformTime::Seconds() - ProjectionStarted) * 1000.0);
		return true;
	}

	bool LoadBounded(
		const FString& Path,
		int64 MaximumBytes,
		TArray<uint8>& Out,
		FString& OutError)
	{
		const int64 Bytes = IFileManager::Get().FileSize(*Path);
		if (Bytes < 0)
		{
			OutError = FString::Printf(TEXT("required file is missing: %s"), *Path);
			return false;
		}
		if (Bytes > MaximumBytes || Bytes > MAX_int32)
		{
			OutError = FString::Printf(TEXT("file exceeds its discovery bound: %s"), *Path);
			return false;
		}
		if (!FFileHelper::LoadFileToArray(Out, *Path) || Out.Num() != Bytes)
		{
			OutError = FString::Printf(TEXT("file could not be read completely: %s"), *Path);
			return false;
		}
		return true;
	}

	bool VerifySlot(
		const FString& Root,
		const FMattekarRenditionFileSlotSummary& Slot,
		int64 MaximumBytes,
		TArray<uint8>& Out,
		FString& OutError)
	{
		const FString Path = FPaths::Combine(Root, Slot.Name);
		if (!LoadBounded(Path, MaximumBytes, Out, OutError))
		{
			return false;
		}
		if (static_cast<uint64>(Out.Num()) != Slot.Bytes || Sha256(Out) != Slot.Sha256)
		{
			OutError = FString::Printf(TEXT("file does not match its accepted record: %s"), *Path);
			return false;
		}
		return true;
	}

	int32 CompareCanonicalKeys(
		TArrayView<const uint8> Left,
		TArrayView<const uint8> Right)
	{
		const int32 Common = FMath::Min(Left.Num(), Right.Num());
		for (int32 Index = 0; Index < Common; ++Index)
		{
			if (Left[Index] != Right[Index])
			{
				return Left[Index] < Right[Index] ? -1 : 1;
			}
		}
		return Left.Num() == Right.Num() ? 0 : (Left.Num() < Right.Num() ? -1 : 1);
	}

	int32 CountMergedKeys(
		const TArray<FMattekarRenditionCatalogSummary>& Catalogs,
		const TArray<FMattekarRenditionPackStatus>& Packs)
	{
		int32 Indices[3] = {};
		int32 Count = 0;
		TArray<uint8> Previous;
		while (true)
		{
			int32 LowestCatalog = INDEX_NONE;
			for (int32 CatalogIndex = 0; CatalogIndex < Catalogs.Num(); ++CatalogIndex)
			{
				if (!Packs.IsValidIndex(CatalogIndex) ||
					Packs[CatalogIndex].State != EMattekarRenditionPackState::Accepted ||
					!Catalogs[CatalogIndex].CanonicalKeys.IsValidIndex(Indices[CatalogIndex]))
				{
					continue;
				}
				if (LowestCatalog == INDEX_NONE || CompareCanonicalKeys(
					Catalogs[CatalogIndex].CanonicalKeys[Indices[CatalogIndex]],
					Catalogs[LowestCatalog].CanonicalKeys[Indices[LowestCatalog]]) < 0)
				{
					LowestCatalog = CatalogIndex;
				}
			}
			if (LowestCatalog == INDEX_NONE)
			{
				return Count;
			}
			const TArray<uint8>& Lowest =
				Catalogs[LowestCatalog].CanonicalKeys[Indices[LowestCatalog]];
			if (Previous.IsEmpty() || CompareCanonicalKeys(Previous, Lowest) != 0)
			{
				++Count;
				Previous = Lowest;
			}
			for (int32 CatalogIndex = 0; CatalogIndex < Catalogs.Num(); ++CatalogIndex)
			{
				if (Packs.IsValidIndex(CatalogIndex) &&
					Packs[CatalogIndex].State == EMattekarRenditionPackState::Accepted &&
					Catalogs[CatalogIndex].CanonicalKeys.IsValidIndex(Indices[CatalogIndex]) &&
					CompareCanonicalKeys(
						Catalogs[CatalogIndex].CanonicalKeys[Indices[CatalogIndex]], Lowest) == 0)
				{
					++Indices[CatalogIndex];
				}
			}
		}
	}

	bool ValidateEnvelopeCatalog(
		const FString& Root,
		uint8 Role,
		const FString& ExpectedPackId,
		const FString& ExpectedContentId,
		uint32 RequiredContractRevision,
		bool bRequireSchemaV2,
		const FMattekarRenditionFileSlotSummary& EnvelopeSlot,
		const FMattekarRenditionFileSlotSummary& CatalogSlot,
		FMattekarRenditionPackStatus& OutPack,
		FMattekarRenditionCatalogSummary& OutCatalog,
		FString& OutError,
		FMattekarRenditionEnvelopeSummary* OutEnvelope = nullptr)
	{
		TArray<uint8> EnvelopeBytes;
		TArray<uint8> CatalogBytes;
		if (!VerifySlot(Root, EnvelopeSlot,
				FMattekarRenditionP1Limits::MaxEnvelopeFileBytes, EnvelopeBytes, OutError) ||
			!VerifySlot(Root, CatalogSlot,
				FMattekarRenditionP1Limits::MaxCatalogFileBytes, CatalogBytes, OutError))
		{
			return false;
		}
		FMattekarRenditionEnvelopeSummary Envelope;
		const double ParseStarted = FPlatformTime::Seconds();
		if (!FMattekarRenditionCatalog::ParseEnvelope(
				EnvelopeBytes, CatalogBytes, Role, Envelope, OutError, &OutCatalog))
		{
			return false;
		}
		UE_LOG(LogMattekarRenditionDiscovery, Display,
			TEXT("Rendition catalog parse: role=%u bytes=%d keys=%d records=%d ms=%.3f"),
			Role, CatalogBytes.Num(), OutCatalog.CanonicalKeys.Num(),
			OutCatalog.RuntimeRecords.Num(),
			(FPlatformTime::Seconds() - ParseStarted) * 1000.0);
		if (Envelope.PackId != ExpectedPackId || Envelope.PackContentId != ExpectedContentId)
		{
			OutError = TEXT("record and envelope pack identities disagree");
			return false;
		}
		if (bRequireSchemaV2 &&
			(Envelope.SchemaVersion != 2 || OutCatalog.SchemaVersion != 2))
		{
			OutError = TEXT("content-contract revision 8 requires schema-v2 envelope and catalog");
			return false;
		}
		if (Envelope.ContentContractMin > RequiredContractRevision ||
			Envelope.ContentContractMax < RequiredContractRevision)
		{
			OutError = TEXT("pack content-contract range does not include the required revision");
			return false;
		}
		OutPack.State = EMattekarRenditionPackState::Accepted;
		OutPack.PackId = Envelope.PackId;
		OutPack.ContentId = Envelope.PackContentId;
		OutPack.CatalogHash = Envelope.CatalogHash;
		OutPack.KeyCount = OutCatalog.CanonicalKeys.Num();
		OutPack.RepresentationCandidateCount = OutCatalog.RepresentationCandidates.Num();
		for (const FMattekarCandidateRepresentationsV2& Candidate :
			OutCatalog.RepresentationCandidates)
		{
			for (const FMattekarRepresentationRouteV1& Route : Candidate.Routes)
			{
				if (Route.Kind == EMattekarRepresentationKind::RuntimeArchive)
				{
					++OutPack.RuntimeRouteCount;
				}
				else
				{
					++OutPack.CookedRouteCount;
				}
			}
		}
		if (OutEnvelope != nullptr)
		{
			*OutEnvelope = MoveTemp(Envelope);
		}
		return true;
	}

	bool DiscoverBase(
		const FString& Root,
		FMattekarRenditionPackStatus& OutPack,
		FMattekarRenditionCatalogSummary& OutCatalog,
		FMattekarRenditionAuthorityPolicySummary& OutAuthority,
		FMattekarRepresentationPolicyV1& OutRepresentationPolicy,
		FString& OutError)
	{
		OutAuthority = {};
		OutRepresentationPolicy = {};
		OutPack.Role = EMattekarRenditionPackRole::Base;
		OutPack.Root = Root;
		const FString ManifestPath = FPaths::Combine(Root, TEXT("rendition_manifest.json"));
		const FString EnvelopePath = FPaths::Combine(Root, TEXT("rendition_pack.json"));
		const FString CatalogPath = FPaths::Combine(Root, TEXT("rendition_catalog.bin"));
		if (IFileManager::Get().FileSize(*ManifestPath) < 0 &&
			IFileManager::Get().FileSize(*EnvelopePath) < 0 &&
			IFileManager::Get().FileSize(*CatalogPath) < 0)
		{
			return true;
		}
		TArray<uint8> ManifestBytes;
		FMattekarBaseManifestSummary Manifest;
		if (!LoadBounded(ManifestPath, FMattekarRenditionP1Limits::MaxRecordFileBytes,
				ManifestBytes, OutError) ||
			!FMattekarRenditionRecords::ParseBaseManifest(
				ManifestBytes, OutError, &Manifest))
		{
			return false;
		}
		if (Manifest.ContentContractRevision !=
			FMattekarRenditionP1Limits::ContentContractRevision)
		{
			OutError = TEXT("Base content-contract revision does not match the executable");
			return false;
		}
		FMattekarRenditionEnvelopeSummary Envelope;
		if (!ValidateEnvelopeCatalog(
				Root, 0, Manifest.PackId, Manifest.ContentId,
				FMattekarRenditionP1Limits::ContentContractRevision, true,
				Manifest.Envelope, Manifest.Catalog, OutPack, OutCatalog, OutError, &Envelope))
		{
			return false;
		}
		if (Manifest.ArtifactTableHash != Envelope.ArtifactTableHash)
		{
			OutError = TEXT("Base manifest artifact table does not match the envelope");
			return false;
		}
		TArray<uint8> AuthorityBytes;
		if (!VerifySlot(Root, Manifest.Authority,
				FMattekarRenditionP1Limits::MaxRecordFileBytes,
				AuthorityBytes, OutError))
		{
			return false;
		}
#if UE_BUILD_SHIPPING
		constexpr bool bForShipping = true;
#else
		constexpr bool bForShipping = false;
#endif
		if (!FMattekarRenditionRecords::ParseAuthorityPolicy(
				AuthorityBytes, bForShipping, OutError, &OutAuthority) ||
			OutAuthority.ContentContractRevision != Manifest.ContentContractRevision)
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("Base authority policy revision does not match the manifest");
			}
			return false;
		}
		TArray<uint8> RepresentationPolicyBytes;
		if (!VerifySlot(Root, Manifest.RepresentationPolicy,
				FMattekarRenditionP1Limits::MaxRecordFileBytes,
				RepresentationPolicyBytes, OutError) ||
			!FMattekarRenditionRecords::ParseRepresentationPolicy(
				RepresentationPolicyBytes, OutError, &OutRepresentationPolicy) ||
			OutRepresentationPolicy.DeclaredContentContractRevision !=
				Manifest.ContentContractRevision)
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("Base representation policy revision does not match the manifest");
			}
			return false;
		}
		return true;
	}

	bool DiscoverLocal(
		const FString& Root,
		bool bBootstrapValidated,
		FMattekarRenditionPackStatus& OutPack,
		FMattekarRenditionCatalogSummary& OutCatalog,
		FString& OutError)
	{
		OutPack.Role = EMattekarRenditionPackRole::Local;
		OutPack.Root = Root;
		const FString ActivePath = FPaths::Combine(Root, TEXT("active.json"));
		if (IFileManager::Get().FileSize(*ActivePath) < 0)
		{
			return true;
		}
		TArray<uint8> ActiveBytes;
		FMattekarActiveRecordSummary Active;
		if (!LoadBounded(ActivePath, FMattekarRenditionP1Limits::MaxRecordFileBytes,
				ActiveBytes, OutError) ||
			!FMattekarRenditionRecords::ParseActiveRecord(ActiveBytes, OutError, &Active))
		{
			return false;
		}
		TArray<uint8> InstallBytes;
		const FString InstallPath = FPaths::Combine(Root, Active.InstallRecordPath);
		FMattekarInstallRecordSummary Install;
		if (!LoadBounded(InstallPath, FMattekarRenditionP1Limits::MaxRecordFileBytes,
				InstallBytes, OutError) || Sha256(InstallBytes) != Active.InstallRecordSha256 ||
			!FMattekarRenditionRecords::ParseInstallRecord(InstallBytes, OutError, &Install))
		{
			if (OutError.IsEmpty()) { OutError = TEXT("active install-record digest mismatch"); }
			return false;
		}
		if (!Install.bComplete || Install.AcceptedContractRevision !=
				FMattekarRenditionP1Limits::LegacyLocalContentContractRevision ||
			Install.PackId != Active.PackId || Install.ContentId != Active.ContentId ||
			Install.CommitGeneration != Active.CommitGeneration)
		{
			OutError = TEXT("active and Complete install-record identities disagree");
			return false;
		}
		const FString SetRoot = FPaths::Combine(Root, Active.SetRelativePath);
		if (!ValidateEnvelopeCatalog(
				SetRoot, 1, Install.PackId, Install.ContentId,
				Install.AcceptedContractRevision, false,
				Install.Envelope, Install.Catalog, OutPack, OutCatalog, OutError))
		{
			return false;
		}
		if (OutCatalog.SchemaVersion != 1)
		{
			OutError = TEXT("ADR 0028 P4 Local activation requires schema-v1 catalog");
			return false;
		}
		// P0 requires complete ancestry plus the P4 install-lock/bootstrap handoff
		// before Local can enter an accepted runtime snapshot. P1 may inspect the
		// current set, but must not silently weaken that acceptance boundary.
		if (!bBootstrapValidated)
		{
			OutPack.State = EMattekarRenditionPackState::AwaitingBootstrap;
			OutPack.FailureReason = TEXT("P4 validated activation handoff is required");
		}
		return true;
	}

	bool DiscoverDevelopment(
		const FString& Root,
		FMattekarRenditionPackStatus& OutPack,
		FMattekarRenditionCatalogSummary& OutCatalog,
		FString& OutError)
	{
		OutPack.Role = EMattekarRenditionPackRole::Development;
		OutPack.Root = Root;
		if (Root.IsEmpty())
		{
			return true;
		}
		TArray<uint8> EnvelopeBytes;
		TArray<uint8> CatalogBytes;
		const FString EnvelopePath = FPaths::Combine(Root, TEXT("rendition_pack.json"));
		const FString CatalogPath = FPaths::Combine(Root, TEXT("rendition_catalog.bin"));
		if (!LoadBounded(EnvelopePath, FMattekarRenditionP1Limits::MaxEnvelopeFileBytes,
				EnvelopeBytes, OutError) ||
			!LoadBounded(CatalogPath, FMattekarRenditionP1Limits::MaxCatalogFileBytes,
				CatalogBytes, OutError))
		{
			return false;
		}
		FMattekarRenditionEnvelopeSummary Envelope;
		if (!FMattekarRenditionCatalog::ParseEnvelope(
			EnvelopeBytes, CatalogBytes, 2, Envelope, OutError, &OutCatalog))
		{
			return false;
		}
		if (Envelope.ContentContractMin >
				FMattekarRenditionP1Limits::ContentContractRevision ||
			Envelope.ContentContractMax <
				FMattekarRenditionP1Limits::ContentContractRevision)
		{
			OutError = TEXT("Development content-contract range does not include the executable");
			return false;
		}
		if (Envelope.SchemaVersion != 2 || OutCatalog.SchemaVersion != 2)
		{
			OutError = TEXT("Development revision 8 requires schema-v2 envelope and catalog");
			return false;
		}
		OutPack.State = EMattekarRenditionPackState::Accepted;
		OutPack.PackId = Envelope.PackId;
		OutPack.ContentId = Envelope.PackContentId;
		OutPack.CatalogHash = Envelope.CatalogHash;
		OutPack.KeyCount = OutCatalog.CanonicalKeys.Num();
		OutPack.RepresentationCandidateCount = OutCatalog.RepresentationCandidates.Num();
		for (const FMattekarCandidateRepresentationsV2& Candidate :
			OutCatalog.RepresentationCandidates)
		{
			for (const FMattekarRepresentationRouteV1& Route : Candidate.Routes)
			{
				if (Route.Kind == EMattekarRepresentationKind::RuntimeArchive)
				{
					++OutPack.RuntimeRouteCount;
				}
				else
				{
					++OutPack.CookedRouteCount;
				}
			}
		}
		return true;
	}

	bool SnapshotId(
		const TArray<FMattekarRenditionPackStatus>& Packs,
		FString& OutSnapshotId)
	{
		TArray<FMattekarRenditionPackStatus> Accepted;
		for (const FMattekarRenditionPackStatus& Pack : Packs)
		{
			if (Pack.State == EMattekarRenditionPackState::Accepted)
			{
				Accepted.Add(Pack);
			}
		}
		Accepted.Sort([](const auto& A, const auto& B)
		{
			if (A.Role != B.Role) { return A.Role < B.Role; }
			const int32 PackCompare = A.PackId.Compare(B.PackId, ESearchCase::CaseSensitive);
			return PackCompare != 0 ? PackCompare < 0 : A.ContentId < B.ContentId;
		});
		TArray<TArray<uint8>> Fields;
		TArray<uint8> Revision;
		AppendU32(Revision, FMattekarRenditionP1Limits::ContentContractRevision);
		Fields.Add(MoveTemp(Revision));
		TArray<uint8> Count;
		AppendU32(Count, Accepted.Num());
		Fields.Add(MoveTemp(Count));
		for (const FMattekarRenditionPackStatus& Pack : Accepted)
		{
			TArray<uint8> Row;
			Row.Add(static_cast<uint8>(Pack.Role));
			FTCHARToUTF8 PackUtf8(*Pack.PackId);
			AppendU32(Row, PackUtf8.Length());
			Row.Append(reinterpret_cast<const uint8*>(PackUtf8.Get()), PackUtf8.Length());
			TArray<uint8> ContentId;
			if (!DecodeDiscoveryHex32(Pack.ContentId, ContentId))
			{
				OutSnapshotId.Reset();
				return false;
			}
			Row.Append(ContentId);
			Fields.Add(MoveTemp(Row));
		}
		TArray<uint8> Preimage;
		static constexpr ANSICHAR Domain[] = "MattekarCatalogSnapshotV1";
		Preimage.Append(reinterpret_cast<const uint8*>(Domain), UE_ARRAY_COUNT(Domain) - 1);
		Preimage.Add(0);
		AppendU32(Preimage, Fields.Num());
		for (const TArray<uint8>& Field : Fields)
		{
			AppendU32(Preimage, Field.Num());
			Preimage.Append(Field);
		}
		OutSnapshotId = Sha256(Preimage);
		return true;
	}
}

bool FMattekarRenditionDiscovery::Discover(
	const FMattekarRenditionDiscoveryRoots& Roots,
	FMattekarRenditionStatusSnapshot& InOutStatus,
	FString& OutError,
	TArray<FMattekarRenditionProviderRecord>* OutProviders,
	FMattekarRepresentationPolicyV1* OutRepresentationPolicy)
{
	OutError.Reset();
	if (OutRepresentationPolicy != nullptr) { *OutRepresentationPolicy = {}; }
	InOutStatus.bRepresentationPolicyLoaded = false;
	InOutStatus.RepresentationPolicyScopeCount = 0;
	InOutStatus.RepresentationPolicyExactCount = 0;
	if (OutProviders)
	{
		OutProviders->Reset();
	}
	InOutStatus.Packs.Reset(3);
	TArray<FMattekarRenditionCatalogSummary> Catalogs;
	FMattekarRenditionAuthorityPolicySummary Authority;
	FMattekarRepresentationPolicyV1 RepresentationPolicy;
	bool bBaseAccepted = true;
	Catalogs.SetNum(3);
	InOutStatus.Packs.SetNum(3);
	bool bAccepted = true;
	auto Run = [&OutError, &bAccepted](
		auto DiscoverOne,
		const FString& Root,
		FMattekarRenditionPackStatus& Pack,
		FMattekarRenditionCatalogSummary& Catalog)
	{
		FString Error;
		if (!DiscoverOne(Root, Pack, Catalog, Error))
		{
			Pack.State = EMattekarRenditionPackState::Rejected;
			Pack.FailureReason = Error;
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += Error;
			bAccepted = false;
		}
	};
	FString LocalError;
	TFuture<bool> LocalFuture = Async(EAsyncExecution::ThreadPool, [&]()
	{
		return DiscoverLocal(Roots.LocalRoot, Roots.bLocalBootstrapValidated,
			InOutStatus.Packs[1], Catalogs[1], LocalError);
	});
	{
		FString Error;
		if (!DiscoverBase(
				Roots.BaseRoot, InOutStatus.Packs[0], Catalogs[0], Authority,
				RepresentationPolicy, Error))
		{
			InOutStatus.Packs[0].State = EMattekarRenditionPackState::Rejected;
			InOutStatus.Packs[0].FailureReason = Error;
			OutError += Error;
			bAccepted = false;
			bBaseAccepted = false;
		}
	}
	if (!LocalFuture.Get())
	{
		InOutStatus.Packs[1].State = EMattekarRenditionPackState::Rejected;
		InOutStatus.Packs[1].FailureReason = LocalError;
		if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
		OutError += LocalError;
		bAccepted = false;
	}
	if (InOutStatus.Packs[0].State == EMattekarRenditionPackState::Accepted)
	{
		InOutStatus.bRepresentationPolicyLoaded = true;
		InOutStatus.RepresentationPolicyScopeCount = RepresentationPolicy.Scopes.Num();
		InOutStatus.RepresentationPolicyExactCount = RepresentationPolicy.Exact.Num();
		if (OutRepresentationPolicy != nullptr)
		{
			*OutRepresentationPolicy = RepresentationPolicy;
		}
	}
	Run(DiscoverDevelopment, Roots.DevelopmentRoot, InOutStatus.Packs[2], Catalogs[2]);
	if (OutProviders && !bBaseAccepted)
	{
		OutProviders->Reset();
	}
	else if (OutProviders)
	{
		FString ProviderDiagnostic;
		if (!BuildProviderRecords(
				InOutStatus.Packs, Catalogs, Roots.bAllowDevelopmentPreview, Authority,
				*OutProviders, ProviderDiagnostic))
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += ProviderDiagnostic;
			bAccepted = false;
			OutProviders->Reset();
		}
		else if (!ProviderDiagnostic.IsEmpty())
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += ProviderDiagnostic;
		}
	}
	const TStaticArray<uint8, 8> AvailableMasks = MergeAvailableMasks(InOutStatus.Packs, Catalogs);
	InOutStatus.MergedKeyCount = CountMergedKeys(Catalogs, InOutStatus.Packs);
	if (!SnapshotId(InOutStatus.Packs, InOutStatus.CatalogSnapshotId))
	{
		if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
		OutError += TEXT("accepted pack content identity is not lowercase SHA-256");
		bAccepted = false;
	}
	InOutStatus.Families.SetNum(8);
	for (int32 Family = 0; Family < 8; ++Family)
	{
		InOutStatus.Families[Family].Family =
			static_cast<EMattekarRenditionFamily>(Family);
		InOutStatus.Families[Family].AvailableMask = AvailableMasks[Family];
	}
	return bAccepted;
}

TStaticArray<uint8, 8> FMattekarRenditionDiscovery::MergeAvailableMasks(
	TConstArrayView<FMattekarRenditionPackStatus> Packs,
	TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs)
{
	// Classic bit 0 is the compiled-in presentation baseline, not a claim that every
	// semantic target has a catalog candidate. Per-target resolution can still be missing.
	// Higher bits are admitted only from accepted packs. Character P1 projects the installed
	// user-DAT manifest into Local providers before character residency.
	TStaticArray<uint8, 8> AvailableMasks(InPlace, 1);
	for (int32 Index = 0; Index < Packs.Num() && Index < Catalogs.Num(); ++Index)
	{
		if (Packs[Index].State == EMattekarRenditionPackState::Accepted)
		{
			for (int32 Family = 0; Family < 8; ++Family)
			{
				if (Catalogs[Index].FamilyRenditionMasks.IsValidIndex(Family))
				{
					AvailableMasks[Family] |= Catalogs[Index].FamilyRenditionMasks[Family];
				}
			}
		}
	}
	return AvailableMasks;
}

#if WITH_DEV_AUTOMATION_TESTS
bool FMattekarRenditionDiscovery::BuildProviderSnapshotForTesting(
	TConstArrayView<FMattekarRenditionPackStatus> Packs,
	TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs,
	bool bAllowDevelopmentPreview,
	TArray<FMattekarRenditionProviderRecord>& OutProviders,
	FString& OutDiagnostic,
	const FMattekarRenditionAuthorityPolicySummary* Authority)
{
	const FMattekarRenditionAuthorityPolicySummary Baseline;
	return BuildProviderRecords(
		Packs, Catalogs, bAllowDevelopmentPreview,
		Authority ? *Authority : Baseline, OutProviders, OutDiagnostic);
}
#endif
