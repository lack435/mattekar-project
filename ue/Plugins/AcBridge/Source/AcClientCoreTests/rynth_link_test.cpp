#include "AcCore/AcRynthLink.h"

#include <cassert>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace AcCore::RynthLink
{

static uint32_t U32At(const std::vector<uint8_t>& Bytes, size_t At)
{
	uint32_t Value = 0;
	std::memcpy(&Value, Bytes.data() + At, 4);
	return Value;
}

static float F32At(const std::vector<uint8_t>& Bytes, size_t At)
{
	float Value = 0.0f;
	std::memcpy(&Value, Bytes.data() + At, 4);
	return Value;
}

static void TestPoseLayout()
{
	FObjectPosition Position;
	Position.CellId = 0xA9B40021;
	Position.Origin = {84.5f, 12.25f, 94.0f};
	Position.Rotation = {0.5f, 0.0f, 0.0f, -0.866f};
	std::vector<uint8_t> Out;
	AppendPose(Out, Position, true);
	assert(Out.size() == 4 + 1 + 33);
	assert(U32At(Out, 0) == 34);
	assert(Out[4] == Pose);
	assert(U32At(Out, 5) == 0xA9B40021);
	assert(F32At(Out, 9) == 84.5f && F32At(Out, 13) == 12.25f && F32At(Out, 17) == 94.0f);
	assert(F32At(Out, 21) == 0.5f && F32At(Out, 33) == -0.866f);
	assert(Out[37] == 1);
}

static void TestServerTimeAndSelection()
{
	std::vector<uint8_t> Out;
	AppendServerTime(Out, 1234567.25);
	assert(U32At(Out, 0) == 9 && Out[4] == ServerTime);
	double Seconds = 0.0;
	std::memcpy(&Seconds, Out.data() + 5, 8);
	assert(Seconds == 1234567.25);

	Out.clear();
	AppendSelection(Out, 0x80001234);
	assert(U32At(Out, 0) == 5 && Out[4] == Selection && U32At(Out, 5) == 0x80001234);

	Out.clear();
	AppendCoordinateClick(Out, -61.4, 82.5);
	assert(Out.size() == 5 + 16 && U32At(Out, 0) == 17 && Out[4] == CoordinateClick);
	double NorthSouth = 0.0;
	double EastWest = 0.0;
	std::memcpy(&NorthSouth, Out.data() + 5, 8);
	std::memcpy(&EastWest, Out.data() + 13, 8);
	assert(NorthSouth == -61.4 && EastWest == 82.5);

	// Negative zero is normalized to positive zero on the wire.
	Out.clear();
	AppendCoordinateClick(Out, -0.0, -0.0);
	uint64_t NsBits = 1;
	uint64_t EwBits = 1;
	std::memcpy(&NsBits, Out.data() + 5, 8);
	std::memcpy(&EwBits, Out.data() + 13, 8);
	assert(NsBits == 0 && EwBits == 0);
}

static void TestGameActionSplit()
{
	// 0xF7B1, sequence 7, action 0x004A (cast on target), target, spell.
	const std::vector<uint8_t> Message = {0xB1, 0xF7, 0, 0, 7, 0, 0, 0, 0x4A, 0, 0, 0, 0x34, 0x12, 0, 0x80, 0x2A, 0, 0, 0};
	uint32_t Type = 0;
	const uint8_t* Payload = nullptr;
	size_t PayloadSize = 0;
	assert(SplitGameAction(Message.data(), Message.size(), Type, Payload, PayloadSize));
	assert(Type == 0x4A && PayloadSize == 8 && Payload == Message.data() + 12);

	std::vector<uint8_t> Out;
	AppendOwnAction(Out, Type, Payload, PayloadSize);
	assert(U32At(Out, 0) == 1 + 4 + 8 && Out[4] == OwnAction && U32At(Out, 5) == 0x4A && U32At(Out, 9) == 0x80001234);

	// Another message, or a truncated action, is not one.
	const std::vector<uint8_t> Event = {0xB0, 0xF7, 0, 0, 7, 0, 0, 0, 0x4A, 0, 0, 0};
	assert(!SplitGameAction(Event.data(), Event.size(), Type, Payload, PayloadSize));
	assert(!SplitGameAction(Message.data(), 11, Type, Payload, PayloadSize));
}

static void TestCommandPrefixes()
{
	const std::vector<std::string> Prefixes = {"/ra", "/rynth"};
	assert(MatchesCommandPrefix("/ra start", Prefixes));
	assert(MatchesCommandPrefix("/RA", Prefixes));
	assert(MatchesCommandPrefix("/Rynth help", Prefixes));
	assert(!MatchesCommandPrefix("/rain", Prefixes));
	assert(!MatchesCommandPrefix("/r", Prefixes));
	assert(!MatchesCommandPrefix("hello /ra", Prefixes));
	assert(!MatchesCommandPrefix("/ra start", {}));
	assert(!MatchesCommandPrefix("/ra", {""}));
}

static std::vector<uint8_t> Framed(uint8_t Type, const std::vector<uint8_t>& Body)
{
	std::vector<uint8_t> Out;
	AppendFrame(Out, Type, Body.data(), Body.size());
	return Out;
}

static void TestReaderSplitsAndJoins()
{
	std::vector<uint8_t> Stream = Framed(Print, {0x1A, 0, 0, 0, 'h', 'i'});
	const std::vector<uint8_t> Second = Framed(Select, {0x34, 0x12, 0, 0x80});
	Stream.insert(Stream.end(), Second.begin(), Second.end());
	const std::vector<uint8_t> Empty = Framed(0x92, {});
	Stream.insert(Stream.end(), Empty.begin(), Empty.end());

	// Byte by byte: a frame comes out only once it is whole.
	FFrameReader Reader;
	std::vector<FFrame> Frames;
	for (const uint8_t Byte : Stream)
	{
		Reader.Append(&Byte, 1);
		FFrame Frame;
		while (Reader.Next(Frame) == FFrameReader::EStatus::Frame)
		{
			Frames.push_back(Frame);
		}
	}
	assert(Frames.size() == 3);
	FPrintRequest Request;
	assert(Frames[0].Type == Print && DecodePrint(Frames[0].Body, Request));
	assert(Request.ChatType == 0x1A && Request.Text == "hi");
	uint32_t ObjectId = 0;
	assert(Frames[1].Type == Select && DecodeObjectId(Frames[1].Body, ObjectId) && ObjectId == 0x80001234);
	assert(Frames[2].Type == 0x92 && Frames[2].Body.empty());
	assert(Reader.GetBufferedBytes() == 0);

	// All at once.
	FFrameReader Whole;
	Whole.Append(Stream.data(), Stream.size());
	FFrame Frame;
	int Count = 0;
	while (Whole.Next(Frame) == FFrameReader::EStatus::Frame)
	{
		++Count;
	}
	assert(Count == 3);
}

static void TestReaderRejectsBadLengths()
{
	const uint8_t Zero[] = {0, 0, 0, 0, 0x83};
	FFrameReader Reader;
	Reader.Append(Zero, sizeof(Zero));
	FFrame Frame;
	assert(Reader.Next(Frame) == FFrameReader::EStatus::Malformed);

	const uint32_t TooLong = MaxFrameLength + 1;
	uint8_t Huge[4] = {};
	std::memcpy(Huge, &TooLong, 4);
	FFrameReader Second;
	Second.Append(Huge, sizeof(Huge));
	assert(Second.Next(Frame) == FFrameReader::EStatus::Malformed);

	// The largest frame waits for its bytes rather than failing.
	uint8_t Largest[4] = {};
	std::memcpy(Largest, &MaxFrameLength, 4);
	FFrameReader Third;
	Third.Append(Largest, sizeof(Largest));
	assert(Third.Next(Frame) == FFrameReader::EStatus::NeedMore);
}

static void TestShortBodies()
{
	FPrintRequest Request;
	assert(!DecodePrint({1, 2, 3}, Request));
	uint32_t ObjectId = 0;
	assert(!DecodeObjectId({1, 2}, ObjectId));
}

static void PutU32(std::vector<uint8_t>& Out, uint32_t Value)
{
	for (int Shift = 0; Shift < 32; Shift += 8)
	{
		Out.push_back(static_cast<uint8_t>(Value >> Shift));
	}
}

static void PutF32(std::vector<uint8_t>& Out, float Value)
{
	uint32_t Bits = 0;
	std::memcpy(&Bits, &Value, sizeof(Bits));
	PutU32(Out, Bits);
}

// The game's string: u16 length, the bytes, zeros until the two fill a multiple of 4.
static void PutString(std::vector<uint8_t>& Out, const std::string& Text)
{
	Out.push_back(static_cast<uint8_t>(Text.size()));
	Out.push_back(static_cast<uint8_t>(Text.size() >> 8));
	Out.insert(Out.end(), Text.begin(), Text.end());
	const size_t Padding = (4 - (2 + Text.size()) % 4) % 4;
	Out.insert(Out.end(), Padding, 0);
}

static bool Decodes(uint32_t Type, const std::vector<uint8_t>& Payload, FAction& Out)
{
	return DecodeAction(Type, Payload.data(), Payload.size(), Out);
}

static void TestActionDecoding()
{
	FAction Action;
	std::vector<uint8_t> Attack;
	PutU32(Attack, 0x80001234u);
	PutU32(Attack, 2);
	PutF32(Attack, 0.75f);
	assert(Decodes(ActionType::MeleeAttack, Attack, Action));
	assert(Action.Object == 0x80001234u && Action.Second == 2 && Action.Power == 0.75f);
	// Exact size: a byte more or less is refused.
	std::vector<uint8_t> Longer = Attack;
	Longer.push_back(0);
	assert(!Decodes(ActionType::MeleeAttack, Longer, Action));
	assert(!Decodes(ActionType::MeleeAttack, {Attack.begin(), Attack.end() - 1}, Action));
	std::vector<uint8_t> BadHeight;
	PutU32(BadHeight, 0x80001234u);
	PutU32(BadHeight, 4);
	PutF32(BadHeight, 0.5f);
	assert(!Decodes(ActionType::MissileAttack, BadHeight, Action));
	std::vector<uint8_t> BadPower;
	PutU32(BadPower, 0x80001234u);
	PutU32(BadPower, 1);
	PutF32(BadPower, std::numeric_limits<float>::quiet_NaN());
	assert(!Decodes(ActionType::MeleeAttack, BadPower, Action));

	// Strings: "@hi" fills 2 + 3 = 5 bytes, padded to 8.
	std::vector<uint8_t> Talk;
	PutString(Talk, "@hi");
	assert(Talk.size() == 8);
	assert(Decodes(ActionType::Talk, Talk, Action) && Action.Text == "@hi");
	assert(!Decodes(ActionType::Talk, {Talk.begin(), Talk.end() - 1}, Action));
	std::vector<uint8_t> Tell;
	PutString(Tell, "hello there");
	PutString(Tell, "Bob");
	assert(Decodes(ActionType::Tell, Tell, Action) && Action.Text == "hello there" && Action.Name == "Bob");
	std::vector<uint8_t> Empty;
	PutString(Empty, "");
	assert(!Decodes(ActionType::Emote, Empty, Action));

	std::vector<uint8_t> Split;
	PutU32(Split, 0x80000010u);
	PutU32(Split, 0x50000001u);
	PutU32(Split, 0);
	PutU32(Split, 5);
	assert(Decodes(ActionType::SplitToContainer, Split, Action));
	assert(Action.Object == 0x80000010u && Action.Second == 0x50000001u && Action.Placement == 0 && Action.Amount == 5);
	std::vector<uint8_t> NoAmount;
	PutU32(NoAmount, 0x80000010u);
	PutU32(NoAmount, 0x80000011u);
	PutU32(NoAmount, 0);
	assert(!Decodes(ActionType::MergeStacks, NoAmount, Action));

	// Raises (0x0044-0x0046) and train (0x0047): the target's id, then the XP or credits.
	for (uint32_t Type = ActionType::RaiseVital; Type <= ActionType::TrainSkill; ++Type)
	{
		std::vector<uint8_t> Advance;
		PutU32(Advance, 5);
		assert(!Decodes(Type, Advance, Action));
		PutU32(Advance, 13200000);
		assert(Decodes(Type, Advance, Action) && Action.Object == 5 && Action.Second == 13200000);
		Advance.push_back(0);
		assert(!Decodes(Type, Advance, Action));
		std::vector<uint8_t> NoTarget;
		PutU32(NoTarget, 0);
		PutU32(NoTarget, 100);
		assert(!Decodes(Type, NoTarget, Action));
		// XP amounts are signed.
		std::vector<uint8_t> Negative;
		PutU32(Negative, 5);
		PutU32(Negative, 0x80000000u);
		assert(Decodes(Type, Negative, Action) == (Type == ActionType::TrainSkill));
		// Only a train may cost nothing.
		std::vector<uint8_t> Free;
		PutU32(Free, 5);
		PutU32(Free, 0);
		assert(Decodes(Type, Free, Action) == (Type == ActionType::TrainSkill));
	}

	std::vector<uint8_t> Mode;
	PutU32(Mode, 3);
	assert(!Decodes(ActionType::ChangeCombatMode, Mode, Action));
	assert(Decodes(ActionType::CancelAttack, {}, Action));
	assert(!Decodes(ActionType::CancelAttack, {0}, Action));

	std::vector<uint8_t> Salvage;
	PutU32(Salvage, 0x80000020u);
	PutU32(Salvage, 2);
	PutU32(Salvage, 0x80000021u);
	PutU32(Salvage, 0x80000022u);
	assert(Decodes(ActionType::Salvage, Salvage, Action) && Action.Items.size() == 2 && Action.Items[1] == 0x80000022u);
	std::vector<uint8_t> ShortSalvage(Salvage.begin(), Salvage.end() - 4);
	assert(!Decodes(ActionType::Salvage, ShortSalvage, Action));
	std::vector<uint8_t> HugeSalvage;
	PutU32(HugeSalvage, 0x80000020u);
	PutU32(HugeSalvage, MaxSalvageItems + 1);
	assert(!Decodes(ActionType::Salvage, HugeSalvage, Action));

	// Drop (0x001B): the item alone.
	std::vector<uint8_t> Drop;
	assert(!Decodes(ActionType::Drop, Drop, Action));
	PutU32(Drop, 0x80000010u);
	assert(Decodes(ActionType::Drop, Drop, Action) && Action.Object == 0x80000010u);
	PutU32(Drop, 1);
	assert(!Decodes(ActionType::Drop, Drop, Action));
	assert(!Decodes(ActionType::Drop, {0, 0, 0, 0}, Action));

	// Recalls (#9234): the type alone.
	for (const uint32_t Type : {0x0063u, 0x0262u, 0x0278u, 0x028Du, 0x02ABu})
	{
		assert(Decodes(Type, {}, Action) && Action.Type == Type);
		assert(!Decodes(Type, {0}, Action));
		assert(!Decodes(Type, {0, 0, 0, 0}, Action));
	}

	// Vendor orders (#9329): the vendor, the count, an amount and an item per line; a buy ends with the currency.
	std::vector<uint8_t> Sale;
	for (const uint32_t Word : {0x70000001u, 2u, 6u, 0x80000001u, 0x7FFFFFu, 0x80000002u})
	{
		PutU32(Sale, Word);
	}
	assert(Decodes(ActionType::VendorSell, Sale, Action) && Action.Object == 0x70000001u);
	assert(Action.Items == (std::vector<uint32_t>{0x80000001u, 0x80000002u}));
	assert(Action.Amounts == (std::vector<uint32_t>{6u, 0x7FFFFFu}));
	assert(!Decodes(ActionType::VendorBuy, Sale, Action));
	assert(!Decodes(ActionType::VendorSell, std::vector<uint8_t>(Sale.begin(), Sale.end() - 4), Action));
	std::vector<uint8_t> Purchase = Sale;
	PutU32(Purchase, 20630);
	assert(Decodes(ActionType::VendorBuy, Purchase, Action) && Action.Second == 20630 && Action.Items.size() == 2);
	assert(!Decodes(ActionType::VendorSell, Purchase, Action));
	PutU32(Purchase, 0);
	assert(!Decodes(ActionType::VendorBuy, Purchase, Action));
	const auto Sells = [&Action](std::initializer_list<uint32_t> Words)
	{
		std::vector<uint8_t> Order;
		for (const uint32_t Word : Words)
		{
			PutU32(Order, Word);
		}
		return Decodes(ActionType::VendorSell, Order, Action);
	};
	assert(Sells({0x70000001u, 1, 1, 0x80000001u}));
	assert(!Sells({0, 1, 1, 0x80000001u}) && !Sells({0x70000001u, 0}) && !Sells({0x70000001u, MaxVendorLines + 1}));
	assert(!Sells({0x70000001u, 1, 0, 0x80000001u}) && !Sells({0x70000001u, 1, 0x800000u, 0x80000001u}) &&
		!Sells({0x70000001u, 1, 1, 0}));

	// Trades: a target, an item and its slot, nothing, or the game's whole Trade object.
	std::vector<uint8_t> Target;
	PutU32(Target, 0x50000002u);
	assert(Decodes(ActionType::TradeOpen, Target, Action) && Action.Object == 0x50000002u);
	assert(!Decodes(ActionType::TradeOpen, {0, 0, 0, 0}, Action));
	assert(!Decodes(ActionType::TradeAdd, Target, Action));
	PutU32(Target, 0);
	assert(Decodes(ActionType::TradeAdd, Target, Action) && Action.Object == 0x50000002u);
	assert(!Decodes(ActionType::TradeOpen, Target, Action));
	PutU32(Target, 0);
	assert(!Decodes(ActionType::TradeAdd, Target, Action));
	for (const uint32_t Type : {ActionType::TradeClose, ActionType::TradeDecline, ActionType::TradeReset})
	{
		assert(Decodes(Type, {}, Action));
		assert(!Decodes(Type, {0, 0, 0, 0}, Action));
	}
	std::vector<uint8_t> Accept;
	for (const uint32_t Word : {0x50000002u, 0u, 0x40080000u, 2u, 1u, 1u, 0u, 1u, 0x80000001u, 0u, 2u, 0x80000002u, 0u,
		0x80000003u, 0u})
	{
		PutU32(Accept, Word);
	}
	assert(Decodes(ActionType::TradeAccept, Accept, Action) && Action.Object == 0x50000002u && Action.Stamp == 3.0);
	assert(Action.Items == (std::vector<uint32_t>{0x80000001u}));
	assert(Action.PartnerItems == (std::vector<uint32_t>{0x80000002u, 0x80000003u}));
	assert(!Decodes(ActionType::TradeAccept, std::vector<uint8_t>(Accept.begin(), Accept.end() - 4), Action));
	PutU32(Accept, 0);
	assert(!Decodes(ActionType::TradeAccept, Accept, Action));
	Accept.resize(Accept.size() - 4);
	Accept[20] = 2; // The player's acceptance is a flag.
	assert(!Decodes(ActionType::TradeAccept, Accept, Action));
	Accept[20] = 1;
	Accept[12] = 0; // The stage of no trade.
	assert(!Decodes(ActionType::TradeAccept, Accept, Action));
	Accept[12] = 2;
	assert(Decodes(ActionType::TradeAccept, Accept, Action));

	// Ping (0x01E9) is not Rynth's: refused like any other unknown type.
	assert(!Decodes(0x01E9, {}, Action));
}

static void TestSendActionAndResult()
{
	std::vector<uint8_t> Body;
	PutU32(Body, 7);
	PutU32(Body, ActionType::Use);
	PutU32(Body, 0x80000010u);
	uint32_t Id = 0;
	uint32_t Type = 0;
	const uint8_t* Payload = nullptr;
	size_t Size = 0;
	assert(SplitSendAction(Body, true, Id, Type, Payload, Size));
	assert(Id == 7 && Type == ActionType::Use && Size == 4 && U32At(Body, 8) == 0x80000010u && Payload == Body.data() + 8);
	assert(SplitSendAction(Body, false, Id, Type, Payload, Size));
	assert(Id == 0 && Type == 7 && Size == 8);
	assert(!SplitSendAction({1, 2, 3, 4, 5}, true, Id, Type, Payload, Size));

	std::vector<uint8_t> Out;
	AppendActionResult(Out, 9, EActionStatus::Busy, 0x1D);
	assert(Out.size() == 5 + 9);
	assert(U32At(Out, 0) == 10 && Out[4] == ActionResult);
	assert(U32At(Out, 5) == 9 && Out[9] == 1 && U32At(Out, 10) == 0x1D);
}
static void PutU16(std::vector<uint8_t>& Out, uint16_t Value)
{
	Out.push_back(static_cast<uint8_t>(Value));
	Out.push_back(static_cast<uint8_t>(Value >> 8));
}

static void PutU64(std::vector<uint8_t>& Out, uint64_t Value)
{
	PutU32(Out, static_cast<uint32_t>(Value));
	PutU32(Out, static_cast<uint32_t>(Value >> 32));
}

// A UI_FRAME body with one draw list: a quad (four vertices, six indices) drawn by one command.
static std::vector<uint8_t> QuadFrame(uint32_t Sequence, uint8_t Flags, uint32_t VertexOffset = 0, uint32_t ElementCount = 6)
{
	std::vector<uint8_t> Body;
	PutU32(Body, Sequence);
	Body.push_back(Flags);
	PutU32(Body, 1);
	PutU32(Body, 4);
	PutU32(Body, 6);
	PutU32(Body, 1);
	const float Corners[4][2] = {{10.0f, 20.0f}, {110.0f, 20.0f}, {110.0f, 70.0f}, {10.0f, 70.0f}};
	for (const auto& Corner : Corners)
	{
		PutF32(Body, Corner[0]);
		PutF32(Body, Corner[1]);
		PutF32(Body, 0.5f);
		PutF32(Body, 0.25f);
		Body.insert(Body.end(), {255, 128, 0, 200});
	}
	const uint16_t Indices[] = {0, 1, 2, 0, 2, 3};
	for (const uint16_t Index : Indices)
	{
		PutU16(Body, Index);
	}
	PutF32(Body, 0.0f);
	PutF32(Body, 0.0f);
	PutF32(Body, 640.0f);
	PutF32(Body, 480.0f);
	PutU64(Body, Ui::FontAtlas);
	PutU32(Body, VertexOffset);
	PutU32(Body, 0);
	PutU32(Body, ElementCount);
	return Body;
}

static void TestUiTextures()
{
	// A texture's pixels are exactly its size; a delete carries nothing after its op.
	std::vector<uint8_t> Atlas;
	PutU64(Atlas, Ui::FontAtlas);
	Atlas.push_back(1);
	PutU16(Atlas, 2);
	PutU16(Atlas, 1);
	Atlas.insert(Atlas.end(), {1, 2, 3, 4, 5, 6, 7, 8});
	FUiTexture Texture;
	assert(DecodeUiTexture(Atlas, Texture) && Texture.bSet && Texture.Id == Ui::FontAtlas);
	assert(Texture.Width == 2 && Texture.Height == 1 && Texture.Rgba.size() == 8 && Texture.Rgba[7] == 8);
	Atlas.pop_back();
	assert(!DecodeUiTexture(Atlas, Texture));

	std::vector<uint8_t> Delete;
	PutU64(Delete, 7);
	Delete.push_back(0);
	assert(DecodeUiTexture(Delete, Texture) && !Texture.bSet && Texture.Id == 7);
	Delete.push_back(0);
	assert(!DecodeUiTexture(Delete, Texture));
	std::vector<uint8_t> BadOp;
	PutU64(BadOp, 7);
	BadOp.push_back(2);
	assert(!DecodeUiTexture(BadOp, Texture));
}

static void TestUiFrames()
{
	FUiFrame Frame;
	assert(DecodeUiFrame(QuadFrame(9, Ui::PointerCaptured), Frame));
	assert(Frame.Sequence == 9 && Frame.Flags == Ui::PointerCaptured && Frame.Lists.size() == 1);
	const FUiDrawList& List = Frame.Lists[0];
	assert(List.Vertices.size() == 4 && List.Vertices[2].X == 110.0f && List.Vertices[2].Y == 70.0f);
	assert(List.Vertices[0].U == 0.5f && List.Vertices[0].V == 0.25f && List.Vertices[0].G == 128 && List.Vertices[0].A == 200);
	assert(List.Indices.size() == 6 && List.Indices[5] == 3);
	assert(List.Commands.size() == 1 && List.Commands[0].Texture == Ui::FontAtlas && List.Commands[0].ClipX1 == 640.0f);
	assert(List.Commands[0].ElementCount == 6);

	// A command that would draw past its indices or vertices, a count of lists the body cannot hold, or bytes left
	// over: the whole frame is refused.
	assert(!DecodeUiFrame(QuadFrame(1, 0, 0, 7), Frame));
	assert(!DecodeUiFrame(QuadFrame(1, 0, 1), Frame));
	std::vector<uint8_t> Trailing = QuadFrame(1, 0);
	Trailing.push_back(0);
	assert(!DecodeUiFrame(Trailing, Frame));
	std::vector<uint8_t> Claims;
	PutU32(Claims, 1);
	Claims.push_back(0);
	PutU32(Claims, 0x10000000u);
	assert(!DecodeUiFrame(Claims, Frame));
	// More lists than any ImGui frame has, even empty ones the body holds, are refused before they are made.
	std::vector<uint8_t> Many;
	PutU32(Many, 1);
	Many.push_back(0);
	PutU32(Many, Ui::MaxDrawLists + 1);
	Many.insert(Many.end(), static_cast<size_t>(Ui::MaxDrawLists + 1) * 12, 0);
	assert(!DecodeUiFrame(Many, Frame));
	Many.resize(9 + static_cast<size_t>(Ui::MaxDrawLists) * 12);
	Many[5] = static_cast<uint8_t>(Ui::MaxDrawLists);
	Many[6] = static_cast<uint8_t>(Ui::MaxDrawLists >> 8);
	assert(DecodeUiFrame(Many, Frame) && Frame.Lists.size() == Ui::MaxDrawLists);
	std::vector<uint8_t> Empty;
	PutU32(Empty, 2);
	Empty.push_back(0);
	PutU32(Empty, 0);
	assert(DecodeUiFrame(Empty, Frame) && Frame.Lists.empty());
}

static void TestUiViewAndInput()
{
	std::vector<uint8_t> Out;
	AppendUiView(Out, 1280.0f, 720.0f, 1.5f, true);
	assert(U32At(Out, 0) == 14 && Out[4] == UiView);
	assert(F32At(Out, 5) == 1280.0f && F32At(Out, 9) == 720.0f && F32At(Out, 13) == 1.5f && Out[17] == 1);

	std::vector<uint8_t> Events;
	AppendUiMousePosition(Events, 70.0f, 178.0f);
	AppendUiMouseButton(Events, 0, true);
	AppendUiWheel(Events, 0.0f, -1.0f);
	AppendUiKey(Events, 0x10D, false);
	AppendUiCharacter(Events, 0x1F600);
	AppendUiFocusLost(Events);
	assert(Events.size() == 9 + 3 + 9 + 4 + 5 + 1);
	assert(Events[0] == Ui::MousePosition && F32At(Events, 1) == 70.0f && F32At(Events, 5) == 178.0f);
	assert(Events[9] == Ui::MouseButton && Events[10] == 0 && Events[11] == 1);
	assert(Events[12] == Ui::Wheel && F32At(Events, 17) == -1.0f);
	assert(Events[21] == Ui::KeyEvent && Events[22] == 0x0D && Events[23] == 0x01 && Events[24] == 0);
	assert(Events[25] == Ui::Character && U32At(Events, 26) == 0x1F600);
	assert(Events[30] == Ui::FocusLost);

	// Only the pointer moves with the scale, wherever it stands in the list; a cut-short event is left alone.
	std::vector<uint8_t> Scaled;
	AppendUiWheel(Scaled, 0.0f, -1.0f);
	AppendUiKey(Scaled, 0x10D, false);
	AppendUiCharacter(Scaled, 0x1F600);
	AppendUiMouseButton(Scaled, 0, true);
	AppendUiFocusLost(Scaled);
	const std::vector<uint8_t> Others = Scaled;
	AppendUiMousePosition(Scaled, 70.0f, 178.0f);
	const size_t Position = Others.size() + 1;
	Scaled.push_back(Ui::MousePosition);
	ScaleUiPointer(Scaled, 0.5f);
	assert(std::equal(Others.begin(), Others.end(), Scaled.begin()));
	assert(F32At(Scaled, Position) == 35.0f && F32At(Scaled, Position + 4) == 89.0f);

	FUiFrame Frame;
	assert(DecodeUiFrame(QuadFrame(9, 0), Frame));
	ScaleUiFrame(Frame, 2.0f);
	assert(Frame.Lists[0].Vertices[2].X == 220.0f && Frame.Lists[0].Vertices[2].Y == 140.0f);
	assert(Frame.Lists[0].Vertices[0].U == 0.5f && Frame.Lists[0].Vertices[0].V == 0.25f);
	assert(Frame.Lists[0].Commands[0].ClipX1 == 1280.0f && Frame.Lists[0].Commands[0].ClipY1 == 960.0f);
}

static void PutShape(std::vector<uint8_t>& Out, uint8_t Kind, uint32_t Argb, std::initializer_list<float> Values)
{
	Out.push_back(Kind);
	PutU32(Out, Argb);
	for (const float Value : Values)
	{
		PutF32(Out, Value);
	}
}

static void TestDraw3D()
{
	std::vector<uint8_t> Body;
	PutU32(Body, 0xA9B40000);
	PutU32(Body, 5);
	PutShape(Body, Shapes::Line, 0xFF00FF00, {1, 2, 3, 4, 5, 6, 0.25f});
	PutShape(Body, Shapes::Ring, 0x8000FFFF, {10, 20, 30, 2, 0.1f, 0.5f});
	PutShape(Body, Shapes::Triangle, 0x40FF0000, {0, 0, 0, 1, 0, 0, 0, 0, 1});
	// A kind this client does not know: the reading stops there, the shape after it is not read.
	PutShape(Body, 9, 0xFFFFFFFF, {0});
	PutShape(Body, Shapes::Line, 0xFFFFFFFF, {0, 0, 0, 1, 1, 1, 1});
	FDraw3D Draw;
	assert(DecodeDraw3D(Body, Draw));
	assert(Draw.Landblock == 0xA9B40000 && Draw.Shapes.size() == 3);
	assert(Draw.Shapes[0].Kind == Shapes::Line && Draw.Shapes[0].Argb == 0xFF00FF00 && Draw.Shapes[0].Values[6] == 0.25f);
	assert(Draw.Shapes[1].Kind == Shapes::Ring && Draw.Shapes[1].Values[3] == 2.0f && Draw.Shapes[1].Values[5] == 0.5f);
	assert(Draw.Shapes[2].Kind == Shapes::Triangle && Draw.Shapes[2].Values[8] == 1.0f);

	// An empty set clears; a header cut short is no frame; a shape cut short ends the reading.
	std::vector<uint8_t> Empty;
	PutU32(Empty, 0);
	PutU32(Empty, 0);
	assert(DecodeDraw3D(Empty, Draw) && Draw.Landblock == 0 && Draw.Shapes.empty());
	assert(!DecodeDraw3D(std::vector<uint8_t>(Empty.begin(), Empty.end() - 1), Draw));
	std::vector<uint8_t> Cut = Body;
	Cut.resize(8 + 5 + 7 * 4 + 5 + 3 * 4);
	assert(DecodeDraw3D(Cut, Draw) && Draw.Shapes.size() == 1);

	// A value that is not a number skips its shape; past a kind's limit the extra ones are dropped.
	std::vector<uint8_t> Many;
	PutU32(Many, 0x12340000);
	PutU32(Many, Shapes::MaxRings + 2);
	PutShape(Many, Shapes::Ring, 0, {std::numeric_limits<float>::quiet_NaN(), 0, 0, 1, 1, 1});
	for (uint32_t Index = 0; Index <= Shapes::MaxRings; ++Index)
	{
		PutShape(Many, Shapes::Ring, Index, {0, 0, 0, 1, 1, 1});
	}
	assert(DecodeDraw3D(Many, Draw) && Draw.Shapes.size() == Shapes::MaxRings && Draw.Shapes.front().Argb == 0);

	const float Matrix[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
	std::vector<uint8_t> Out;
	AppendCamera(Out, 0xA9B40031, Matrix, 1920.0f, 1080.0f);
	assert(Out.size() == 5 + 76 && Out[4] == Camera);
	assert(U32At(Out, 5) == 0xA9B40031 && F32At(Out, 9) == 1.0f && F32At(Out, 9 + 15 * 4) == 16.0f);
	assert(F32At(Out, 73) == 1920.0f && F32At(Out, 77) == 1080.0f);
}
}

int main()
{
	using namespace AcCore::RynthLink;
	TestPoseLayout();
	TestServerTimeAndSelection();
	TestGameActionSplit();
	TestCommandPrefixes();
	TestReaderSplitsAndJoins();
	TestReaderRejectsBadLengths();
	TestShortBodies();
	TestActionDecoding();
	TestSendActionAndResult();
	TestUiTextures();
	TestUiFrames();
	TestUiViewAndInput();
	TestDraw3D();
	return 0;
}
