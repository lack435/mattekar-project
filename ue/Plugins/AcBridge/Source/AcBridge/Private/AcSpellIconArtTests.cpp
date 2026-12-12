#include "AcSpellIconArt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// #2334: a spell's icon composes as retail's CompositeSpellIcon does: the scarab level's bubble, the icon
// (its Reversed fill for a Reversed spell) and the corner mark. A fake resolver hands out one texture per
// (DID, variant), so each layer says which record it came from.

namespace AcSpellIconArtTests
{
	struct FFakeResolver
	{
		TMap<uint64, TStrongObjectPtr<UTexture2D>> Textures;
		TSet<uint32> Missing;
		/** A higher rendition: the icon is one texture for every spell, with no red fill (#7821). */
		bool bHigherRendition = false;
		TStrongObjectPtr<UMaterialInterface> Rim{NewObject<UMaterialInstanceConstant>(GetTransientPackage())};
		UTexture2D* RimAskedFor = nullptr;
		UTexture2D* RimMask = nullptr;

		UTexture2D* Get(uint32 Did, uint32 Variant)
		{
			if (Missing.Contains(Did))
			{
				return nullptr;
			}
			const uint64 Key = (static_cast<uint64>(Variant) << 32) | Did;
			if (!Textures.Contains(Key))
			{
				Textures.Add(Key, TStrongObjectPtr<UTexture2D>(NewObject<UTexture2D>(GetTransientPackage())));
			}
			return Textures[Key].Get();
		}

		FAcUiItemArt Art(uint32 IconDid, int32 ScarabLevel, uint32 Bitfield)
		{
			RimAskedFor = nullptr;
			return AcSpellIconArt::SpellArt(IconDid, ScarabLevel, Bitfield,
				[this](uint32 Did, bool bReversed, bool& bOutReversedFill)
				{
					bOutReversedFill = bReversed && !bHigherRendition;
					return Get(Did, bOutReversedFill ? 1u : 0u);
				},
				[this](uint32 Did) { return Get(Did, 0u); },
				[this](UTexture2D& Icon, UTexture2D* Mark) -> UMaterialInterface*
				{
					RimAskedFor = &Icon;
					RimMask = Mark;
					return Rim.Get();
				});
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellIconArtTest,
	"Mattekar.UI.ActionBar.SpellIconArtComposesRetail",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellIconArtTest::RunTest(const FString& Parameters)
{
	using namespace AcSpellIconArtTests;
	FFakeResolver Resolver;
	const uint32 Icon = 0x060029C2u;

	// The bubble is keyed on the scarab level, through retail's table.
	FAcUiItemArt Art = Resolver.Art(Icon, 1, 0u);
	TestTrue(TEXT("scarab 1 has bubble 0x060013F4"), Art.Backdrop == Resolver.Get(0x060013F4u, 0u));
	Art = Resolver.Art(Icon, 8, 0u);
	TestTrue(TEXT("scarab 8 has bubble 0x06001F63"), Art.Backdrop == Resolver.Get(0x06001F63u, 0u));
	Art = Resolver.Art(Icon, 10, 0u);
	TestTrue(TEXT("scarab 10 has bubble 0x060067A6"), Art.Backdrop == Resolver.Get(0x060067A6u, 0u));
	TestNull(TEXT("scarab 0 has no bubble"), Resolver.Art(Icon, 0, 0u).Backdrop.Get());
	TestNull(TEXT("scarab 11 has no bubble"), Resolver.Art(Icon, 11, 0u).Backdrop.Get());

	// The corner mark: fellowship over self-targeted; a targeted spell has none.
	TestTrue(TEXT("self-targeted has mark 0x060013F3"),
		Resolver.Art(Icon, 3, 0x0008u).Overlay == Resolver.Get(0x060013F3u, 0u));
	TestTrue(TEXT("fellowship has mark 0x060030D7"),
		Resolver.Art(Icon, 3, 0x2008u).Overlay == Resolver.Get(0x060030D7u, 0u));
	TestNull(TEXT("a targeted spell has no mark"), Resolver.Art(Icon, 3, 0x0004u).Overlay.Get());

	// The icon: variant 1 (the Reversed red fill) for a Reversed spell, else variant 0.
	TestTrue(TEXT("a Reversed spell shows variant 1"),
		Resolver.Art(Icon, 3, 0x0011u).Base == Resolver.Get(Icon, 1u));
	TestTrue(TEXT("any other spell shows variant 0"),
		Resolver.Art(Icon, 3, 0x0004u).Base == Resolver.Get(Icon, 0u));
	TestNull(TEXT("the Classic red fill needs no rim"), Resolver.Art(Icon, 3, 0x0011u).EffectMaterial.Get());

	// #7821: a higher rendition's icon has no red fill; a Reversed spell draws the red rim round that icon.
	Resolver.bHigherRendition = true;
	const FAcUiItemArt Harmful = Resolver.Art(Icon, 3, 0x0011u);
	TestTrue(TEXT("a Reversed spell takes the rendition's icon"), Harmful.Base == Resolver.Get(Icon, 0u));
	TestTrue(TEXT("a Reversed spell without the fill wears the rim"), Harmful.EffectMaterial == Resolver.Rim.Get());
	TestTrue(TEXT("the rim traces that icon"), Resolver.RimAskedFor == Resolver.Get(Icon, 0u));
	TestEqual(TEXT("the rim draws past the icon's edge"), Harmful.EffectScale, AcSpellIconArt::ReversedRimScale);
	TestNull(TEXT("a targeted spell's rim leaves nothing out"), Resolver.RimMask);
	const FAcUiItemArt HarmfulSelf = Resolver.Art(Icon, 3, 0x0018u);
	TestTrue(TEXT("a self-targeted Reversed spell's rim leaves out the art under its mark"),
		HarmfulSelf.Overlay != nullptr && Resolver.RimMask == HarmfulSelf.Overlay);
	const FAcUiItemArt Beneficial = Resolver.Art(Icon, 3, 0x0004u);
	TestNull(TEXT("a beneficial spell wears no rim"), Beneficial.EffectMaterial.Get());
	TestEqual(TEXT("a beneficial spell's effect layer is the art's size"), Beneficial.EffectScale, 1.0f);
	Resolver.bHigherRendition = false;

	// While the icon is not resident nothing shows, so a slot never shows the bubble alone.
	Resolver.Missing.Add(Icon);
	const FAcUiItemArt Pending = Resolver.Art(Icon, 1, 0x0008u);
	TestTrue(TEXT("an icon not yet resident shows nothing"),
		Pending.Base == nullptr && Pending.Backdrop == nullptr && Pending.Overlay == nullptr);
	return true;
}

#endif
