#include "AcCore/AcUiLayoutDat.h"

#include <cassert>
#include <vector>

using FBytes = std::vector<uint8_t>;

static void AddWord(FBytes& Bytes, uint32_t Word)
{
	for (unsigned Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
	}
}

static FBytes MakeProperties()
{
	FBytes Bytes;
	AddWord(Bytes, 0x39000001);
	AddWord(Bytes, 0);
	AddWord(Bytes, 0);
	Bytes.insert(Bytes.end(), {0, 0, 0, 4});
	AddWord(Bytes, 5); // Table key.
	AddWord(Bytes, 5); // Property name.
	AddWord(Bytes, 8); // StringInfo.
	Bytes.insert(Bytes.end(), 16, 0);
	Bytes.insert(Bytes.end(), {0, 0, 0}); // No default or bounds.
	Bytes.insert(Bytes.end(), 16, 0);
	Bytes.insert(Bytes.end(), {0, 0});
	AddWord(Bytes, 4); // Table key.
	AddWord(Bytes, 4); // Property name.
	AddWord(Bytes, 1); // Bool.
	Bytes.insert(Bytes.end(), 16, 0); // Group through patch flags.
	Bytes.insert(Bytes.end(), {1, 1, 0, 0}); // Default true, no bounds.
	Bytes.insert(Bytes.end(), 16, 0); // Timeout, policies, and flags.
	Bytes.insert(Bytes.end(), {0, 0}); // Available properties.
	// A struct (the radar's centre point) and its integer member.
	for (const uint32_t Name : {6u, 7u})
	{
		AddWord(Bytes, Name); // Table key.
		AddWord(Bytes, Name); // Property name.
		AddWord(Bytes, Name == 6 ? 18 : 2); // Struct, Integer.
		Bytes.insert(Bytes.end(), 16, 0);
		Bytes.insert(Bytes.end(), {0, 0, 0}); // No default or bounds.
		Bytes.insert(Bytes.end(), 16, 0);
		Bytes.insert(Bytes.end(), {0, 0});
	}
	return Bytes;
}

static void AddElement(FBytes& Bytes, bool bParent)
{
	AddWord(Bytes, bParent ? 31 : 32); // Table key.
	AddWord(Bytes, 0); // State id.
	Bytes.push_back(0);
	AddWord(Bytes, bParent ? 0x02 : 0x0A); // X; child also has width.
	Bytes.insert(Bytes.end(), {0, 2});
	AddWord(Bytes, 2); // Property table key.
	AddWord(Bytes, 4); // Name looked up in the master table.
	Bytes.push_back(1);
	if (!bParent)
	{
		// A struct of one integer member, 60.
		AddWord(Bytes, 6);
		AddWord(Bytes, 6);
		Bytes.insert(Bytes.end(), {0, 1});
		AddWord(Bytes, 7);
		AddWord(Bytes, 7);
		AddWord(Bytes, 60);
	}
	if (bParent)
	{
		// An inline StringInfo: kind 1, two UTF-16 units, no token, no variables.
		AddWord(Bytes, 3);
		AddWord(Bytes, 5);
		Bytes.insert(Bytes.end(), {1, 2, 'H', 0, 'i', 0, 0, 0, 0});
	}
	Bytes.push_back(1); // Media count.
	AddWord(Bytes, 5); // Image type, repeated.
	AddWord(Bytes, 5);
	AddWord(Bytes, 0x06001234);
	AddWord(Bytes, 0);
	AddWord(Bytes, bParent ? 1 : 2); // Read order.
	AddWord(Bytes, bParent ? 41 : 42); // Element id.
	AddWord(Bytes, bParent ? 3 : 7); // Type.
	Bytes.insert(Bytes.end(), 12, 0); // Both base references and default state.
	AddWord(Bytes, bParent ? 0 : 0xFFFFFFFE); // X.
	if (!bParent)
	{
		AddWord(Bytes, 90); // Width.
	}
	Bytes.insert(Bytes.end(), 16, 0); // Edge modes.
	Bytes.insert(Bytes.end(), {0, 0}); // Additional states.
	Bytes.insert(Bytes.end(), {0, static_cast<uint8_t>(bParent)});
	if (bParent)
	{
		AddElement(Bytes, false);
	}
}

int main(int ArgumentCount, char* Arguments[])
{
	using namespace AcCore;
	const FBytes Properties = MakeProperties();
	FBytes Bytes;
	AddWord(Bytes, 0x21001000);
	AddWord(Bytes, 800);
	AddWord(Bytes, 600);
	Bytes.insert(Bytes.end(), {0, 1});
	AddElement(Bytes, true);

	FUiLayoutDat Layout;
	assert(DecodeUiLayoutDat(Bytes.data(), Bytes.size(), Properties.data(), Properties.size(), Layout));
	assert(Layout.Id == 0x21001000 && Layout.DisplayWidth == 800 && Layout.DisplayHeight == 600);
	assert(Layout.Elements.size() == 1);
	const FUiLayoutElement& Root = Layout.Elements[0];
	assert(Root.Key == 31 && Root.Id == 41 && Root.Type == 3 && Root.ReadOrder == 1);
	assert(Root.X == 0 && !Root.Width && Root.Children.size() == 1);
	assert(Root.BaseState.Properties.size() == 2 && Root.BaseState.Properties[1].InlineText == u"Hi");
	assert(Root.BaseState.Properties[1].Type == EUiPropertyType::StringInfo && !Root.BaseState.Properties[1].StringId);
	const FUiLayoutElement& Child = Root.Children[0];
	assert(Child.Key == 32 && Child.Id == 42 && Child.Type == 7 && Child.ReadOrder == 2);
	assert(Child.X == -2 && Child.Width == 90 && !Child.Y && Child.Children.empty());
	// The embedded state keeps its flags, scalar properties and image media.
	assert(Child.BaseState.IncorporationFlags == 0x0A && Child.BaseState.Properties.size() == 2);
	assert(Child.BaseState.Properties[0].Name == 4 && Child.BaseState.Properties[0].Type == EUiPropertyType::Bool);
	assert(Child.BaseState.Properties[0].Word == 1);
	// A struct keeps its word members.
	const FUiLayoutProperty& Struct = Child.BaseState.Properties[1];
	assert(Struct.Name == 6 && Struct.Type == EUiPropertyType::Struct && Struct.Members.size() == 1);
	assert(Struct.Members[0].first == 7 && Struct.Members[0].second == 60);
	assert(Child.BaseState.Images.size() == 1 && Child.BaseState.Images[0].File == 0x06001234);
	assert(Child.BaseState.Images[0].DrawMode == 0 && Child.States.empty() && Child.DefaultState == 0);

	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(!DecodeUiLayoutDat(Bytes.data(), Size, Properties.data(), Properties.size(), Layout));
		assert(Layout.Elements.empty() && Layout.Id == 0);
	}
	for (size_t Size = 0; Size < Properties.size(); ++Size)
	{
		assert(!DecodeUiLayoutDat(Bytes.data(), Bytes.size(), Properties.data(), Size, Layout));
	}
	Bytes.push_back(0);
	assert(!DecodeUiLayoutDat(Bytes.data(), Bytes.size(), Properties.data(), Properties.size(), Layout));

	if (ArgumentCount == 2)
	{
		// Optional local smoke check. CI uses the fixture above and needs no licensed data.
		assert(ReadUiLayoutDat(Arguments[1], 0x2100006C, Layout));
		assert(!Layout.Elements.empty());
		assert(ReadUiLayoutDat(Arguments[1], 0x21000023, Layout));
		assert(!Layout.Elements.empty());
	}
}
