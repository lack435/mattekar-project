#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UObject/SoftObjectPath.h"
#include "AcPreWorldArt.generated.h"

class UTexture2D;
class UAcRuntimeContentCacheDomain;
class UMattekarRenditionSubsystem;
class FAcPreWorldArtRenditionParticipant;
class FAcPreWorldArtRenditionOwnerPolicyTest;
class FAcPreWorldArtRenditionParticipantStateTest;
struct FAcPreWorldArtState;

/**
 * Retail character-creation presentation set (ADR 0020): the Dereth start-town map,
 * per-heritage and per-profession illustrations, the client's page taxonomy, and the
 * client-authored lore prose, imported from the DATs by datpipe's export-preworld-art
	 * pass into the accepted Local preworld_art.json artifact. Imported Classic package paths are
	 * intentionally not candidates.
 *
 * This is presentation only. The hidden client remains authoritative for which options
 * exist; the screen joins this art onto the published catalog by heritage key, template
 * index, and start-area index. An absent or malformed manifest leaves the model empty
 * and the screen falls back to text -- it never invents an option or a passage.
 */
struct FAcPreWorldArtAsset
{
	/** SHA-256 of the manifest JSON pointer, matching the catalog composite parameter. */
	FString PointerHash;
	FSoftObjectPath LegacyPath;

	bool IsValid() const
	{
		return PointerHash.Len() == 64 && LegacyPath.IsValid();
	}
};

struct FAcPreWorldArtOption
{
	FString Key;
	FString CatalogName;
	FString DisplayName;
	FString Tooltip;
	FString Lore;
	int32 HeritageKey = 0;
	int32 TemplateIndex = INDEX_NONE;
	FAcPreWorldArtAsset Illustration;
	FAcPreWorldArtAsset Icon;
};

struct FAcPreWorldArtTown
{
	FString Key;
	FString Name;
	FString Lore;
	int32 StartArea = INDEX_NONE;
	/** Marker centre in map-image pixels, so any presented size can scale it. */
	FIntPoint Marker = FIntPoint::ZeroValue;
};

struct FAcPreWorldArtMap
{
	FAcPreWorldArtAsset Image;
	FAcPreWorldArtAsset MarkerNormal;
	FAcPreWorldArtAsset MarkerSelected;
	FIntPoint Size = FIntPoint::ZeroValue;
	int32 MarkerSize = 0;
	TArray<FAcPreWorldArtTown> Towns;

	/**
	 * A map is only presentable with its image, both marker states, a pixel extent,
	 * a marker size to scale, and at least one town -- anything less would draw a
	 * map whose markers are invisible or unplaceable.
	 */
	bool IsValid() const
	{
		return Image.IsValid() && MarkerNormal.IsValid() &&
			MarkerSelected.IsValid() && Size.X > 0 && Size.Y > 0 &&
			MarkerSize > 0 && Towns.Num() > 0;
	}
};

/**
 * One (heritage, gender)'s appearance choices as the DATs' palette ids, each list in the client's own option
 * order, so a choice's native index is its place here (#2156). Plain data: the reader fills it.
 */
struct FAcPreWorldArtAppearanceBody
{
	int32 HeritageKey = 0;
	int32 GenderKey = 0;
	/** The skin's palette set (0x0F). */
	uint32 SkinSet = 0u;
	/** Each hair colour's palette set. */
	TArray<uint32> HairColorSets;
	/** Each eye colour's palette (0x04: an eye colour has no shade). */
	TArray<uint32> EyeColorPalettes;
	/**
	 * Per clothing slot (headgear, shirt, trousers, footwear: the style kinds 12..15 in order), per style,
	 * its colours' palette sets in the order the proposal's *_color_index counts them.
	 */
	TArray<TArray<uint32>> ClothingStyles[4];
};

/**
 * What each character-creation appearance choice looks like (#2156): every palette set's colour per shade
 * stop and every eye colour's colour, from the manifest's v2 appearance block. Presentation only: a lookup
 * whose list does not match the client's catalog is the screen's to refuse (it keeps its text rows). Every
 * lookup is all or nothing: a list with any colour missing comes back empty.
 */
class ACBRIDGE_API FAcPreWorldArtAppearance
{
public:
	bool IsEmpty() const { return Bodies.IsEmpty(); }
	void Reset();
	/** The reader's (and a test's) way in: a set's colour per stop, a palette's colour, a body. */
	void SetPaletteSet(uint32 SetId, TArray<FColor> Stops);
	void SetPalette(uint32 PaletteId, const FColor& Color);
	void AddBody(FAcPreWorldArtAppearanceBody Body);

	/** The skin's colour per shade stop. */
	TArray<FColor> FindSkinStops(int32 HeritageKey, int32 GenderKey) const;
	/** Each hair colour's colour per shade stop, in hair_color_index order. */
	TArray<TArray<FColor>> FindHairColors(int32 HeritageKey, int32 GenderKey) const;
	/** Each eye colour's colour, in eye_color_index order. */
	TArray<FColor> FindEyeColors(int32 HeritageKey, int32 GenderKey) const;
	/**
	 * A clothing style's colours, each its colour per shade stop, in its *_color_index order. StyleKind is the
	 * style's catalog kind (AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE .. FOOTWEAR_STYLE).
	 */
	TArray<TArray<FColor>> FindClothingColors(
		int32 HeritageKey, int32 GenderKey, uint32 StyleKind, int32 Style) const;

private:
	const FAcPreWorldArtAppearanceBody* FindBody(int32 HeritageKey, int32 GenderKey) const;
	/** Each set's stops, or empty when any one is missing. */
	TArray<TArray<FColor>> FindSets(TConstArrayView<uint32> SetIds) const;

	TMap<uint32, TArray<FColor>> PaletteSets;
	TMap<uint32, FColor> Palettes;
	TArray<FAcPreWorldArtAppearanceBody> Bodies;
};

struct FAcPreWorldArtPage
{
	FString Key;
	FString Name;
	FString Tooltip;
};

/**
 * Bridge-independent owner for the imported pre-world art model and its async
 * rendition-aware Texture2D cache. The metadata remains legacy-manifest-authored;
 * only its presentation paths are selected through ADR 0028.
 */
UCLASS()
class ACBRIDGE_API UAcPreWorldArtSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UAcPreWorldArtSubsystem();
	virtual ~UAcPreWorldArtSubsystem() override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void ReloadLocalArt();

	bool IsValid() const { return bValid; }
	const TArray<FAcPreWorldArtPage>& GetPages() const { return Pages; }
	const FAcPreWorldArtMap& GetMap() const { return Map; }
	/** The appearance choices' colours (#2156); empty for a v1 manifest or a malformed appearance block. */
	const FAcPreWorldArtAppearance& GetAppearance() const { return Appearance; }

	/** Heritage art for the client's published heritage key, or null. */
	const FAcPreWorldArtOption* FindHeritage(int32 HeritageKey) const;
	/** Profession art for the client's published template index, or null. */
	const FAcPreWorldArtOption* FindProfession(int32 TemplateIndex) const;
	/** Town art for the client's published start-area index, or null. */
	const FAcPreWorldArtTown* FindTown(int32 StartArea) const;
	UTexture2D* ResolveTexture(const FAcPreWorldArtAsset& Asset);
	/**
	 * Start loading every picture the character creator can show (each heritage's and profession's
	 * illustration and icon, the map and its markers), so flipping through choices finds them resident.
	 * The art cache keeps what it loads.
	 */
	void PreloadCreatorArt();
	/** True while the asset's texture is still on its way (a package load or a runtime build in flight). */
	bool IsTextureLoading(const FAcPreWorldArtAsset& Asset) const;
	uint64 GetGeneration() const;
	FSimpleMulticastDelegate& OnArtChanged() { return ArtChanged; }

#if WITH_DEV_AUTOMATION_TESTS
	/** Harness-only: whether the pre-world runtime art corpus opened (the runtime route is active). */
	bool IsRuntimeArtReady() const { return bRuntimeArtReady; }
	/** Harness-only: whether the opened pre-world corpus was admitted by an accepted Local set (C). */
	bool IsRuntimeArtProvenanceLocalSet() const { return bRuntimeArtProvenanceLocalSet; }
	/** Harness-only: whether a rendition transition is in flight. ResolveTexture deliberately defers
	 *  runtime adoption during a transition (the participant Prepare/Commit owns LoadedTextures then,
	 *  re-adopting on ArtChanged once it commits), so a live_consumer check taken mid-transition is
	 *  premature -- the proof waits for this to clear, like it waits for the worker build. */
	bool IsRenditionTransitionActive() const;
	/** Harness-only: drive the runtime prefix for one asset from a clean per-DID state and report what
	 *  happened (mirrors ResolveRuntimeItemIconForProof): bOutRuntime = resolved+pinned from the cache;
	 *  bOutPending = worker build still in flight; bOutBudgetFailure = typed budget retreat. */
	void ResolveRuntimePreWorldForProof(
		const FAcPreWorldArtAsset& Asset, bool& bOutRuntime, bool& bOutPending,
		bool& bOutBudgetFailure, UTexture2D*& OutRuntimeTexture);
#endif

private:
	void Load();
	void ResetModel();
	bool BuildTexturePlan(
		const FAcPreWorldArtAsset& Asset, int32 AttemptIndex,
		struct FAcPreWorldArtPlan& OutPlan);
	void BeginTextureLoad(const FAcPreWorldArtAsset& Asset, int32 AttemptIndex);
	void HandleTextureLoaded(FString PointerHash, FString CandidateIdentity,
		uint64 CatalogEpoch, int32 AttemptIndex);
	void RecordFailedCatalogCandidate(
		const FString& PointerHash, const FString& CandidateIdentity,
		uint64 CatalogEpoch);
	void RetryWithoutFailedCandidate(const FString& PointerHash, uint64 ResidentKey);
	void RepairCatalogEpoch(uint64 CatalogEpoch);
	void RebuildStrongTextures();
	void RegisterRenditionParticipant();
	void UnregisterRenditionParticipant();
	uint8 GetEffectiveInterfaceArtRendition() const;
	/** ADR 0033 P3 Interface Art: resolve the runtime pre-world texture for a built plan whose primary
	 *  object path names the retail 0x06 DID, or null if unavailable (pending, typed-failed, no DID
	 *  token, or the cache is not ready). Pin-on-resolve mirrors the item-icon route. */
	UTexture2D* ResolveRuntimePreWorldTexture(const struct FAcPreWorldArtPlan& Plan);
	void ArmRuntimeArtCache();
	void ResetRuntimeArtCache();

	bool bValid = false;
	TArray<FAcPreWorldArtPage> Pages;
	TArray<FAcPreWorldArtOption> Heritages;
	TArray<FAcPreWorldArtOption> Professions;
	FAcPreWorldArtMap Map;
	FAcPreWorldArtAppearance Appearance;
	TSharedPtr<FAcPreWorldArtState> State;
	FSimpleMulticastDelegate ArtChanged;

	/** ADR 0033 P3 Interface Art: game-instance-scoped runtime texture cache for the pre-world corpus.
	 *  This subsystem is alive during character creation before any UAcBridgeSubsystem (world) exists,
	 *  so the world-scoped by-key caches are unreachable; this one it owns and pumps itself. Keyed by
	 *  the retail 0x06 DID parsed from the resolved object path. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeArtCache = nullptr;
	bool bRuntimeArtReady = false;
	/** Milestone C: the pre-world corpus was resolved from an accepted Local set that admits it. */
	bool bRuntimeArtProvenanceLocalSet = false;
	/** Retail DIDs whose runtime texture is pinned for the session (bounded by the small corpus). */
	TSet<uint32> RuntimeArtPins;
	/** Retail DIDs whose runtime construction failed; they present the cooked path for the session. */
	TSet<uint32> FailedRuntimeArt;
	/** Assets whose last resolve found their runtime build still in flight (they count as loading). */
	TSet<FString> RuntimeArtInFlight;
	/** Per-frame Pump() driver -- a UGameInstanceSubsystem has no TickDomain of its own. */
	FTSTicker::FDelegateHandle RuntimeArtTickHandle;
	/** Last-observed runtime cache commit count; a change means a build landed, so ArtChanged is
	 *  broadcast to prompt consumers to re-resolve and pick up the now-resident runtime texture. */
	uint64 LastRuntimeArtGeneration = 0;
	/** Last-observed runtime cache failure count (load failures, rejections, request errors); a change
	 *  while a build is awaited re-resolves. */
	uint64 LastRuntimeArtFailures = 0;
	bool bLastRenditionTransitionActive = false;

	friend class FAcPreWorldArtRenditionParticipant;
	friend class FAcPreWorldArtRenditionOwnerPolicyTest;
	friend class FAcPreWorldArtRenditionParticipantStateTest;
};
