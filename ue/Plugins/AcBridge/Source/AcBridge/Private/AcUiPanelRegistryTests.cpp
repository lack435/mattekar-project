#include "AcUiPanelRegistry.h"
#include "AcUiCommand.h"
#include "AcInputActionCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPanelRegistryTest,
	"Mattekar.UI.Panels.Registry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPanelRegistryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TConstArrayView<FAcUiPanelDescriptor> Descriptors = AcUiPanels::GetDescriptors();
	TSet<FName> Ids;
	for (const FAcUiPanelDescriptor& Descriptor : Descriptors)
	{
		TestFalse(TEXT("a registered surface has a nonempty id"), Descriptor.Id.IsNone());
		bool bDuplicate = false;
		Ids.Add(Descriptor.Id, &bDuplicate);
		TestFalse(FString::Printf(TEXT("%s is unique"), *Descriptor.Id.ToString()), bDuplicate);
		const uint8 Tier = static_cast<uint8>(Descriptor.Tier);
		TestTrue(FString::Printf(TEXT("%s has one of the four ADR tiers"), *Descriptor.Id.ToString()),
			Tier <= static_cast<uint8>(EAcUiTier::Shell));
		if (!Descriptor.ToggleAction.IsNone())
		{
			TestNotNull(FString::Printf(TEXT("%s toggles through a catalogued action"),
				*Descriptor.Id.ToString()), AcInputActionCatalog::Find(Descriptor.ToggleAction));
		}
		TestTrue(FString::Printf(TEXT("%s round-trips through FindDescriptor"),
			*Descriptor.Id.ToString()), AcUiPanels::FindDescriptor(Descriptor.Id) == &Descriptor);
	}
	TestNull(TEXT("an unknown id has no descriptor"), AcUiPanels::FindDescriptor(TEXT("NoSuchPanel")));
	const FAcUiPanelDescriptor* Inventory = AcUiPanels::FindDescriptor(TEXT("Inventory"));
	if (TestNotNull(TEXT("Inventory is registered"), Inventory))
	{
		TestTrue(TEXT("Inventory is a window opened by the inventory key"),
			Inventory->Tier == EAcUiTier::Window && Inventory->ToggleAction == TEXT("ui.inventory"));
	}
	const FAcUiPanelDescriptor* Chat = AcUiPanels::FindDescriptor(TEXT("Chat"));
	if (TestNotNull(TEXT("Chat is registered"), Chat))
	{
		TestTrue(TEXT("chat shows server-authored text"), Chat->bServerAuthoredText);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPanelEscapeOrderTest,
	"Mattekar.UI.Panels.EscapeOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPanelEscapeOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The snapshot's escape_stack is read from HandleEscape's own plan.
	FAcUiEscapeInputs Inputs;
	Inputs.SurfacesTopFirst = {TEXT("Chat")};
	FAcUiEscapeWindow Inventory;
	Inventory.Id = TEXT("Inventory");
	Inventory.bEffectivelyShown = true;
	Inventory.bDismissable = true;
	FAcUiEscapeWindow Map = Inventory;
	Map.Id = TEXT("Map");
	Inputs.WindowsBottomFirst = {Inventory, Map};
	TArray<FAcUiEscapeStep> Plan;
	TArray<FName> Order;
	AcUiEscape::BuildEscapePlan(Inputs, Plan);
	AcUiPanels::BuildEscapeOrder(Plan, Order);
	const TArray<FName> Expected = {TEXT("Chat"), TEXT("Map"), TEXT("Inventory")};
	TestTrue(TEXT("surfaces newest first, then the windows top first"), Order == Expected);
	Inputs.bSystemMenuOpen = true;
	AcUiEscape::BuildEscapePlan(Inputs, Plan);
	AcUiPanels::BuildEscapeOrder(Plan, Order);
	const TArray<FName> MenuOnly = {TEXT("SystemMenu")};
	TestTrue(TEXT("an open System Menu takes Escape before anything else"), Order == MenuOnly);
	AcUiEscape::BuildEscapePlan(FAcUiEscapeInputs(), Plan);
	AcUiPanels::BuildEscapeOrder(Plan, Order);
	TestTrue(TEXT("nothing open and no menu leaves an empty stack"), Order.IsEmpty());
	return true;
}

static TArray<FString> UiConsoleTokens(const TCHAR* Line)
{
	TArray<FString> Result;
	FString(Line).ParseIntoArrayWS(Result);
	return Result;
}

static EJson UiParamType(const FJsonObject& Params, const TCHAR* Field)
{
	const TSharedPtr<FJsonValue> Value = Params.Values.FindRef(Field);
	return Value.IsValid() ? Value->Type : EJson::None;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiConsoleArgsTest,
	"Mattekar.UI.Panels.ConsoleArgs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiConsoleArgsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FJsonObject Params;
	FString Text;
	TestTrue(TEXT("list parses"), AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("list")), Params));
	TestTrue(TEXT("list carries only its action"), Params.Values.Num() == 1 &&
		Params.TryGetStringField(TEXT("action"), Text) && Text == TEXT("list"));

	TestTrue(TEXT("state with an id parses"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("state Inventory")), Params));
	TestTrue(TEXT("the second token is the panel id string"),
		Params.TryGetStringField(TEXT("id"), Text) && Text == TEXT("Inventory") &&
		UiParamType(Params, TEXT("id")) == EJson::String);

	TestTrue(TEXT("open with a numeric option parses"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("open Magic tab=2")), Params));
	double Tab = 0.0;
	TestTrue(TEXT("tab=2 becomes the number 2"),
		Params.TryGetNumberField(TEXT("tab"), Tab) && Tab == 2.0 &&
		UiParamType(Params, TEXT("tab")) == EJson::Number);

	TestTrue(TEXT("list-valued options parse"), AcUiCommand::ParseConsoleArgs(UiConsoleTokens(
		TEXT("layout_check resolutions=1280x720,1920x1080 ui_scales=1,1.5 strict=true")), Params));
	TestFalse(TEXT("a key=value second token is not an id"), Params.HasField(TEXT("id")));
	const TArray<TSharedPtr<FJsonValue>>* Resolutions = nullptr;
	if (TestTrue(TEXT("resolutions is an array"),
		Params.TryGetArrayField(TEXT("resolutions"), Resolutions)) && Resolutions->Num() == 2)
	{
		TestEqual(TEXT("resolution entries stay strings"),
			(*Resolutions)[1]->AsString(), FString(TEXT("1920x1080")));
		TestTrue(TEXT("resolution entries are strings"), (*Resolutions)[0]->Type == EJson::String);
	}
	const TArray<TSharedPtr<FJsonValue>>* Scales = nullptr;
	if (TestTrue(TEXT("ui_scales is an array"), Params.TryGetArrayField(TEXT("ui_scales"), Scales)) &&
		Scales->Num() == 2)
	{
		TestTrue(TEXT("scale entries are numbers"), (*Scales)[1]->Type == EJson::Number);
		TestEqual(TEXT("1.5 keeps its value"), (*Scales)[1]->AsNumber(), 1.5);
	}
	bool bStrict = false;
	TestTrue(TEXT("true becomes a bool"),
		Params.TryGetBoolField(TEXT("strict"), bStrict) && bStrict &&
		UiParamType(Params, TEXT("strict")) == EJson::Boolean);

	TestTrue(TEXT("profile copy takes its op and gid positionally"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("profile copy 50000012")), Params));
	TestTrue(TEXT("the gid stays a hex string"),
		Params.TryGetStringField(TEXT("gid"), Text) && Text == TEXT("50000012") &&
		UiParamType(Params, TEXT("gid")) == EJson::String);
	uint32 Gid = 0u;
	FString GidError;
	TestTrue(TEXT("the positional gid is read as hex"),
		AcUiCommand::ParseProfileGid(Params, Gid, GidError) && Gid == 0x50000012u);
	// key=value turns an all-digit value into a number; it is still the GID's hex digits.
	const TPair<const TCHAR*, uint32> KeyValueGids[] = {
		{TEXT("profile copy gid=50000012"), 0x50000012u},
		{TEXT("profile copy gid=10"), 0x10u},
		{TEXT("profile copy gid=0x5000000A"), 0x5000000Au},
		{TEXT("profile copy gid=5000000a"), 0x5000000Au},
	};
	for (const TPair<const TCHAR*, uint32>& Case : KeyValueGids)
	{
		Gid = 0u;
		TestTrue(FString::Printf(TEXT("'%s' is GID %08X"), Case.Key, Case.Value),
			AcUiCommand::ParseConsoleArgs(UiConsoleTokens(Case.Key), Params) &&
			AcUiCommand::ParseProfileGid(Params, Gid, GidError) && Gid == Case.Value);
	}
	for (const TCHAR* Line : {TEXT("profile copy gid=1.5"), TEXT("profile copy gid=123456789"),
		TEXT("profile copy gid=0"), TEXT("profile copy gid=-5"), TEXT("profile copy gid=true"),
		TEXT("profile copy gid=Radar")})
	{
		TestTrue(FString::Printf(TEXT("'%s' parses as console args"), Line),
			AcUiCommand::ParseConsoleArgs(UiConsoleTokens(Line), Params));
		TestFalse(FString::Printf(TEXT("'%s' is not a GID"), Line), AcUiCommand::ParseProfileGid(Params, Gid, GidError));
		TestTrue(TEXT("the refusal names the positional form"), GidError.Contains(TEXT("ac.Ui profile copy")));
	}

	TestFalse(TEXT("an empty line is refused"), AcUiCommand::ParseConsoleArgs({}, Params));
	TestFalse(TEXT("a key without a value is refused"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("open Magic tab=")), Params));
	TestFalse(TEXT("a value without a key is refused"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("open Magic =2")), Params));
	TestFalse(TEXT("a doubled '=' is refused"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("open Magic tab=2=3")), Params));
	TestFalse(TEXT("a repeated key is refused"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("open Magic tab=1 tab=2")), Params));
	TestFalse(TEXT("an empty list entry is refused"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("layout_check ui_scales=1,,2")), Params));
	TestFalse(TEXT("a stray positional token is refused"),
		AcUiCommand::ParseConsoleArgs(UiConsoleTokens(TEXT("state Inventory Magic")), Params));
	return true;
}

// #2395: profile status reports what the character's file holds beyond a place: its top-level `character`, the effect
// pins, and a HUD element's look and options, in the file's own field names.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiProfileStatusTest,
	"Mattekar.UI.Panels.ProfileStatusReportsPinsLookAndCharacter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiProfileStatusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("UiProfileStatus"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000cd");
	Scope.bWritable = true;
	const FString File = FPaths::Combine(Root, TEXT("Accounts"), Scope.Token, TEXT("Layout"), TEXT("50000031.json"));
	FFileHelper::SaveStringToFile(FString(TEXT(R"({"schema":"mattekar.ui.layout","version":1,"character":"Ander",)"
		R"("panels":{"Radar":{"anchor":[0.25,0.5]},)"
		R"("Vitals":{"visible":false,"scale":1.23456,"opacity":0.6,"options":{"Layout":"Stacked","Style":"Bars"}},)"
		R"("EffectPins":{"pins":[{"category":7,"spell":2001,"name":"Strength Self I","icon":42},)"
		R"({"category":0,"spell":3002,"name":"","icon":0}]}}})")), *File,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

	FAcLayoutProfileStore Store;
	Store.SetRoot(Root);
	FJsonObject Inactive;
	AcUiCommand::WriteProfileStatus(Store, Inactive);
	TestFalse(TEXT("an inactive store reports no character"), Inactive.HasField(TEXT("character")));
	TestFalse(TEXT("nor any panel"), Inactive.HasField(TEXT("panels")));

	Store.Activate(Scope, 0x50000031u);
	ON_SCOPE_EXIT { Store.Deactivate(); };
	FJsonObject Json;
	AcUiCommand::WriteProfileStatus(Store, Json);
	FString Text;
	TestTrue(TEXT("the file's character is reported"), Json.TryGetStringField(TEXT("character"), Text) &&
		Text == TEXT("Ander"));
	TMap<FString, TSharedPtr<FJsonObject>> Panels;
	const TArray<TSharedPtr<FJsonValue>>* PanelValues = nullptr;
	if (!TestTrue(TEXT("panels are listed"), Json.TryGetArrayField(TEXT("panels"), PanelValues)))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *PanelValues)
	{
		const TSharedPtr<FJsonObject> Panel = Value->AsObject();
		Panels.Add(Panel->GetStringField(TEXT("id")), Panel);
	}

	const TSharedPtr<FJsonObject>* Vitals = Panels.Find(TEXT("Vitals"));
	if (TestTrue(TEXT("Vitals is listed"), Vitals != nullptr))
	{
		bool bVisible = true;
		double Scale = 0.0;
		double Opacity = 0.0;
		TestTrue(TEXT("its visibility"), (*Vitals)->TryGetBoolField(TEXT("visible"), bVisible) && !bVisible);
		TestTrue(TEXT("its scale, unrounded"), (*Vitals)->TryGetNumberField(TEXT("scale"), Scale) && Scale == 1.23456);
		TestTrue(TEXT("its opacity"), (*Vitals)->TryGetNumberField(TEXT("opacity"), Opacity) && Opacity == 0.6);
		const TSharedPtr<FJsonObject>* Options = nullptr;
		TestTrue(TEXT("its options, each as held"), (*Vitals)->TryGetObjectField(TEXT("options"), Options) &&
			(*Options)->Values.Num() == 2 && (*Options)->GetStringField(TEXT("Layout")) == TEXT("Stacked") &&
			(*Options)->GetStringField(TEXT("Style")) == TEXT("Bars"));
		TestFalse(TEXT("an element without a place reports none"), (*Vitals)->HasField(TEXT("anchor")));
	}

	const TSharedPtr<FJsonObject>* Pins = Panels.Find(TEXT("EffectPins"));
	const TArray<TSharedPtr<FJsonValue>>* PinValues = nullptr;
	if (TestTrue(TEXT("EffectPins is listed with its pins"), Pins != nullptr &&
		(*Pins)->TryGetArrayField(TEXT("pins"), PinValues) && PinValues->Num() == 2))
	{
		const TSharedPtr<FJsonObject> First = (*PinValues)[0]->AsObject();
		const TSharedPtr<FJsonObject> Second = (*PinValues)[1]->AsObject();
		TestTrue(TEXT("the first pin's key and cache, in pin order"),
			First->GetNumberField(TEXT("category")) == 7.0 && First->GetNumberField(TEXT("spell")) == 2001.0 &&
			First->GetStringField(TEXT("name")) == TEXT("Strength Self I") && First->GetNumberField(TEXT("icon")) == 42.0);
		TestTrue(TEXT("a pin by spell"), Second->GetNumberField(TEXT("category")) == 0.0 &&
			Second->GetNumberField(TEXT("spell")) == 3002.0);
	}

	const TSharedPtr<FJsonObject>* Radar = Panels.Find(TEXT("Radar"));
	if (TestTrue(TEXT("Radar is listed"), Radar != nullptr))
	{
		TestTrue(TEXT("a placed panel keeps its anchor"), (*Radar)->HasField(TEXT("anchor")));
		for (const TCHAR* Field : {TEXT("visible"), TEXT("scale"), TEXT("opacity"), TEXT("options"), TEXT("pins")})
		{
			TestFalse(FString::Printf(TEXT("a panel without %s reports none"), Field), (*Radar)->HasField(Field));
		}
	}
	TestFalse(TEXT("reading the status writes nothing"), Store.HasPendingWrite());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
