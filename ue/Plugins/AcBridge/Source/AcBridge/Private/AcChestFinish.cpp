#include "AcChestFinish.h"
#include "Containers/UnrealString.h"

static constexpr TCHAR ChestRoot[] = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/");
static FName ForbiddenFinish()
{
	return FName(TEXT("forbidden"));
}

static FName SetupFinish(const AcObject& Object)
{
	switch (Object.setup_id)
	{
	case AcChestFinish::ForbiddenChestSetup:
		return ForbiddenFinish();
	case 0x02000F7A:
		// The bridge publishes the class, not the ACE palette template. These are the two
		// template-39 classes in this family. The Embossed Chest shares their clothing base only.
		return (Object.weenie_class_id == 28047 || Object.weenie_class_id == 43031)
			? FName(TEXT("filigree_gold")) : FName(TEXT("filigree"));
	case 0x0200169B:
		return TEXT("reliquary");
	default:
		return NAME_None;
	}
}

FName AcChestFinish::Find(const AcObject& Object, const AcBridgeFrame& Frame, FName Previous)
{
	const FName Authored = SetupFinish(Object);
	if (!Authored.IsNone())
	{
		return Authored;
	}
	if (Object.setup_id != 0x0200007C && Object.setup_id != 0x02000A23)
	{
		return NAME_None;
	}
	constexpr uint32 FirstTexture = 0x05000A6E;
	uint32 Textures[3] = {};
	const uint32 Count = FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcTextureOverride& Change = Frame.overrides[Index];
		if (Change.object_id != Object.object_id) { continue; }
		const uint32 Slot = Change.old_tex - FirstTexture;
		if (Slot >= UE_ARRAY_COUNT(Textures) || Change.new_tex == 0) { return NAME_None; }
		if (Textures[Slot] != 0 && Textures[Slot] != Change.new_tex) { return NAME_None; }
		Textures[Slot] = Change.new_tex;
	}
	struct FFinish
	{
		uint32 Textures[3];
		const TCHAR* Name;
	};
	static constexpr FFinish Finishes[] = {
		{{0x05001BFE, 0x05001BFB, 0x05001BFC}, TEXT("casino")},
		{{0x05001E6E, 0x05001E6D, 0x05001E6C}, TEXT("chorizite")},
		{{0x05000A6E, 0x05000A72, 0x05000E16}, TEXT("storage")},
		{{0x05001E80, 0x05001E88, 0x05001E84}, TEXT("acid")},
		{{0x05001E82, 0x05001E89, 0x05001E86}, TEXT("ice")},
		{{0x05001E81, 0x05001E8A, 0x05001E85}, TEXT("lightning")},
		{{0x05001E7F, 0x05001E87, 0x05001E83}, TEXT("fire")},
		{{0x05001EB9, 0x05001EB8, 0x05001EB7}, TEXT("rewards")}
	};
	for (const FFinish& Finish : Finishes)
	{
		FName Name(Finish.Name);
		if (Finish.Textures[0] == 0x05001EB9)
		{
			// The white Rewards and turquoise Bonecrunch chests share one texture remap.
			if (Object.weenie_class_id == 87392) { Name = TEXT("bonecrunch"); }
			else if (Object.weenie_class_id < 15843 || Object.weenie_class_id > 15845) { continue; }
		}
		bool bMatches = true;
		for (uint32 Slot = 0; Slot < UE_ARRAY_COUNT(Textures); ++Slot)
		{
			// The capped channel can omit a previously matched slot. A new finish requires
			// every changed slot, and any observed contrary texture invalidates the old finish.
			if (Textures[Slot] == 0 && Previous == Name) { continue; }
			const uint32 Observed = Textures[Slot] ? Textures[Slot] : FirstTexture + Slot;
			if (Observed != Finish.Textures[Slot]) { bMatches = false; break; }
		}
		if (bMatches) { return Name; }
	}
	return NAME_None;
}

FName AcChestFinish::Reconcile(const AcObject& Object, const AcBridgeFrame* Frame, bool bRecolored, FName Previous)
{
	const FName Authored = SetupFinish(Object);
	if (!Authored.IsNone())
	{
		return Authored;
	}
	if (!Frame || !bRecolored)
	{
		return Previous;
	}
	return Find(Object, *Frame, Previous);
}

// The finishes drawn on the casino chest's pieces (its gilt sun on the lid): the casino's own, and the Forbidden
// Chest's, which retail draws as the golden casino chest recoloured red over black by its palette (#4948).
static bool UsesCasinoPieces(FName Finish)
{
	return Finish == TEXT("casino") || Finish == ForbiddenFinish();
}

bool AcChestFinish::HasStainedSlots(FName Finish)
{
	// The stained pieces' planks, and the Forbidden Chest's lining.
	return !Finish.IsNone() && Finish != TEXT("casino") && Finish != TEXT("filigree") &&
		Finish != TEXT("filigree_gold") && Finish != TEXT("reliquary");
}

FString AcChestFinish::MeshPath(FName Finish, bool bLid)
{
	const TCHAR* Pieces = UsesCasinoPieces(Finish) ? TEXT("casino") : TEXT("stained");
	if (Finish == TEXT("filigree") || Finish == TEXT("filigree_gold"))
	{
		Pieces = TEXT("filigree");
	}
	else if (Finish == TEXT("reliquary"))
	{
		Pieces = TEXT("reliquary");
	}
	return FString::Printf(TEXT("%sSM_chest_%s_%s_forged"), ChestRoot, Pieces, bLid ? TEXT("lid") : TEXT("body"));
}

static FString MaterialPath(FName Finish, const TCHAR* Part)
{
	return FString::Printf(TEXT("%s%s_chest_%s_%s"), ChestRoot, Finish == TEXT("rewards") ? TEXT("M") : TEXT("MI"),
		*Finish.ToString().ToLower(), Part);
}

TArray<TPair<FName, FString>> AcChestFinish::SlotMaterials(FName Finish)
{
	if (Finish == TEXT("filigree_gold"))
	{
		return {{TEXT("Filigree"), MaterialPath(TEXT("filigree"), TEXT("gold"))}};
	}
	if (Finish == ForbiddenFinish())
	{
		// The casino's gold, recoloured: a red shell and sun on blackened fittings and recesses, and the oak lining
		// stained dark, as retail's palette darkens the whole chest.
		return {{TEXT("GiltShell"), MaterialPath(Finish, TEXT("shell"))},
			{TEXT("BrassFittings"), MaterialPath(Finish, TEXT("fittings"))},
			{TEXT("BrightGilt"), MaterialPath(Finish, TEXT("gilt"))},
			{TEXT("AntiqueRecess"), MaterialPath(Finish, TEXT("recess"))},
			{TEXT("HoneyOak"), MaterialPath(Finish, TEXT("lining"))}};
	}
	if (HasStainedSlots(Finish))
	{
		return {{TEXT("PurpleOak"), MaterialPath(Finish, TEXT("wood"))}, {TEXT("GreenIron"), MaterialPath(Finish, TEXT("metal"))}};
	}
	return {};
}
