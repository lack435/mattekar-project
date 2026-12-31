#include "AcWornGarments.h"
#include "AcCharacterTextureRemaps.h"
#include "AcGarmentSeams.h"
#include "AcRuntimeSkeletalAssembly.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCreaturePilotTestRig.h"
#include "Algo/AnyOf.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsCatalogTest, "AcBridge.WornGarments.Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsCatalogTest::RunTest(const FString& Parameters)
{
	FAcWornCatalog Catalog;
	TArray<FAcWornGarmentRegistration>& Garments = Catalog.Garments;
	FString Error;
	const FString Robe = TEXT("{\"directory\": \"robe\", \"entries\": [[0, \"0x01001A19\"], [3, \"0x010001EC\"]]}");
	TestTrue(TEXT("a promoted garment parses"), AcWornGarments::ReadRegistrations(
		FString::Printf(TEXT("{\"version\": 1, \"garments\": [%s]}"), *Robe), TEXT("C:/Payloads"), false, Catalog, Error));
	TestEqual(TEXT("its entries keep part and GfxObj"), Garments.Num() == 1 ? Garments[0].Entries.Num() : 0, 2);
	TestEqual(TEXT("the hidden slot is an entry"), Garments.Num() == 1 ? Garments[0].Entries[1].Value : 0u, 0x010001ECu);
	TestTrue(TEXT("a garment in progress parses beside a finished one"), AcWornGarments::ReadRegistrations(
		FString::Printf(TEXT("{\"version\": 1, \"garments\": [%s, {\"directory\": \"plate\", \"entries\": [[9, \"0x01001868\"]], ")
			TEXT("\"preview\": true}]}"), *Robe), TEXT("C:/Payloads"), false, Catalog, Error));
	TArray<FAcWornGarmentRegistration> Shown = Garments;
	AcWornGarments::FilterPreviews(Shown, true);
	TestEqual(TEXT("both draw where previews are on"), Shown.Num(), 2);
	AcWornGarments::FilterPreviews(Shown, false);
	TestTrue(TEXT("only the finished one draws where they are off"), Shown.Num() == 1 && Shown[0].Directory.EndsWith(TEXT("robe")));
	TestFalse(TEXT("a preview flag must be a Boolean"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"robe\", \"entries\": [[0, \"0x01001A19\"]], \"preview\": [1]}]}"),
		TEXT("C:/Payloads"), false, Catalog, Error));
	TestFalse(TEXT("a promoted garment may not name a path"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"../robe\", \"entries\": [[0, \"0x01001A19\"]]}]}"),
		TEXT("C:/Payloads"), false, Catalog, Error));
	TestTrue(TEXT("a local override may name a path"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"C:/out/gown\", \"entries\": [[0, \"0x01001A19\"]]}]}"),
		TEXT("C:/Project"), true, Catalog, Error));
	TestFalse(TEXT("an entry must name a GfxObj"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"robe\", \"entries\": [[0, \"0x02001A19\"]]}]}"),
		TEXT("C:/Payloads"), false, Catalog, Error));
	TestFalse(TEXT("one part named twice is refused"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"robe\", \"entries\": [[0, \"0x01001A19\"], [0, \"0x01001A16\"]]}]}"),
		TEXT("C:/Payloads"), false, Catalog, Error));
	// Same size, sharing part 0 with the same GfxObj and differing nowhere they overlap: both could match.
	TestFalse(TEXT("an equal-size tie is refused"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"a\", \"entries\": [[0, \"0x01001A19\"], [1, \"0x01001A0D\"]]},")
		TEXT("{\"directory\": \"b\", \"entries\": [[0, \"0x01001A19\"], [9, \"0x01001962\"]]}]}"),
		TEXT("C:/Payloads"), false, Catalog, Error));
	TestTrue(TEXT("same size sharing a part with different GfxObjs never match together"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"a\", \"entries\": [[0, \"0x01001A19\"], [1, \"0x01001A0D\"]]},")
		TEXT("{\"directory\": \"b\", \"entries\": [[0, \"0x01001A16\"], [9, \"0x01001962\"]]}]}"),
		TEXT("C:/Payloads"), false, Catalog, Error));
	TestTrue(TEXT("pieces parse"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [], \"pieces\": [{\"gfxobj\": \"0x01001808\", \"directory\": \"celdon-girth\",")
		TEXT(" \"textures\": {\"0x05000BB0\": \"0x0500009B\"}}]}"), TEXT("C:/Payloads"), false, Catalog, Error));
	TestEqual(TEXT("a piece keeps its texture set"), Catalog.Pieces.Num() == 1 ? Catalog.Pieces[0].Textures.FindRef(0x05000BB0) : 0u,
		0x0500009Bu);
	TestFalse(TEXT("two pieces for one GfxObj and texture set are refused"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [], \"pieces\": [{\"gfxobj\": \"0x01001808\", \"directory\": \"a\", \"textures\": {}},")
		TEXT(" {\"gfxobj\": \"0x01001808\", \"directory\": \"b\", \"textures\": {}}]}"), TEXT("C:/Payloads"), false, Catalog, Error));
	TestFalse(TEXT("a piece must name a GfxObj"), AcWornGarments::ReadRegistrations(
		TEXT("{\"version\": 1, \"garments\": [], \"pieces\": [{\"gfxobj\": \"0x02001808\", \"directory\": \"a\", \"textures\": {}}]}"),
		TEXT("C:/Payloads"), false, Catalog, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsPieceTest, "AcBridge.WornGarments.Piece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsPieceTest::RunTest(const FString& Parameters)
{
	// The girth's pelvis GfxObj is drawn by Celdon girths and by cloth coats in other textures (#4485).
	TArray<FAcWornPieceRegistration> Pieces;
	Pieces.Add({0x01001808, TEXT("celdon"), {{0x05000BB0, 0x0500009B}, {0x05000CBE, 0x0500009B}}});
	Pieces.Add({0x01001808, TEXT("plain"), {}});
	const TArray<uint32> PartTextures = {0x05000BB0, 0x05000CBE};
	TMap<uint32, uint32> Retarget = {{0x05000BB0, 0x0500009B}, {0x05000CBE, 0x0500009B}, {0x050003D8, 0x050000A1}};
	TestEqual(TEXT("the object's overrides on other parts are ignored"),
		AcWornGarments::SelectPiece(Pieces, 0x01001808, PartTextures, Retarget), 0);
	Retarget = {{0x05000BB0, 0x05001AF9}, {0x05000CBE, 0x05001AFD}};
	TestEqual(TEXT("a texture set with no piece draws none"), AcWornGarments::SelectPiece(Pieces, 0x01001808, PartTextures, Retarget),
		static_cast<int32>(INDEX_NONE));
	Retarget.Reset();
	TestEqual(TEXT("no override on the part takes the piece for its own textures"),
		AcWornGarments::SelectPiece(Pieces, 0x01001808, PartTextures, Retarget), 1);
	TestEqual(TEXT("another GfxObj takes none"), AcWornGarments::SelectPiece(Pieces, 0x0100182D, PartTextures, Retarget),
		static_cast<int32>(INDEX_NONE));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsMatchTest, "AcBridge.WornGarments.Match",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsMatchTest::RunTest(const FString& Parameters)
{
	TArray<FAcWornGarmentRegistration> Garments;
	const FAcWornWearer NoLook{nullptr, [](int32) { return TConstArrayView<uint32>(); }};
	Garments.Add({TEXT("robe"), {{0, 0x01001A19}, {1, 0x01001A0D}, {9, 0x01001962}}});
	Garments.Add({TEXT("skirt"), {{0, 0x01001A19}, {1, 0x01001A0D}}});
	Garments.Add({TEXT("chest"), {{9, 0x01001962}}});
	TArray<uint32> Body;
	Body.Init(0x01000100, 17);
	Body[0] = 0x01001A19;
	Body[1] = 0x01001A0D;
	TestEqual(TEXT("a partial group matches only its complete subset"), AcWornGarments::Match(Garments, Body, NoLook), TArray<int32>{1});
	Body[9] = 0x01001962;
	TestEqual(TEXT("the larger group wins and reserves its parts"), AcWornGarments::Match(Garments, Body, NoLook), TArray<int32>{0});
	FString Error;
	TestFalse(TEXT("garments of different sizes are no tie"), AcWornGarments::FindTie(Garments, Error));
	Garments.Add({TEXT("local"), {{9, 0x01001962}}});
	TestTrue(TEXT("a tie across two catalogs is found once they are combined"), AcWornGarments::FindTie(Garments, Error));
	Garments.Last().Looks = TArray<FAcWornGarmentLook>{{{{0x050003D5, 0x05002C4A}}, nullptr}};
	TestTrue(TEXT("a garment limited to a look still ties with one for any look"), AcWornGarments::FindTie(Garments, Error));
	Garments[2].Looks = TArray<FAcWornGarmentLook>{{{{0x050003D5, 0x0500009D}}, nullptr}};
	TestFalse(TEXT("looks that paint one texture differently cannot tie"), AcWornGarments::FindTie(Garments, Error));
	Garments[2].Looks->Add({{{0x050003D4, 0x0500009E}}, nullptr});
	TestTrue(TEXT("every look must differ"), AcWornGarments::FindTie(Garments, Error));
	Garments[2].Looks.Reset();
	Garments.Pop();
	Body[1] = 0x01001A11;
	TestEqual(TEXT("an entry on another GfxObj breaks the group"), AcWornGarments::Match(Garments, Body, NoLook), TArray<int32>{2});

	// Leggings that end at the knee: the same entries, one of them only over a bare shin of the Tumerok's.
	FAcWornCatalog Legs;
	const FString LegRows = TEXT("{\"version\": 1, \"garments\": [{\"directory\": \"boots\", \"entries\": [[1, \"0x01001861\"]]}, ")
		TEXT("{\"directory\": \"long\", \"entries\": [[1, \"0x01001861\"], [2, \"0x0100184A\"]]}, ")
		TEXT("{\"directory\": \"bare\", \"entries\": [[1, \"0x01001861\"]], \"beside\": [[2, \"0x01004846\"]]}]}");
	if (!TestTrue(TEXT("a garment beside a bare part ties with none that covers it"),
		AcWornGarments::ReadRegistrations(LegRows, TEXT("C:/Payloads"), false, Legs, Error)))
	{
		AddError(Error);
		return false;
	}
	Body[1] = 0x01001861;
	Body[2] = 0x01004846;
	Body[9] = 0;
	TestEqual(TEXT("over the bare part it goes first"), AcWornGarments::Match(Legs.Garments, Body, NoLook), TArray<int32>{2});
	Body[2] = 0x01001A06;
	TestEqual(TEXT("over anything else the plain one draws"), AcWornGarments::Match(Legs.Garments, Body, NoLook), TArray<int32>{0});
	TestFalse(TEXT("a part both worn and beside is refused"), AcWornGarments::ReadRegistrations(
		LegRows.Replace(TEXT("[[2, \"0x01004846\"]]"), TEXT("[[1, \"0x01004846\"]]")), TEXT("C:/Payloads"), false, Legs, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsLookTest, "AcBridge.WornGarments.Look",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsLookTest::RunTest(const FString& Parameters)
{
	TArray<uint32> Faran = {0xFF000000, 0xFF102030, 0xFF405060, 0xFF000000};
	TestEqual(TEXT("the checksum is the one tools/garments/looks.py writes, alpha aside"),
		AcWornGarments::ColorCheck(TArray<uint32>{0xFF102030, 0x00405060}), 0x8B6721A5u);
	FAcWornCatalog Catalog;
	FString Error;
	const FString Json = TEXT("{\"version\": 1, \"colors\": {\"faran\": {\"range\": [1, 2], \"checks\": [\"0x8B6721A5\"]}}, \"garments\": [")
		TEXT("{\"directory\": \"robe\", \"entries\": [[1, \"0x01001A0D\"], [9, \"0x01001962\"]], \"looks\": [{\"textures\":")
		TEXT(" {\"0x050003D4\": \"0x0500187D\", \"0x05001879\": \"0x05001879\"}, \"colors\": \"faran\"}]},")
		TEXT("{\"directory\": \"robe\", \"entries\": [[1, \"0x01001A0D\"], [9, \"0x01001868\"]], \"looks\": []}]}");
	if (!TestTrue(TEXT("looks parse"), AcWornGarments::ReadRegistrations(Json, TEXT("C:/Payloads"), false, Catalog, Error)))
	{
		return false;
	}
	TestFalse(TEXT("a look may not name colours the catalog lacks"), AcWornGarments::ReadRegistrations(
		Json.Replace(TEXT("\"colors\": \"faran\""), TEXT("\"colors\": \"dho\"")), TEXT("C:/Payloads"), false, Catalog, Error));
	AcWornGarments::ReadRegistrations(Json, TEXT("C:/Payloads"), false, Catalog, Error);

	TArray<uint32> Body;
	Body.Init(0x01000100, 17);
	Body[1] = 0x01001A0D;
	Body[9] = 0x01001962;
	TArray<AcCore::FTextureMapChange> Changes = {{9, 0x050003D4, 0x0500187D}, {16, 0x05001879, 0x05000001}};
	TArray<uint32> Palette = Faran;
	const auto Worn = [&]
	{
		const FAcCharacterTextureRemaps Textures(nullptr, Changes);
		return !AcWornGarments::Match(Catalog.Garments, Body, {&Textures, [&Palette](int32 Part)
		{
			return Part == 9 ? TConstArrayView<uint32>(Palette) : TConstArrayView<uint32>();
		}}).IsEmpty();
	};
	TestTrue(TEXT("a robe in its textures and colours takes the garment"), Worn());
	Palette[2] = 0xFF405061;
	TestFalse(TEXT("another robe on the same meshes and textures, in its own colours, does not"), Worn());
	Palette = Faran;
	Palette[0] = Palette[3] = 0xFFFFFFFF;
	TestTrue(TEXT("changed back, whatever the wearer's other colours"), Worn());
	Palette.Reset();
	TestFalse(TEXT("no palette, no garment"), Worn());
	Palette = Faran;
	Changes[0].NewTextureId = 0x05001890;
	TestFalse(TEXT("another texture set on the same meshes does not"), Worn());
	Changes[0].NewTextureId = 0x0500187D;
	Changes[1].PartIndex = 1;
	TestFalse(TEXT("nor one that changes a texture the look keeps"), Worn());
	Changes.RemoveAt(1);
	TestTrue(TEXT("swapped back"), Worn());
	Changes.Reset();
	TestFalse(TEXT("nor the meshes' own textures"), Worn());
	const TMap<uint32, uint32> Bridge = {{0x050003D4, 0x0500187D}};
	const FAcCharacterTextureRemaps Legacy(&Bridge, {});
	const auto Colors = [&Faran](int32) { return TConstArrayView<uint32>(Faran); };
	TestEqual(TEXT("the retail bridge's per-object changes match too"),
		AcWornGarments::Match(Catalog.Garments, Body, {&Legacy, Colors}), TArray<int32>{0});
	TestTrue(TEXT("while the changes are not known there is no garment"),
		AcWornGarments::Match(Catalog.Garments, Body, {nullptr, Colors}).IsEmpty());
	Body[9] = 0x01001868;
	TestTrue(TEXT("a registration without looks is switched off"),
		AcWornGarments::Match(Catalog.Garments, Body, {&Legacy, Colors}).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsBakeTest, "AcBridge.WornGarments.Bake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsBakeTest::RunTest(const FString& Parameters)
{
	// Two authored bones: a body (rides part 0) and a head 10 cm above it (rides part 16).
	FAcRuntimeSkeletalMeshData Authored;
	Authored.Bones.Add({TEXT("Body"), INDEX_NONE, FTransform::Identity});
	Authored.Bones.Add({TEXT("Head"), 0, FTransform(FVector(0, 0, 10))});
	auto Vertex = [&Authored](const FVector3f& Position, float HeadWeight)
	{
		FAcRuntimeSkinnedVertex& Added = Authored.Vertices.AddDefaulted_GetRef();
		Added.Position = Position;
		Added.BoneIndex = 0;
		Added.AdditionalBoneIndices[0] = 1;
		Added.BoneWeights[0] = 1.0f - HeadWeight;
		Added.BoneWeights[1] = HeadWeight;
	};
	Vertex(FVector3f(0, 0, 0), 0.0f);
	Vertex(FVector3f(1, 0, 0), 0.0f);
	Vertex(FVector3f(0, 1, 0), 0.0f);
	Vertex(FVector3f(0, 0, 10), 1.0f);
	Vertex(FVector3f(1, 0, 10), 1.0f);
	Vertex(FVector3f(0, 1, 10), 0.7f);
	Authored.Indices = {0, 1, 2, 3, 4, 5, 0, 1, 5};
	const TArray<FTransform> Rest = {FTransform::Identity, FTransform(FVector(0, 0, 10))};
	// The fit moves the body 100 cm along X and lifts the head a further 5 cm.
	const TArray<FTransform> Fitted = {FTransform(FVector(100, 0, 0)), FTransform(FVector(100, 0, 15))};
	const TArray<int32> BoneParts = {0, 16};
	auto MakeOutfit = []
	{
		FAcRuntimeSkeletalMeshData Outfit;
		Outfit.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
		for (int32 Part = 0; Part < 17; ++Part)
		{
			Outfit.Bones.Add({FName(*FString::Printf(TEXT("Part%02d"), Part)), 0, FTransform::Identity});
		}
		return Outfit;
	};

	TBitArray<> PelvisOnly(false, 17);
	PelvisOnly[0] = true;
	FAcRuntimeSkeletalMeshData Outfit = MakeOutfit();
	FString Error;
	TestTrue(TEXT("a garment bakes"), AcWornGarments::Bake(Authored, Rest, Fitted, BoneParts, PelvisOnly,
		{}, FTransform::Identity, 7, Outfit, Error));
	TestEqual(TEXT("the triangle wholly on an uncovered part is dropped"), Outfit.Indices.Num(), 6);
	TestEqual(TEXT("each kept vertex is added once"), Outfit.Vertices.Num(), 4);
	TestEqual(TEXT("one section in the garment's slot"), Outfit.Sections.Num() == 1 ? Outfit.Sections[0].MaterialIndex : -1, 7);
	TestTrue(TEXT("a vertex takes its bone's fitted pose"),
		Outfit.Vertices.Num() == 4 && Outfit.Vertices[1].Position.Equals(FVector3f(101, 0, 0), 0.001f));
	TestEqual(TEXT("a vertex rides its bone's part"), Outfit.Vertices.Num() == 4 ? Outfit.Vertices[0].BoneIndex : uint16(0), uint16(1));

	TBitArray<> BodyAndHead(false, 17);
	BodyAndHead[0] = true;
	BodyAndHead[16] = true;
	FAcRuntimeSkeletalMeshData Whole = MakeOutfit();
	TestTrue(TEXT("a garment covering both parts bakes"), AcWornGarments::Bake(Authored, Rest, Fitted, BoneParts, BodyAndHead,
		{}, FTransform::Identity, 0, Whole, Error));
	TestEqual(TEXT("every triangle is kept"), Whole.Indices.Num(), 9);
	const FAcRuntimeSkinnedVertex& Blended = Whole.Vertices[Whole.Indices[5]];
	TestEqual(TEXT("a blended vertex's heaviest part comes first"), Blended.BoneIndex, uint16(17));
	TestEqual(TEXT("its weights move to parts"), Blended.BoneWeights[0], 0.7f);
	TestTrue(TEXT("a blended vertex is posed by both bones"), Blended.Position.Equals(FVector3f(100, 1, 13.5f), 0.001f));

	TBitArray<> HeadNotCovered(false, 17);
	HeadNotCovered[3] = true;
	FAcRuntimeSkeletalMeshData Empty = MakeOutfit();
	TestFalse(TEXT("a garment with nothing on its parts is refused"), AcWornGarments::Bake(Authored, Rest, Fitted, BoneParts,
		HeadNotCovered, {}, FTransform::Identity, 0, Empty, Error));

	// The same shape as a skirt: mostly on a thigh the garment does not cover, with a share left on the pelvis.
	const TArray<int32> SkirtParts = {0, 5};
	FAcRuntimeSkeletalMeshData Skirt = Authored;
	for (int32 Hem = 3; Hem < 6; ++Hem)
	{
		Skirt.Vertices[Hem].BoneWeights[0] = 0.05f;
		Skirt.Vertices[Hem].BoneWeights[1] = 0.95f;
	}
	FAcRuntimeSkeletalMeshData Hanging = MakeOutfit();
	TestTrue(TEXT("a skirt bakes"), AcWornGarments::Bake(Skirt, Rest, Fitted, SkirtParts, PelvisOnly,
		{}, FTransform::Identity, 0, Hanging, Error));
	TestEqual(TEXT("a hem that keeps a share on the pelvis stays"), Hanging.Indices.Num(), 9);
	FAcRuntimeSkeletalMeshData Chain = MakeOutfit();
	const TArray<FAcWornHingeBone> ChainHinge = {{Chain.Bones.Add({TEXT("Hinge0"), 0, FTransform::Identity}), 0}, {}};
	TestTrue(TEXT("chain under a plate bakes"), AcWornGarments::Bake(Skirt, Rest, Fitted, SkirtParts, PelvisOnly,
		{}, FTransform::Identity, 0, Chain, Error, ChainHinge));
	TestEqual(TEXT("a hem that keeps a share on a hinge stays"), Chain.Indices.Num(), 9);
	Skirt.Vertices[5].BoneWeights[0] = Skirt.Vertices[4].BoneWeights[0] = Skirt.Vertices[3].BoneWeights[0] = 0.0f;
	Skirt.Vertices[5].BoneWeights[1] = Skirt.Vertices[4].BoneWeights[1] = Skirt.Vertices[3].BoneWeights[1] = 1.0f;
	FAcRuntimeSkeletalMeshData Leg = MakeOutfit();
	TestTrue(TEXT("a leg bakes"), AcWornGarments::Bake(Skirt, Rest, Fitted, SkirtParts, PelvisOnly,
		{}, FTransform::Identity, 0, Leg, Error));
	TestEqual(TEXT("a triangle wholly on an uncovered thigh is dropped"), Leg.Indices.Num(), 6);

	// The same triangle on a bone that stands for a hinge: it is posed as the pelvis, stays, and rides the hinge's own bone.
	FAcRuntimeSkeletalMeshData Plate = MakeOutfit();
	const int32 HingeBone = Plate.Bones.Add({TEXT("Hinge0"), 0, FTransform::Identity});
	const TArray<FAcWornHingeBone> HingeOfBone = {{}, {HingeBone, 0}};
	TestTrue(TEXT("a plate bakes"), AcWornGarments::Bake(Skirt, Rest, Fitted, SkirtParts, PelvisOnly,
		{}, FTransform::Identity, 0, Plate, Error, HingeOfBone));
	TestEqual(TEXT("a plate on a hinge stays"), Plate.Indices.Num(), 9);
	const FAcRuntimeSkinnedVertex& Hung = Plate.Vertices[Plate.Indices[3]];
	TestEqual(TEXT("a plate rides its hinge's bone"), Hung.BoneIndex, uint16(HingeBone));
	TestTrue(TEXT("a plate is posed as the pelvis"), Hung.Position.Equals(FVector3f(100, 0, 10), 0.001f));
	FAcRuntimeSkeletalMeshData Cap = MakeOutfit();
	const TArray<FAcWornHingeBone> CapHinge = {{}, {Cap.Bones.Add({TEXT("Hinge0"), 0, FTransform::Identity}), 0,
		FTransform(FVector(0, 7, 0))}};
	TestTrue(TEXT("a joint's cap bakes"), AcWornGarments::Bake(Skirt, Rest, Fitted, SkirtParts, PelvisOnly,
		{}, FTransform::Identity, 0, Cap, Error, CapHinge));
	TestTrue(TEXT("a joint's cap is posed between its parts"),
		Cap.Vertices[Cap.Indices[3]].Position.Equals(FVector3f(100, 7, 10), 0.001f));

	float MailUvCm = 0.0f;
	TestTrue(TEXT("mail.json reads"), AcWornGarments::ReadMail(TEXT("{\"version\": 1, \"uv_cm\": 96}"), MailUvCm, Error) && MailUvCm == 96.0f);
	TestFalse(TEXT("mail without a size is refused"), AcWornGarments::ReadMail(TEXT("{\"version\": 1}"), MailUvCm, Error));

	TArray<FAcWornHinge> Hinges;
	TestTrue(TEXT("hinges.json reads"), AcWornGarments::ReadHinges(TEXT("{\"version\": 1, \"hinges\": [{\"bone\": \"Head\", ")
		TEXT("\"thigh\": \"Body\", \"at\": [0, 5, 10], \"slack\": 17, \"gain\": 1.1}]}"), Authored, Hinges, Error) && Hinges.Num() == 1 &&
		Hinges[0].At == FVector(0, 5, 10));
	TestTrue(TEXT("a joint's cap reads"), AcWornGarments::ReadHinges(TEXT("{\"version\": 1, \"hinges\": [{\"bone\": \"Head\", ")
		TEXT("\"joint\": [\"Body\", \"Head\"], \"at\": [0, 5, 10], \"share\": 0.5}]}"), Authored, Hinges, Error) && Hinges.Num() == 1 &&
		Hinges[0].Share == 0.5);
	TestFalse(TEXT("a joint's cap with a twist past its whole is refused"), AcWornGarments::ReadHinges(TEXT("{\"version\": 1, \"hinges\": [{\"bone\": \"Head\", ")
		TEXT("\"joint\": [\"Body\", \"Head\"], \"at\": [0, 5, 10], \"share\": 0.5, \"twist\": 1.5}]}"), Authored, Hinges, Error));
	TestFalse(TEXT("a hinge on a bone the mesh lacks is refused"), AcWornGarments::ReadHinges(TEXT("{\"version\": 1, \"hinges\": ")
		TEXT("[{\"bone\": \"Tail\", \"thigh\": \"Body\", \"at\": [0, 5, 10], \"slack\": 17, \"gain\": 1}]}"), Authored, Hinges, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsShapeTest, "AcBridge.WornGarments.Shape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsShapeTest::RunTest(const FString& Parameters)
{
	FAcRuntimeSkeletalMeshData Mesh;
	Mesh.Vertices.SetNum(3);
	Mesh.Vertices[1].Position = FVector3f(1, 2, 3);
	Mesh.Vertices[1].UV = FVector2f(0.25f, 0.5f);
	FAcRuntimeSkeletalMeshData Coarse;
	Coarse.Vertices.SetNum(2);
	const FString Header = TEXT("{\"version\": 1, \"setups\": [\"0x02000001\", \"0x02000197\"], \"unless\": [[2, \"0x01001962\"]], ");
	const FString Json = Header + TEXT("\"mesh\": {\"vertices\": 3, \"moved\": [[1, 1, 5, 3, 0, 1, 0, 0, 0, 1]]}, ")
		TEXT("\"coarse\": {\"vertices\": 2, \"moved\": []}}");
	FAcWornShape Shape;
	FString Error;
	TestTrue(TEXT("a shape reads"), AcWornGarments::ReadShape(Json, Mesh, MakeArrayView(&Coarse, 1), Shape, Error));
	if (Shape.Mesh.Vertices.Num() != 3 || Shape.Coarser.Num() != 1)
	{
		AddError(TEXT("a shape carries both levels"));
		return false;
	}
	TestTrue(TEXT("a moved vertex takes its place and normal"), Shape.Mesh.Vertices[1].Position.Equals(FVector3f(1, 5, 3)) &&
		Shape.Mesh.Vertices[1].TangentZ.Equals(FVector3f(0, 1, 0)));
	TestTrue(TEXT("it keeps its unwrap"), Shape.Mesh.Vertices[1].UV.Equals(FVector2f(0.25f, 0.5f)));
	TestTrue(TEXT("the other vertices stay"), Shape.Mesh.Vertices[2].Position.Equals(Mesh.Vertices[2].Position));
	const TArray<uint32> Man = {0x01001A16, 0, 0x01001868};
	const TArray<uint32> Woman = {0x01001A19, 0, 0x01001962};
	TestTrue(TEXT("a listed body takes the shape"), Shape.IsFor(0x02000001, Man));
	TestFalse(TEXT("another body does not"), Shape.IsFor(0x0200004E, Man));
	TestFalse(TEXT("a woman on a shared body does not"), Shape.IsFor(0x02000197, Woman));
	TestFalse(TEXT("a shape made for another mesh is refused"),
		AcWornGarments::ReadShape(Json, Coarse, MakeArrayView(&Coarse, 1), Shape, Error));
	TestFalse(TEXT("a level it leaves out is refused"), AcWornGarments::ReadShape(
		Header + TEXT("\"mesh\": {\"vertices\": 3, \"moved\": []}}"), Mesh, MakeArrayView(&Coarse, 1), Shape, Error));

	// A shape named by retail's own cut goes to whoever draws it, on any Setup, at every level it holds.
	const TArray<FAcRuntimeSkeletalMeshData> Levels = {Coarse, Coarse, Coarse};
	const FString ByCut = TEXT("{\"version\": 1, \"setups\": [], \"unless\": [], \"cuts\": [[2, \"0x01001962\"]], \"at\": {\"Head\": [31, 1, 138]}, ")
		TEXT("\"mesh\": {\"vertices\": 3, \"moved\": []}, \"coarse\": {\"vertices\": 2, \"moved\": []}, \"lod2\": {\"vertices\": 2, \"moved\": []}}");
	TestTrue(TEXT("a shape by cut reads"), AcWornGarments::ReadShape(ByCut, Mesh, Levels, Shape, Error));
	TestEqual(TEXT("it stops at the last level it holds"), Shape.Coarser.Num(), 2);
	TestTrue(TEXT("it may move a hinge"), Shape.HingeAt.FindRef(TEXT("Head")).Equals(FVector(31, 1, 138)));
	TestTrue(TEXT("a woman wears it on any body"), Shape.IsFor(0x02001AA0, Woman) && Shape.IsFor(0x02000197, Woman));
	TestFalse(TEXT("a man does not"), Shape.IsFor(0x02001AA0, Man));
	TestFalse(TEXT("a shape that names no body is refused"), AcWornGarments::ReadShape(
		TEXT("{\"version\": 1, \"setups\": [], \"unless\": [], \"mesh\": {\"vertices\": 3, \"moved\": []}}"), Mesh, {}, Shape, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsTurnArmsTest, "AcBridge.WornGarments.TurnArms",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsTurnArmsTest::RunTest(const FString& Parameters)
{
	// A garment made on the man: one bone on each arm part, at his joints. The other body has the same joints with its
	// left arm parts turned about the arm's own length.
	const TArray<FTransform> Man = AcWornGarments::ManArmBinds();
	const TArray<int32> BoneParts = {10, 11, 12, 13, 14, 15};
	TArray<FTransform> Rest;
	for (const int32 Part : BoneParts) { Rest.Add(FTransform(Man[Part].GetLocation())); }
	TArray<FTransform> Fitted = Rest;
	AcWornGarments::TurnArms(Rest, BoneParts, Man, Man, Fitted);
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{
		TestTrue(TEXT("the man's own fit stays"), Fitted[Bone].Equals(Rest[Bone], 1e-4));
	}

	TArray<FTransform> Woman = Man;
	for (const int32 Part : {10, 11})
	{
		const FVector Aim = (Man[Part + 1].GetLocation() - Man[Part].GetLocation()).GetSafeNormal();
		Woman[Part].SetRotation(FQuat(Aim, FMath::DegreesToRadians(27.0)) * Man[Part].GetRotation());
	}
	AcWornGarments::TurnArms(Rest, BoneParts, Woman, Man, Fitted);
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{
		// A point beside the arm lies where the retail part carries it.
		const int32 Part = BoneParts[Bone];
		const FVector Beside = Rest[Bone].GetLocation() + FVector(3.0, -5.0, -20.0);
		const FVector Expected = Woman[Part].TransformPosition(Man[Part].InverseTransformPosition(Beside));
		TestTrue(TEXT("the garment turns with the part under it"),
			Fitted[Bone].TransformPosition(Rest[Bone].InverseTransformPosition(Beside)).Equals(Expected, 1e-3));
	}

	// A cap over that elbow rests at its share of both parts' turns, about its own pivot, which both parts carry alike.
	FAcGarmentHinge Elbow;
	Elbow.JointShare = 0.5;
	Elbow.Anchor = Man[11].GetLocation();
	const FTransform Turn = AcWornGarments::CapTurn(Elbow, Rest, BoneParts, 10, 11, [&Woman](int32 Part) { return Woman[Part]; }, Man);
	const FQuat UpperTurn = Woman[10].GetRotation() * Man[10].GetRotation().Inverse();
	const FQuat LowerTurn = Woman[11].GetRotation() * Man[11].GetRotation().Inverse();
	TestTrue(TEXT("a cap turns by its share"),
		(Turn.GetRotation() * UpperTurn).Equals(FQuat::Slerp(UpperTurn, LowerTurn, 0.5), 1e-4) &&
		Turn.TransformPosition(Elbow.Anchor).Equals(Elbow.Anchor, 1e-2));
	TestTrue(TEXT("a cap on the man's own body stays"), AcWornGarments::CapTurn(Elbow, Rest, BoneParts, 13, 14,
		[&Man](int32 Part) { return Man[Part]; }, Man).Equals(FTransform::Identity, 1e-3));

	// A garment with joints of its own keeps its fit on the same body.
	for (FTransform& Joint : Rest) { Joint.AddToTranslation(FVector(0.0, -2.0, 0.0)); }
	Fitted = Rest;
	AcWornGarments::TurnArms(Rest, BoneParts, Woman, Man, Fitted);
	for (int32 Bone = 0; Bone < Rest.Num(); ++Bone)
	{
		TestTrue(TEXT("a garment on its own joints is not turned"), Fitted[Bone].Equals(Rest[Bone], 1e-4));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsWideningTest, "AcBridge.WornGarments.Widening",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsWideningTest::RunTest(const FString& Parameters)
{
	// The synthetic human's part binds (pelvis part 0 at 90 cm, chest part 9 at 120 cm), a garment fitted as authored
	// (two bones riding the pelvis and the chest) and the retail meshes it covers.
	const TArray<FTransform> PartBinds = AcCreaturePilotTestRig::InLayout(AcCreaturePilotTestRig::RolePose(),
		FAcCreaturePilotLayout::Human());
	const int32 Pelvis = 0, Chest = 9;
	FAcRuntimeSkeletalMeshData Authored;
	Authored.Bones.Add({TEXT("Hips"), INDEX_NONE, FTransform::Identity});
	Authored.Bones.Add({TEXT("Chest"), 0, FTransform::Identity});
	const TArray<FTransform> Rest = {FTransform::Identity, FTransform::Identity};
	const TArray<int32> BoneParts = {Pelvis, Chest};
	auto Vertex = [&Authored](const FVector3f& Position, float ChestWeight)
	{
		FAcRuntimeSkinnedVertex& Added = Authored.Vertices.AddDefaulted_GetRef();
		Added.Position = Position;
		Added.BoneIndex = 0;
		Added.AdditionalBoneIndices[0] = 1;
		Added.BoneWeights[0] = 1.0f - ChestWeight;
		Added.BoneWeights[1] = ChestWeight;
	};
	// A box 30 cm wide and 20 deep round each part.
	for (const float Z : {85.0f, 95.0f, 115.0f, 125.0f})
	{
		for (const FVector2f Corner : {FVector2f(-15, -10), FVector2f(15, -10), FVector2f(-15, 10), FVector2f(15, 10)})
		{
			Vertex(FVector3f(Corner.X, Corner.Y, Z), Z > 105.0f ? 1.0f : 0.0f);
		}
	}
	const int32 Blended = Authored.Vertices.Num();
	Vertex(FVector3f(15, 0, 105), 0.5f);
	for (int32 Index = 0; Index + 2 < Authored.Vertices.Num(); Index += 3)
	{
		Authored.Indices.Append({static_cast<uint32>(Index), static_cast<uint32>(Index + 1), static_cast<uint32>(Index + 2)});
	}
	Authored.Indices.Append({14u, 15u, static_cast<uint32>(Blended)});
	// A retail part: a block 10 cm tall about its joint, HalfWidth across at its bottom and TopHalfWidth at its top. Only
	// its four sides, since the caps add nothing to an outline across its length.
	auto Block = [](float HalfWidth, float HalfDepth, float TopHalfWidth)
	{
		FAcRuntimeStaticMeshData Mesh;
		for (const float Z : {-5.0f, 5.0f})
		{
			const float Half = Z < 0.0f ? HalfWidth : TopHalfWidth;
			for (const FVector2f Corner : {FVector2f(-Half, -HalfDepth), FVector2f(Half, -HalfDepth), FVector2f(Half, HalfDepth),
				FVector2f(-Half, HalfDepth)})
			{
				Mesh.Vertices.AddDefaulted_GetRef().Position = FVector3f(Corner.X, Corner.Y, Z);
			}
		}
		for (uint32 Side = 0; Side < 4; ++Side)
		{
			const uint32 Next = (Side + 1) % 4;
			Mesh.Indices.Append({Side, Next, Side + 4, Next, Next + 4, Side + 4});
		}
		return Mesh;
	};
	// The body the garment was made on: retail parts as wide as the garment (30 cm by 20). This body: a chest 1.4 times
	// as wide and as deep, and a narrower pelvis.
	const FAcRuntimeStaticMeshData ReferenceBlock = Block(15, 10, 15), BroadChest = Block(21, 10, 21),
		NarrowPelvis = Block(12, 10, 12), Odd = Block(60, 30, 60), Tapered = Block(24, 10, 15);
	TArray<const FAcRuntimeStaticMeshData*> ReferenceParts, RetailParts;
	ReferenceParts.Init(nullptr, 17);
	ReferenceParts[Pelvis] = &ReferenceBlock;
	ReferenceParts[Chest] = &ReferenceBlock;
	RetailParts.Init(nullptr, 17);
	RetailParts[Pelvis] = &NarrowPelvis;
	RetailParts[Chest] = &BroadChest;
	const TArray<FVector3f> Scales;
	TBitArray<> Covered(false, 17);
	Covered[Pelvis] = true;
	Covered[Chest] = true;

	const TArray<FAcWornPartWidths> Reference = AcWornGarments::MeasureRetailWidths(Covered, PartBinds, Scales, ReferenceParts);
	const TArray<FAcWornPartWidths> Widths = AcWornGarments::MeasureRetailWidths(Covered, PartBinds, Scales, RetailParts);
	TestEqual(TEXT("one outline per part"), Widths.Num(), 17);
	if (Widths.Num() != 17)
	{
		return false;
	}
	TestTrue(TEXT("a slice is the part's outline across its length"), Widths[Chest].Slices[2].Equals(FVector2D(42, 20), 0.001));
	TestTrue(TEXT("the slices span the part's length from its joint"),
		FMath::IsNearlyEqual(Widths[Chest].Start, -5.0, 0.001) && FMath::IsNearlyEqual(Widths[Chest].Length, 10.0, 0.001));
	TestFalse(TEXT("a part without a retail mesh is not measured"), Widths[3].IsMeasured());

	const TArray<FAcWornPartWidening> Widening = AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts, PartBinds,
		Widths, Reference, true, true);
	TestTrue(TEXT("a broader chest than the reference body's widens the garment side to side"),
		FMath::IsNearlyEqual(Widening[Chest].ScaleAt(FVector(0, 0, 120)).X, 1.4, 0.001));
	TestTrue(TEXT("an equal depth leaves it"), FMath::IsNearlyEqual(Widening[Chest].ScaleAt(FVector(0, 0, 120)).Y, 1.0, 0.001));
	TestTrue(TEXT("a narrower pelvis never narrows the garment"), Widening[Pelvis].IsIdentity());
	TestTrue(TEXT("the body the garment was made on draws it as authored"), !Algo::AnyOf(AcWornGarments::MeasureWidening(
		Authored, Rest, Rest, BoneParts, PartBinds, Reference, Reference, true, true), [](const FAcWornPartWidening& Part) { return !Part.IsIdentity(); }));
	TestTrue(TEXT("a garment without a reference never widens"), AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts,
		PartBinds, Widths, {}, true, true)[Chest].IsIdentity());

	FAcRuntimeSkeletalMeshData Outfit;
	Outfit.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
	for (int32 Part = 0; Part < 17; ++Part)
	{
		Outfit.Bones.Add({FName(*FString::Printf(TEXT("Part%02d"), Part)), 0, FTransform::Identity});
	}
	auto Baked = [](const FAcRuntimeSkeletalMeshData& Mesh, const FVector3f& Expected)
	{
		return Mesh.Vertices.ContainsByPredicate([&Expected](const FAcRuntimeSkinnedVertex& Vertex)
		{
			return Vertex.Position.Equals(Expected, 0.01f);
		});
	};
	FString Error;
	TestTrue(TEXT("a widened garment bakes"), AcWornGarments::Bake(Authored, Rest, Rest, BoneParts, Covered, Widening,
		FTransform::Identity, 0, Outfit, Error));
	TestTrue(TEXT("a chest vertex widens about the garment's centre, at its own height"), Baked(Outfit, FVector3f(21, 10, 125)));
	TestTrue(TEXT("a pelvis vertex stays as fitted"), Baked(Outfit, FVector3f(15, 10, 85)));
	TestTrue(TEXT("a vertex shared by the two parts blends their widenings"), Baked(Outfit, FVector3f(18, 0, 105)));

	// A chest that is broad at the waist and as narrow as the reference's at the top: the garment takes the outline,
	// widening most low down and least at the top, not one factor for the whole part.
	RetailParts[Chest] = &Tapered;
	const TArray<FAcWornPartWidening> Shaped = AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts, PartBinds,
		AcWornGarments::MeasureRetailWidths(Covered, PartBinds, Scales, RetailParts), Reference, true, true);
	TestTrue(TEXT("the lowest slice widens by its own ratio"), FMath::IsNearlyEqual(Shaped[Chest].Scale[0].X, 1.54, 0.001));
	TestTrue(TEXT("the top slice barely widens"), FMath::IsNearlyEqual(Shaped[Chest].Scale[4].X, 1.06, 0.001));
	FAcRuntimeSkeletalMeshData ShapedOutfit = Outfit;
	ShapedOutfit.Vertices.Reset();
	ShapedOutfit.Indices.Reset();
	ShapedOutfit.Sections.Reset();
	TestTrue(TEXT("a shaped garment bakes"), AcWornGarments::Bake(Authored, Rest, Rest, BoneParts, Covered, Shaped,
		FTransform::Identity, 0, ShapedOutfit, Error));
	TestTrue(TEXT("its waist widens with the lowest slice"), Baked(ShapedOutfit, FVector3f(23.1f, 10, 115)));
	TestTrue(TEXT("its top widens with the highest slice"), Baked(ShapedOutfit, FVector3f(15.9f, 10, 125)));

	RetailParts[Chest] = &Odd;
	const TArray<FAcWornPartWidening> Capped = AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts, PartBinds,
		AcWornGarments::MeasureRetailWidths(Covered, PartBinds, Scales, RetailParts), Reference, true, true);
	TestTrue(TEXT("an odd retail part widens no further than the bound"),
		Capped[Chest].ScaleAt(FVector(0, 0, 120)).Equals(FVector2D(AcWornGarments::MaxWidening, AcWornGarments::MaxWidening), 0.001));
	// A chest piece set 4 cm further forward on its joint than the reference's: the garment's chest moves with it,
	// across the part only.
	FAcRuntimeStaticMeshData Forward = ReferenceBlock;
	for (FAcRuntimeStaticMeshVertex& Corner : Forward.Vertices)
	{
		Corner.Position.Y += 4.0f;
	}
	RetailParts[Chest] = &Forward;
	const TArray<FAcWornPartWidths> ForwardWidths = AcWornGarments::MeasureRetailWidths(Covered, PartBinds, Scales, RetailParts);
	const TArray<FAcWornPartWidening> Placed = AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts, PartBinds,
		ForwardWidths, Reference, false, true);
	TestTrue(TEXT("a piece set forward shifts the garment part forward"), Placed[Chest].Shift.Equals(FVector(0, 4, 0), 0.001));
	TestTrue(TEXT("without placement it does not shift"), AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts, PartBinds,
		ForwardWidths, Reference, true, false)[Chest].Shift.IsZero());
	FAcRuntimeSkeletalMeshData PlacedOutfit = Outfit;
	PlacedOutfit.Vertices.Reset();
	PlacedOutfit.Indices.Reset();
	PlacedOutfit.Sections.Reset();
	TestTrue(TEXT("a placed garment bakes"), AcWornGarments::Bake(Authored, Rest, Rest, BoneParts, Covered, Placed,
		FTransform::Identity, 0, PlacedOutfit, Error));
	TestTrue(TEXT("a chest vertex moves with its piece"), Baked(PlacedOutfit, FVector3f(15, 14, 125)));
	TestTrue(TEXT("a vertex shared with the pelvis moves half as far"), Baked(PlacedOutfit, FVector3f(15, 2, 105)));

	Covered[Chest] = false;
	TestFalse(TEXT("a part the garment does not cover is not measured"),
		AcWornGarments::MeasureRetailWidths(Covered, PartBinds, Scales, RetailParts)[Chest].IsMeasured());

	// widths.json round-trips, and a malformed one is refused.
	TArray<FAcWornPartWidths> Read;
	TestTrue(TEXT("written widths read back"), AcWornGarments::ReadWidths(AcWornGarments::WriteWidths(0x0200004E, Reference), Read, Error));
	TestTrue(TEXT("with each measured part's slices and placement"), Read.Num() == 10 &&
		Read[Chest].Slices[2].Equals(FVector2D(30, 20), 0.05) && Read[Pelvis].Slices[4].Equals(FVector2D(30, 20), 0.05) &&
		Read[Chest].Center.Equals(FVector::ZeroVector, 0.05) &&
		!Read[3].IsMeasured());
	const FString Slices = TEXT("[[30, 20], [30, 20], [30, 20], [30, 20], [30, 20]]");
	TestFalse(TEXT("a part needs every slice"), AcWornGarments::ReadWidths(TEXT("{\"version\": 1, \"parts\": {\"9\": ")
		TEXT("{\"slices\": [[30, 20]], \"center\": [0, 0, 0]}}}"), Read, Error));
	TestFalse(TEXT("a part needs a measured slice"), AcWornGarments::ReadWidths(TEXT("{\"version\": 1, \"parts\": {\"9\": ")
		TEXT("{\"slices\": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]], \"center\": [0, 0, 0]}}}"), Read, Error));
	TestFalse(TEXT("a part needs its center"), AcWornGarments::ReadWidths(FString::Printf(
		TEXT("{\"version\": 1, \"parts\": {\"9\": {\"slices\": %s}}}"), *Slices), Read, Error));
	TestFalse(TEXT("a part must be a number"), AcWornGarments::ReadWidths(FString::Printf(
		TEXT("{\"version\": 1, \"parts\": {\"chest\": {\"slices\": %s, \"center\": [0, 0, 0]}}}"), *Slices),
		Read, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsArmRemapTest, "AcBridge.WornGarments.ArmRemap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsArmRemapTest::RunTest(const FString& Parameters)
{
	// The synthetic human's left arm: shoulder (part 10) at (-22, 0, 148), elbow (11) at (-29, -4, 106), wrist (12) at
	// (-29, -12, 90). A garment arm whose elbow sits higher, at (-25, -1, 130): its sleeve must fold at the body's elbow.
	const TArray<FTransform> PartBinds = AcCreaturePilotTestRig::InLayout(AcCreaturePilotTestRig::RolePose(),
		FAcCreaturePilotLayout::Human());
	const FVector Shoulder(-22, 0, 148), GarmentElbow(-25, -1, 130), Wrist(-29, -12, 90);
	FAcRuntimeSkeletalMeshData Authored;
	Authored.Bones.Add({TEXT("Chest"), INDEX_NONE, FTransform(FVector(0, 0, 120))});
	Authored.Bones.Add({TEXT("LeftArm"), 0, FTransform(Shoulder - FVector(0, 0, 120))});
	Authored.Bones.Add({TEXT("LeftForeArm"), 1, FTransform(GarmentElbow - Shoulder)});
	Authored.Bones.Add({TEXT("LeftHand"), 2, FTransform(Wrist - GarmentElbow)});
	const TArray<FTransform> Rest = {FTransform(FVector(0, 0, 120)), FTransform(Shoulder), FTransform(GarmentElbow), FTransform(Wrist)};
	const TArray<int32> BoneParts = {9, 10, 11, 12};
	auto Vertex = [&Authored](const FVector& Position, int32 Bone)
	{
		FAcRuntimeSkinnedVertex& Added = Authored.Vertices.AddDefaulted_GetRef();
		Added.Position = FVector3f(Position);
		Added.BoneIndex = static_cast<uint16>(Bone);
		Added.BoneWeights[0] = 1.0f;
	};
	Vertex(GarmentElbow, 1);                                    // the upper sleeve's end, at the garment's elbow
	Vertex(FMath::Lerp(GarmentElbow, Wrist, 0.5), 2);           // halfway down the lower sleeve
	Vertex(Wrist + 3.0 * (Wrist - GarmentElbow).GetSafeNormal(), 2); // a cuff 3 cm past the wrist
	// The halfway vertex's surface runs at 45 deg to the lower sleeve: its tangent along it and across, its normal
	// perpendicular to that. The remap stretches the lower sleeve (AC's is shorter), so both must follow the stretch.
	const FVector LowerAxis = (Wrist - GarmentElbow).GetSafeNormal();
	const FVector Across = FVector::CrossProduct(LowerAxis, FVector::ZAxisVector).GetSafeNormal();
	Authored.Vertices[1].TangentX = FVector3f((LowerAxis + Across).GetSafeNormal());
	Authored.Vertices[1].TangentZ = FVector3f((LowerAxis - Across).GetSafeNormal());
	Vertex(FVector(0, 0, 120), 0);
	Authored.Indices = {0, 1, 2, 0, 1, 3};
	const TArray<FAcWornPartWidening> Placed = AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts, PartBinds, {}, {},
		false, true);
	TestTrue(TEXT("both arm segments remap, without a reference"), Placed[10].bRemap && Placed[11].bRemap && !Placed[9].bRemap);
	TestTrue(TEXT("nothing remaps without placement"), !AcWornGarments::MeasureWidening(Authored, Rest, Rest, BoneParts, PartBinds,
		{}, {}, true, false)[10].bRemap);

	FAcRuntimeSkeletalMeshData Outfit;
	Outfit.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
	for (int32 Part = 0; Part < 17; ++Part)
	{
		Outfit.Bones.Add({FName(*FString::Printf(TEXT("Part%02d"), Part)), 0, FTransform::Identity});
	}
	TBitArray<> Covered(false, 17);
	Covered[9] = true;
	Covered[10] = true;
	Covered[11] = true;
	FString Error;
	TestTrue(TEXT("a remapped garment bakes"), AcWornGarments::Bake(Authored, Rest, Rest, BoneParts, Covered, Placed,
		FTransform::Identity, 0, Outfit, Error));
	const FVector Elbow(-29, -4, 106);
	auto Baked = [&Outfit](const FVector& Expected)
	{
		return Outfit.Vertices.ContainsByPredicate([&Expected](const FAcRuntimeSkinnedVertex& Vertex)
		{
			return FVector(Vertex.Position).Equals(Expected, 0.01);
		});
	};
	TestTrue(TEXT("the upper sleeve ends at the body's elbow"), Baked(Elbow));
	TestTrue(TEXT("the lower sleeve runs from the body's elbow to the wrist"), Baked(FMath::Lerp(Elbow, Wrist, 0.5)));
	TestTrue(TEXT("a cuff past the wrist rides along unstretched"), Baked(Wrist + 3.0 * (Wrist - Elbow).GetSafeNormal()));
	const FAcRuntimeSkinnedVertex* Halfway = Outfit.Vertices.FindByPredicate([&Elbow, &Wrist](const FAcRuntimeSkinnedVertex& Vertex)
	{
		return FVector(Vertex.Position).Equals(FMath::Lerp(Elbow, Wrist, 0.5), 0.01);
	});
	const FQuat Turn = FQuat::FindBetweenNormals(LowerAxis, (Wrist - Elbow).GetSafeNormal());
	const double Stretch = (Wrist - Elbow).Size() / (Wrist - GarmentElbow).Size();
	TestTrue(TEXT("a remapped tangent follows the stretch"), Halfway && FVector(Halfway->TangentX).Equals(
		Turn.RotateVector(Stretch * LowerAxis + Across).GetSafeNormal(), 0.001));
	TestTrue(TEXT("a remapped normal stays perpendicular to its surface"), Halfway &&
		FMath::IsNearlyZero(FVector::DotProduct(FVector(Halfway->TangentX), FVector(Halfway->TangentZ)), 0.001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsRegionTest, "AcBridge.WornGarments.Region",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsRegionTest::RunTest(const FString& Parameters)
{
	// Two garment triangles: one on part 0, one on part 9; part 9 sits 100 cm up at twice the scale.
	FAcRuntimeSkeletalMeshData Outfit;
	auto Add = [&Outfit](const FVector3f& Position, uint16 Bone)
	{
		FAcRuntimeSkinnedVertex& Vertex = Outfit.Vertices.AddDefaulted_GetRef();
		Vertex.Position = Position;
		Vertex.BoneIndex = Bone;
		Vertex.UV = FVector2f(Position.X, Position.Y);
	};
	Add(FVector3f(0, 0, 0), 1); Add(FVector3f(1, 0, 0), 1); Add(FVector3f(0, 1, 0), 1);
	Add(FVector3f(0, 0, 100), 10); Add(FVector3f(2, 0, 100), 10); Add(FVector3f(0, 2, 100), 10);
	Outfit.Indices = {0, 1, 2, 3, 4, 5};
	const FAcRuntimeSkeletalMeshSection Section{0u, 0u, 6u, 0, INDEX_NONE};
	const FAcRuntimeStaticMeshData Chest = AcWornGarments::PartSubMesh(Outfit, Section, 9, FTransform(FVector(0, 0, 100)),
		FVector3f(2.0f));
	TestEqual(TEXT("only the triangle on the part"), Chest.Indices.Num(), 3);
	TestTrue(TEXT("moved back into the part's frame and scale"),
		Chest.Vertices.Num() == 3 && Chest.Vertices[1].Position.Equals(FVector3f(1, 0, 0), 0.001f));
	TestEqual(TEXT("one section over it"), Chest.Sections.Num() == 1 ? Chest.Sections[0].IndexCount : 0u, 3u);
	TestTrue(TEXT("a part with no garment triangle is empty"),
		AcWornGarments::PartSubMesh(Outfit, Section, 16, FTransform::Identity, FVector3f(1.0f)).Indices.IsEmpty());

	using FRegionMap = AcItemReplacement::FRegionMap;
	FRegionMap Pelvis, Torso, OtherPalette, Empty;
	Pelvis.Size = Torso.Size = OtherPalette.Size = Empty.Size = 2;
	Pelvis.BasePaletteId = Torso.BasePaletteId = Empty.BasePaletteId = 0x0400007E;
	OtherPalette.BasePaletteId = 0x04000001;
	Pelvis.Indices = {5, FRegionMap::NoIndex, FRegionMap::NoIndex, FRegionMap::NoIndex};
	Torso.Indices = {7, 9, FRegionMap::NoIndex, FRegionMap::NoIndex};
	OtherPalette.Indices = {1, 1, 1, 1};
	Empty.Indices.Init(FRegionMap::NoIndex, 4);
	FRegionMap Merged;
	TestTrue(TEXT("maps merge"), AcWornGarments::MergeRegionMaps({Empty, Pelvis, Torso, OtherPalette}, Merged));
	TestEqual(TEXT("the first map indexing a texel keeps it"), Merged.Indices[0], uint16(5));
	TestEqual(TEXT("a later map fills what the first left"), Merged.Indices[1], uint16(9));
	TestEqual(TEXT("a map on another default palette is left out"), Merged.Indices[2], FRegionMap::NoIndex);
	TestEqual(TEXT("the default palette is the first indexing map's"), Merged.BasePaletteId, 0x0400007Eu);
	TestFalse(TEXT("nothing to merge"), AcWornGarments::MergeRegionMaps({Empty}, Merged));

	// Unify: a 4x4 map over a 4x4 base colour. The red cloth (top two rows) mostly projects to index 10, with two
	// stray texels on 11 (a retail trim band); the blue trim (bottom row) to 20; the third row is not indexed.
	const uint16 NoTexel = FRegionMap::NoIndex;
	FRegionMap Projected;
	Projected.Size = 4;
	Projected.BasePaletteId = 0x0400007Eu;
	Projected.Indices = {10, 10, 11, 10, 10, 11, 10, 10, NoTexel, NoTexel, NoTexel, NoTexel, 20, 20, 20, 21};
	TArray<FColor> Pixels;
	Pixels.Init(FColor(200, 30, 30), 8);
	Pixels.Append({FColor(0, 0, 0), FColor(0, 0, 0), FColor(0, 0, 0), FColor(0, 0, 0)});
	Pixels.Append({FColor(30, 30, 200), FColor(30, 30, 200), FColor(30, 30, 200), FColor(30, 30, 200)});
	const FRegionMap Unified = AcWornGarments::UnifyRegionsByColor(Pixels, 4, 4, Projected, 2);
	for (int32 Texel = 0; Texel < 8; ++Texel)
	{
		TestEqual(TEXT("the cloth tints as its dominant index"), Unified.Indices[Texel], uint16(10));
	}
	TestEqual(TEXT("an unindexed texel stays unindexed"), Unified.Indices[9], FRegionMap::NoIndex);
	TestEqual(TEXT("the trim keeps its own index"), Unified.Indices[15], uint16(20));
	TestEqual(TEXT("the default palette is kept"), Unified.BasePaletteId, 0x0400007Eu);
	TestEqual(TEXT("a mismatched image leaves the map"), AcWornGarments::UnifyRegionsByColor(Pixels, 2, 2, Projected, 2).Indices[2],
		uint16(11));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsTintTest, "AcBridge.WornGarments.Tint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsTintTest::RunTest(const FString& Parameters)
{
	// Counting a clip-mapped surface skips its key indices and keeps an index past the palette at the last entry.
	FAcRuntimePaletteIndexMap Map;
	Map.Indices = {3, 8, 8, 2100};
	// Outfits copy the maps of the meshes they draw from: a copy holds the same indices, not its own (#9608).
	const FAcRuntimePaletteIndexMap Copy = Map;
	TestEqual(TEXT("a copied map shares its indices"), Copy.Indices.begin(), Map.Indices.begin());
	TArray<uint32> Counts;
	AcCountPaletteIndices(Copy, true, Counts);
	Map.Indices = {1};
	TestEqual(TEXT("assigning to one map leaves its copy"), Copy.Indices.Num(), 4);
	TestEqual(TEXT("counts grow to the palette's last entry"), Counts.Num(), 2048);
	TestEqual(TEXT("a key index does not count"), Counts[3], 0u);
	TestEqual(TEXT("a drawn index counts each texel"), Counts[8], 2u);
	TestEqual(TEXT("an index past the palette counts as its last entry"), Counts[2047], 1u);

	// Cloth follows 8-15, metal 16-23, skin has no reach, leather's range has no texel.
	FAcCreaturePilotPalette Palette;
	Palette.Regions[0] = {0.0f, FLinearColor::White, FLinearColor::White, {TRange<int32>(0, 8)}};
	Palette.Regions[1] = {1.0f, FLinearColor(0.2f, 0.2f, 0.2f), FLinearColor(0.5f, 0.5f, 0.5f), {TRange<int32>(8, 16)}};
	Palette.Regions[2] = {1.0f, FLinearColor(0.3f, 0.3f, 0.3f), FLinearColor(0.4f, 0.4f, 0.4f), {TRange<int32>(16, 24)}};
	Palette.Regions[3] = {1.0f, FLinearColor(0.3f, 0.3f, 0.3f), FLinearColor(0.4f, 0.4f, 0.4f), {TRange<int32>(100, 108)}};
	TArray<FAcWornTintSurface> Surfaces;
	Surfaces.Add({0, 1u, {}});
	Surfaces[0].Counts.SetNumZeroed(17);
	Surfaces[0].Counts[8] = 3;
	Surfaces[0].Counts[16] = 1;
	Surfaces.Add({1, 2u, {}});
	Surfaces[1].Counts.SetNumZeroed(13);
	Surfaces[1].Counts[2] = 5;
	Surfaces[1].Counts[12] = 2;
	// Part 0's palette is red at 8 and green at 16; part 1's has ten entries, blue at its last.
	TArray<uint32> Red;
	Red.Init(0xFF000000u, 24);
	Red[8] = 0xFFFF0000u;
	Red[16] = 0xFF00FF00u;
	TArray<uint32> Blue;
	Blue.Init(0xFF000000u, 10);
	Blue[9] = 0xFF0000FFu;
	FLinearColor Tints[FAcCreaturePilotPalette::RegionCount];
	FAcPaletteTexels Texels;
	AcWornGarments::MeasureTints(Palette, Surfaces,
		[&Red, &Blue](const FAcWornTintSurface& Surface) -> TConstArrayView<uint32>
		{
			return Surface.Part == 0 ? TConstArrayView<uint32>(Red) : TConstArrayView<uint32>(Blue);
		}, Tints, &Texels);
	// Cloth reads three red texels and two blue ones (part 1's index 12 draws its palette's last entry, 9).
	const FLinearColor Cloth(0.6f, 0.0f, 0.4f, 1.0f);
	TestTrue(TEXT("cloth tints toward the texel-weighted live colour of its ranges"),
		Tints[1].Equals(AcCreatureRegionTint(Cloth, Palette.Regions[1].Reference, Palette.Regions[1].Authored), 1e-4f));
	TestTrue(TEXT("metal tints toward part 0's green"), Tints[2].Equals(AcCreatureRegionTint(
		FLinearColor(0.0f, 1.0f, 0.0f, 1.0f), Palette.Regions[2].Reference, Palette.Regions[2].Authored), 1e-4f));
	TestTrue(TEXT("a region without reach keeps its authored colour"), Tints[0].Equals(FLinearColor::White));
	TestTrue(TEXT("a region with no texel in its ranges keeps its authored colour"), Tints[3].Equals(FLinearColor::White));
	TestTrue(TEXT("the measured texels are returned"), Texels.Contains(9) && Texels.Contains(2) && !Texels.Contains(12));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWornGarmentsCoverTest, "AcBridge.WornGarments.Cover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcWornGarmentsCoverTest::RunTest(const FString& Parameters)
{
	// A body of three bones: 0 rides the chest (part 9), 1 the head (part 16), 2 no part. Vertices 0-2 ride the chest,
	// 3 is mostly head with a chest share, 4 rides the bone with no part.
	FAcRuntimeSkeletalMeshData Body;
	Body.Vertices.SetNum(5);
	Body.Vertices[3].BoneIndex = 0;
	Body.Vertices[3].AdditionalBoneIndices[0] = 1;
	Body.Vertices[3].BoneWeights[0] = 0.3f;
	Body.Vertices[3].BoneWeights[1] = 0.7f;
	Body.Vertices[4].BoneIndex = 2;
	// Section 0: a chest triangle, a neck triangle reaching the head; section 1: a triangle on the part-less bone.
	Body.Indices = {0, 1, 2, 0, 1, 3, 0, 1, 4};
	Body.Sections.SetNum(2);
	Body.Sections[0].IndexCount = 6;
	Body.Sections[1].FirstIndex = 6;
	Body.Sections[1].IndexCount = 3;
	Body.Sections[1].MaterialIndex = 1;
	const TArray<int32> BoneParts = {9, 16, -1};

	const FAcRuntimeSkeletalMeshData Robed = AcWornGarments::CoverBody(Body, BoneParts, uint64(1) << 9);
	TestEqual(TEXT("the chest triangle is hidden; the neck and the part-less one stay"), Robed.Indices.Num(), 6);
	TestEqual(TEXT("the neck triangle reaches the head"), Robed.Indices.Num() >= 3 ? Robed.Indices[2] : 0u, 3u);
	TestEqual(TEXT("both sections remain"), Robed.Sections.Num(), 2);
	TestEqual(TEXT("a section keeps its material"), Robed.Sections.Num() == 2 ? Robed.Sections[1].MaterialIndex : 0, 1);
	TestEqual(TEXT("sections follow the kept indices"), Robed.Sections.Num() == 2 ? Robed.Sections[1].FirstIndex : 0u, 3u);
	TestEqual(TEXT("vertices are kept"), Robed.Vertices.Num(), 5);

	const FAcRuntimeSkeletalMeshData Hooded = AcWornGarments::CoverBody(Body, BoneParts, (uint64(1) << 9) | (uint64(1) << 16));
	TestEqual(TEXT("a section with nothing left drops"), Hooded.Sections.Num(), 1);
	TestEqual(TEXT("nothing worn hides nothing"), AcWornGarments::CoverBody(Body, BoneParts, 0).Indices.Num(), 9);
	// Every vertex on a worn part: nothing is left to draw, which the pilot draws as no body at all.
	Body.Vertices[4].BoneIndex = 0;
	const FAcRuntimeSkeletalMeshData Whole = AcWornGarments::CoverBody(Body, BoneParts, (uint64(1) << 9) | (uint64(1) << 16));
	TestTrue(TEXT("a wholly covered body keeps no triangle"), Whole.Indices.IsEmpty() && Whole.Sections.IsEmpty());
	return true;
}

#endif
