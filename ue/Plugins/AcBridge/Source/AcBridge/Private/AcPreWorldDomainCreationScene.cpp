// The character creator's figure in its heritage's scene (#9476): the draft's look goes to UAcCharacterSceneDomain.

#include "AcPreWorldDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneFigure.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterSceneSpots.h"
#include "AcCharacterScreens.h"
#include "AcCore/AcStartingGear.h"
#include "AcNativeSessionTypes.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldScreen.h"
#include "Misc/Crc.h"

template <typename ElementType>
static uint32 HashCreationDress(const TArray<ElementType>& Elements, uint32 Seed)
{
	return FCrc::MemCrc32(Elements.GetData(), Elements.Num() * sizeof(ElementType), HashCombineFast(Seed, Elements.Num()));
}

/** How far a figure turns to look past the shield it holds up, and the other way past the crossbow it aims. */
static constexpr double GuardedTurn = 66.0;
static constexpr double AimingTurn = -31.0;
/** Retail's combat styles with an arrow on the bow and a quarrel in the crossbow. */
static constexpr uint32 BowCombat = 0x8000003Fu;
static constexpr uint32 CrossbowCombat = 0x80000041u;

/** The heritage whose scene is the starting town Area; 0 for a town with none. */
static uint32 FindTownHeritage(const FAcPreWorldCreationCatalogState& Catalog, uint32 Area)
{
	const FAcPreWorldCreationOptionState* Town = Catalog.Options.FindByPredicate(
		[Area](const FAcPreWorldCreationOptionState& Option)
		{
			return Option.Kind == AC_PREWORLD_CREATION_OPTION_START_AREA && Option.NativeIndex == Area;
		});
	return Town ? AcCharacterSceneSpots::FindTown(Town->Label) : 0u;
}

UAcCharacterSceneDomain* UAcPreWorldDomain::FindCreationScene() const
{
	return Subsystem && !RetailCreationScreen && AcCharacterScreens::IsEnabled()
		? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
}

void UAcPreWorldDomain::WantCreationPlaces(UAcCharacterSceneDomain& Scene, uint32 Place)
{
	// The step before the town's.
	static constexpr int32 TownsNearPage = 3;
	const bool bTownsNear = NativeCreation && NativeCreationPage >= TownsNearPage;
	const uint32 Wanted = Place * 2u + (bTownsNear ? 1u : 0u);
	if (Place == 0u || Wanted == CreationPlacesWanted)
	{
		return;
	}
	CreationPlacesWanted = Wanted;
	// Making a place ready slows the picture, so only what is likely next: the four towns, or the nearest heritages.
	static constexpr int32 AheadCount = 5;
	Scene.WantPlaces(AcCharacterSceneSpots::ListNearest(Place, bTownsNear), AheadCount);
}

void UAcPreWorldDomain::PointAtCreationPlace(UAcCharacterSceneDomain& Scene, bool bTowns)
{
	const int32 Choice = Screen && NativeCreation ? Screen->FindPointedChoice(
		bTowns ? EAcPreWorldCreationField::StartArea : EAcPreWorldCreationField::Heritage) : INDEX_NONE;
	const uint32 Place = Choice == INDEX_NONE ? 0u : bTowns
		? FindTownHeritage(Model->GetCreationCatalog(), static_cast<uint32>(Choice)) : static_cast<uint32>(Choice);
	if (Place != CreationPlacePointed)
	{
		CreationPlacePointed = Place;
		Scene.PointAt(Place);
	}
}

bool UAcPreWorldDomain::UpdateCreationScene(float Dt)
{
	UAcCharacterSceneDomain* Scene = FindCreationScene();
	if (!Scene)
	{
		return false;
	}
	if (EnteringCreatedId)
	{
		// The scene is the entry's from here: the figure stands on as it was made.
		return true;
	}
	Scene->SetCloseUp(CreationZoom->GetCloseness());
	static constexpr float TurnsPerSecond = 9.0f;
	const float Turned = FMath::Abs(CreationTurn) < 0.1f ? CreationTurn : CreationTurn * (1.0f - FMath::Exp(-Dt * TurnsPerSecond));
	Scene->TurnFigure(Turned);
	CreationTurn -= Turned;
	const FAcPreWorldCreationStateState& Draft = Model->GetCreationState();
	const uint32 Heritage = Draft.Echo.heritage_key;
	// From the choice of a town on, the figure stands in it.
	static constexpr int32 TownPage = 4;
	const uint32 Town = NativeCreation && NativeCreationPage >= TownPage
		? FindTownHeritage(Model->GetCreationCatalog(), GetPresentedCreation().start_area) : 0u;
	const uint32 Place = Town ? Town : Heritage;
	WantCreationPlaces(*Scene, Place);
	PointAtCreationPlace(*Scene, NativeCreation && NativeCreationPage >= TownPage);
	const bool bBareHeaded = bCreationBareHeaded && NativeCreation && Draft.Echo.headgear_style_index >= 0;
	if (bBareHeaded && (CreationBareHead.StateGeneration != Draft.StateGeneration ||
		CreationBareHead.CatalogGeneration != Draft.CatalogGeneration))
	{
		NativeCreation->CopyBareHeaded(CreationBareHead);
	}
	const FAcPreWorldCreationStateState& State = bBareHeaded && CreationBareHead.bPreviewValid ? CreationBareHead : Draft;
	// Every edit is a new state, and most (an attribute, a skill, the town) change nothing to see.
	uint32 Signature = HashCombineFast(Heritage, State.PreviewSetupId);
	Signature = HashCreationDress(State.PartSwaps, Signature);
	Signature = HashCreationDress(State.TextureOverrides, Signature);
	Signature = HashCreationDress(State.PaletteShifts, Signature);
	Signature = HashCreationDress(State.Palettes, Signature);
	const float Scale = NativeCreation ? NativeCreation->GetBodyScale() : 1.0f;
	Signature = HashCombineFast(Signature, GetTypeHash(Scale));
	// The pages about what the character can do show the weapon, the first two ready with it; the others the clothes.
	static constexpr int32 ProfessionPage = 1;
	static constexpr int32 SkillsPage = 2;
	static constexpr int32 SummaryPage = 5;
	const bool bReady = NativeCreationPage == ProfessionPage || NativeCreationPage == SkillsPage;
	AcCore::FStartingArms Arms = NativeCreation && (bReady || NativeCreationPage == SummaryPage)
		? FindCreationArms() : AcCore::FStartingArms();
	FAcCharacterSceneStance Stance;
	Stance.Style = bReady ? Arms.Style : 0u;
	if (bReady && Arms.bShield)
	{
		Stance.Turn = GuardedTurn;
	}
	else if (Stance.Style == CrossbowCombat)
	{
		Stance.Turn = AimingTurn;
	}
	CreationZoom->MakeRoomForBow(Stance.Style == BowCombat || Stance.Style == CrossbowCombat);
	if (!bReady)
	{
		Arms.AmmunitionClassId = 0u;
	}
	Signature = HashCombineFast(Signature, HashCombineFast(Arms.WeaponClassId * 2u + (Arms.bShield ? 1u : 0u), Stance.Style));
	Signature = FMath::Max(Signature, 1u);
	if (Signature == CreationSceneSignature && Scene->IsShowingLook())
	{
		if (Place != CreationScenePlace)
		{
			CreationScenePlace = Place;
			Scene->Show(Place);
		}
		return true;
	}
	CreationSceneSignature = Signature;
	CreationScenePlace = Place;
	FAcComposedLook Look;
	Look.Body.SetupId = State.PreviewSetupId;
	Look.Body.PartSwaps = State.PartSwaps;
	Look.Body.TextureOverrides = State.TextureOverrides;
	Look.Body.PaletteShifts = State.PaletteShifts;
	Look.Body.Palettes = State.Palettes;
	Look.Body.Signature = Signature;
	Look.Scale = Scale;
	ArmCreationFigure(Arms, Look, Stance);
	Scene->ShowLook(Place, Heritage, MoveTemp(Look), Stance);
	return true;
}

void UAcPreWorldDomain::FaceCreationCamera()
{
	const UAcCharacterSceneDomain* Scene = FindCreationScene();
	// UpdateCreationScene turns it there, the short way round.
	CreationTurn = Scene ? -Scene->GetFigureTurned() : 0.0f;
}

void UAcPreWorldDomain::RememberCreatedLook(const FAcNativeSessionUpdate& Update)
{
	UAcCharacterLookDomain* Looks = Subsystem ? Subsystem->GetDomain<UAcCharacterLookDomain>() : nullptr;
	const uint32 CharacterId = Update.Creation.CharacterId;
	const FAcNativeCharacter* Created = Update.Characters.FindByPredicate(
		[CharacterId](const FAcNativeCharacter& Character) { return Character.Id == CharacterId; });
	FAcCharacterLook Look;
	if (!Looks || !Created || !NativeCreation || !NativeCreation->CopyLook(Look.Look))
	{
		return;
	}
	Look.Name = Created->Name;
	Look.Look.CharacterId = CharacterId;
	Look.LastPlayedUtc = AcCharacterLooks::NeverPlayed;
	Looks->RememberCreated(Look);
}

void UAcPreWorldDomain::LeaveCreationScene()
{
	bCreationBareHeaded = false;
	if (CreationSceneSignature == 0)
	{
		return;
	}
	CreationSceneSignature = 0;
	CreationPlacesWanted = 0;
	CreationPlacePointed = 0;
	CreationTurn = 0.0f;
	CreationZoom->Close();
	if (UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr)
	{
		Scene->SetCloseUp(AcCharacterSceneFraming::FullFigure);
		Scene->PointAt(0u);
	}
}
