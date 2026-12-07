#include "AcSpellIconArt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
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
			return AcSpellIconArt::SpellArt(IconDid, ScarabLevel, Bitfield,
				[this](uint32 Did, bool bReversed) { return Get(Did, bReversed ? 1u : 0u); },
				[this](uint32 Did) { return Get(Did, 0u); });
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

	// While the icon is not resident nothing shows, so a slot never shows the bubble alone.
	Resolver.Missing.Add(Icon);
	const FAcUiItemArt Pending = Resolver.Art(Icon, 1, 0x0008u);
	TestTrue(TEXT("an icon not yet resident shows nothing"),
		Pending.Base == nullptr && Pending.Backdrop == nullptr && Pending.Overlay == nullptr);
	return true;
}

#endif
