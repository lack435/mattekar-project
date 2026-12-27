#include "AcCore/AcRynthLink.h"

#include "AcCore/AcInventoryEvents.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace AcCore::RynthLink
{
	static void AppendRaw(std::vector<uint8_t>& Out, const void* Bytes, size_t Size)
	{
		const uint8_t* Begin = static_cast<const uint8_t*>(Bytes);
		Out.insert(Out.end(), Begin, Begin + Size);
	}

	static void AppendU32(std::vector<uint8_t>& Out, uint32_t Value)
	{
		for (int Shift = 0; Shift < 32; Shift += 8)
		{
			Out.push_back(static_cast<uint8_t>(Value >> Shift));
		}
	}

	static void AppendF32(std::vector<uint8_t>& Out, float Value)
	{
		uint32_t Bits = 0;
		std::memcpy(&Bits, &Value, sizeof(Bits));
		AppendU32(Out, Bits);
	}

	static uint32_t ReadU32(const uint8_t* Bytes)
	{
		return static_cast<uint32_t>(Bytes[0]) | (static_cast<uint32_t>(Bytes[1]) << 8) |
			(static_cast<uint32_t>(Bytes[2]) << 16) | (static_cast<uint32_t>(Bytes[3]) << 24);
	}

	static char LowerAscii(char Character)
	{
		return Character >= 'A' && Character <= 'Z' ? static_cast<char>(Character - 'A' + 'a') : Character;
	}

	void AppendFrame(std::vector<uint8_t>& Out, uint8_t Type, const uint8_t* Body, size_t Size)
	{
		AppendU32(Out, static_cast<uint32_t>(Size + 1));
		Out.push_back(Type);
		if (Size)
		{
			AppendRaw(Out, Body, Size);
		}
	}

	void AppendPose(std::vector<uint8_t>& Out, const FObjectPosition& Position, bool bOnGround)
	{
		std::vector<uint8_t> Body;
		Body.reserve(33);
		AppendU32(Body, Position.CellId);
		AppendF32(Body, Position.Origin.X);
		AppendF32(Body, Position.Origin.Y);
		AppendF32(Body, Position.Origin.Z);
		AppendF32(Body, Position.Rotation.W);
		AppendF32(Body, Position.Rotation.X);
		AppendF32(Body, Position.Rotation.Y);
		AppendF32(Body, Position.Rotation.Z);
		Body.push_back(bOnGround ? 1 : 0);
		AppendFrame(Out, Pose, Body.data(), Body.size());
	}

	void AppendServerTime(std::vector<uint8_t>& Out, double Seconds)
	{
		uint8_t Body[sizeof(double)] = {};
		std::memcpy(Body, &Seconds, sizeof(Body));
		AppendFrame(Out, ServerTime, Body, sizeof(Body));
	}

	void AppendSelection(std::vector<uint8_t>& Out, uint32_t ObjectId)
	{
		std::vector<uint8_t> Body;
		AppendU32(Body, ObjectId);
		AppendFrame(Out, Selection, Body.data(), Body.size());
	}

	void AppendOwnAction(std::vector<uint8_t>& Out, uint32_t ActionType, const uint8_t* Payload, size_t Size)
	{
		std::vector<uint8_t> Body;
		Body.reserve(4 + Size);
		AppendU32(Body, ActionType);
		if (Size)
		{
			AppendRaw(Body, Payload, Size);
		}
		AppendFrame(Out, OwnAction, Body.data(), Body.size());
	}

	bool SplitGameAction(const uint8_t* Message, size_t Size, uint32_t& OutActionType, const uint8_t*& OutPayload,
		size_t& OutPayloadSize)
	{
		if (!Message || Size < 12 || ReadU32(Message) != GameActionOpcode)
		{
			return false;
		}
		OutActionType = ReadU32(Message + 8);
		OutPayload = Message + 12;
		OutPayloadSize = Size - 12;
		return true;
	}

	bool DecodePrint(const std::vector<uint8_t>& Body, FPrintRequest& Out)
	{
		if (Body.size() < 4)
		{
			return false;
		}
		Out.ChatType = ReadU32(Body.data());
		Out.Text.assign(reinterpret_cast<const char*>(Body.data() + 4), Body.size() - 4);
		return true;
	}

	bool DecodeObjectId(const std::vector<uint8_t>& Body, uint32_t& OutObjectId)
	{
		if (Body.size() < 4)
		{
			return false;
		}
		OutObjectId = ReadU32(Body.data());
		return true;
	}

	static float ReadF32(const uint8_t* Bytes)
	{
		const uint32_t Bits = ReadU32(Bytes);
		float Value = 0.0f;
		std::memcpy(&Value, &Bits, sizeof(Value));
		return Value;
	}

	bool DecodeMove(uint8_t Type, const std::vector<uint8_t>& Body, FMoveRequest& Out)
	{
		Out = {};
		Out.Type = Type;
		const uint8_t* Bytes = Body.data();
		switch (Type)
		{
		case Key:
			if (Body.size() != 6)
			{
				return false;
			}
			Out.Motion = ReadU32(Bytes);
			Out.bOn = Bytes[4] != 0;
			Out.bRun = Bytes[5] != 0;
			return true;
		case Autorun:
			if (Body.size() != 1)
			{
				return false;
			}
			Out.bOn = Bytes[0] != 0;
			return true;
		case Stop:
			return Body.empty();
		case Face:
			if (Body.size() != 4)
			{
				return false;
			}
			Out.Degrees = ReadF32(Bytes);
			return std::isfinite(Out.Degrees);
		case Jump:
		{
			if (Body.size() != 16)
			{
				return false;
			}
			const float Extent = ReadF32(Bytes);
			Out.Velocity = {ReadF32(Bytes + 4), ReadF32(Bytes + 8), ReadF32(Bytes + 12)};
			if (!std::isfinite(Extent) || !std::isfinite(Out.Velocity.X) || !std::isfinite(Out.Velocity.Y)
				|| !std::isfinite(Out.Velocity.Z))
			{
				return false;
			}
			Out.Extent = std::clamp(Extent, 0.0f, 1.0f);
			return true;
		}
		default:
			return false;
		}
	}

	static uint16_t ReadU16(const uint8_t* Bytes)
	{
		return static_cast<uint16_t>(Bytes[0] | (Bytes[1] << 8));
	}

	static uint64_t ReadU64(const uint8_t* Bytes)
	{
		return static_cast<uint64_t>(ReadU32(Bytes)) | (static_cast<uint64_t>(ReadU32(Bytes + 4)) << 32);
	}

	bool DecodeUiTexture(const std::vector<uint8_t>& Body, FUiTexture& Out)
	{
		Out = {};
		if (Body.size() < 9 || Body[8] > 1)
		{
			return false;
		}
		Out.Id = ReadU64(Body.data());
		Out.bSet = Body[8] == 1;
		if (!Out.bSet)
		{
			return Body.size() == 9;
		}
		if (Body.size() < 13)
		{
			return false;
		}
		Out.Width = ReadU16(Body.data() + 9);
		Out.Height = ReadU16(Body.data() + 11);
		const size_t Pixels = static_cast<size_t>(Out.Width) * Out.Height * 4;
		if (!Out.Width || !Out.Height || Body.size() != 13 + Pixels)
		{
			return false;
		}
		Out.Rgba.assign(Body.begin() + 13, Body.end());
		return true;
	}

	bool DecodeUiFrame(const std::vector<uint8_t>& Body, FUiFrame& Out)
	{
		Out = {};
		const size_t Size = Body.size();
		const uint8_t* Bytes = Body.data();
		if (Size < 9)
		{
			return false;
		}
		Out.Sequence = ReadU32(Bytes);
		Out.Flags = Bytes[4];
		const uint32_t ListCount = ReadU32(Bytes + 5);
		size_t Offset = 9;
		// Every list takes at least its 12-byte header, so a count past what the body holds is a bad frame.
		if (ListCount > Ui::MaxDrawLists || ListCount > (Size - Offset) / 12)
		{
			return false;
		}
		Out.Lists.resize(ListCount);
		for (FUiDrawList& List : Out.Lists)
		{
			if (Size - Offset < 12)
			{
				return false;
			}
			const uint64_t VertexCount = ReadU32(Bytes + Offset);
			const uint64_t IndexCount = ReadU32(Bytes + Offset + 4);
			const uint64_t CommandCount = ReadU32(Bytes + Offset + 8);
			Offset += 12;
			const uint64_t ListBytes = VertexCount * 20 + IndexCount * 2 + CommandCount * 36;
			if (ListBytes > Size - Offset)
			{
				return false;
			}
			List.Vertices.resize(static_cast<size_t>(VertexCount));
			for (FUiVertex& Vertex : List.Vertices)
			{
				Vertex.X = ReadF32(Bytes + Offset);
				Vertex.Y = ReadF32(Bytes + Offset + 4);
				Vertex.U = ReadF32(Bytes + Offset + 8);
				Vertex.V = ReadF32(Bytes + Offset + 12);
				Vertex.R = Bytes[Offset + 16];
				Vertex.G = Bytes[Offset + 17];
				Vertex.B = Bytes[Offset + 18];
				Vertex.A = Bytes[Offset + 19];
				Offset += 20;
			}
			List.Indices.resize(static_cast<size_t>(IndexCount));
			for (uint16_t& Index : List.Indices)
			{
				Index = ReadU16(Bytes + Offset);
				Offset += 2;
			}
			List.Commands.resize(static_cast<size_t>(CommandCount));
			for (FUiCommand& DrawCommand : List.Commands)
			{
				DrawCommand.ClipX0 = ReadF32(Bytes + Offset);
				DrawCommand.ClipY0 = ReadF32(Bytes + Offset + 4);
				DrawCommand.ClipX1 = ReadF32(Bytes + Offset + 8);
				DrawCommand.ClipY1 = ReadF32(Bytes + Offset + 12);
				DrawCommand.Texture = ReadU64(Bytes + Offset + 16);
				DrawCommand.VertexOffset = ReadU32(Bytes + Offset + 24);
				DrawCommand.IndexOffset = ReadU32(Bytes + Offset + 28);
				DrawCommand.ElementCount = ReadU32(Bytes + Offset + 32);
				Offset += 36;
				const uint64_t IndexEnd = static_cast<uint64_t>(DrawCommand.IndexOffset) + DrawCommand.ElementCount;
				if (IndexEnd > IndexCount)
				{
					return false;
				}
				for (uint64_t Index = DrawCommand.IndexOffset; Index < IndexEnd; ++Index)
				{
					if (static_cast<uint64_t>(DrawCommand.VertexOffset) + List.Indices[static_cast<size_t>(Index)] >= VertexCount)
					{
						return false;
					}
				}
			}
		}
		return Offset == Size;
	}

	void AppendUiView(std::vector<uint8_t>& Out, float Width, float Height, float Scale, bool bVisible)
	{
		std::vector<uint8_t> Body;
		AppendF32(Body, Width);
		AppendF32(Body, Height);
		AppendF32(Body, Scale);
		Body.push_back(bVisible ? 1 : 0);
		AppendFrame(Out, UiView, Body.data(), Body.size());
	}

	void AppendUiMousePosition(std::vector<uint8_t>& Events, float X, float Y)
	{
		Events.push_back(Ui::MousePosition);
		AppendF32(Events, X);
		AppendF32(Events, Y);
	}

	void AppendUiMouseButton(std::vector<uint8_t>& Events, uint8_t Button, bool bDown)
	{
		Events.push_back(Ui::MouseButton);
		Events.push_back(Button);
		Events.push_back(bDown ? 1 : 0);
	}

	void AppendUiWheel(std::vector<uint8_t>& Events, float DeltaX, float DeltaY)
	{
		Events.push_back(Ui::Wheel);
		AppendF32(Events, DeltaX);
		AppendF32(Events, DeltaY);
	}

	void AppendUiKey(std::vector<uint8_t>& Events, uint16_t VirtualKey, bool bDown)
	{
		Events.push_back(Ui::KeyEvent);
		Events.push_back(static_cast<uint8_t>(VirtualKey));
		Events.push_back(static_cast<uint8_t>(VirtualKey >> 8));
		Events.push_back(bDown ? 1 : 0);
	}

	void AppendUiCharacter(std::vector<uint8_t>& Events, uint32_t Codepoint)
	{
		Events.push_back(Ui::Character);
		AppendU32(Events, Codepoint);
	}

	void AppendUiFocusLost(std::vector<uint8_t>& Events)
	{
		Events.push_back(Ui::FocusLost);
	}
	void ScaleUiFrame(FUiFrame& Frame, float Factor)
	{
		for (FUiDrawList& List : Frame.Lists)
		{
			for (FUiVertex& Vertex : List.Vertices)
			{
				Vertex.X *= Factor;
				Vertex.Y *= Factor;
			}
			for (FUiCommand& DrawCommand : List.Commands)
			{
				DrawCommand.ClipX0 *= Factor;
				DrawCommand.ClipY0 *= Factor;
				DrawCommand.ClipX1 *= Factor;
				DrawCommand.ClipY1 *= Factor;
			}
		}
	}

	void ScaleUiPointer(std::vector<uint8_t>& Events, float Factor)
	{
		size_t Offset = 0;
		while (Offset < Events.size())
		{
			const uint8_t Kind = Events[Offset++];
			size_t Size = 0;
			switch (Kind)
			{
			case Ui::MousePosition:
			case Ui::Wheel:
				Size = 8;
				break;
			case Ui::MouseButton:
				Size = 2;
				break;
			case Ui::KeyEvent:
				Size = 3;
				break;
			case Ui::Character:
				Size = 4;
				break;
			case Ui::FocusLost:
				break;
			default:
				return;
			}
			if (Events.size() - Offset < Size)
			{
				return;
			}
			if (Kind == Ui::MousePosition)
			{
				std::vector<uint8_t> Position;
				AppendF32(Position, ReadF32(Events.data() + Offset) * Factor);
				AppendF32(Position, ReadF32(Events.data() + Offset + 4) * Factor);
				std::copy(Position.begin(), Position.end(), Events.begin() + static_cast<std::ptrdiff_t>(Offset));
			}
			Offset += Size;
		}
	}


	// Reads an action payload front to back; any read past the end fails the whole decode.
	class FPayloadReader final
	{
	public:
		FPayloadReader(const uint8_t* InBytes, size_t InSize)
			: Bytes(InBytes)
			, Size(InSize)
		{
		}

		bool U32(uint32_t& Out)
		{
			if (Size - Offset < 4)
			{
				return false;
			}
			Out = ReadU32(Bytes + Offset);
			Offset += 4;
			return true;
		}

		bool I32(int32_t& Out)
		{
			uint32_t Bits = 0;
			if (!U32(Bits))
			{
				return false;
			}
			std::memcpy(&Out, &Bits, sizeof(Out));
			return true;
		}

		bool F32(float& Out)
		{
			uint32_t Bits = 0;
			if (!U32(Bits))
			{
				return false;
			}
			std::memcpy(&Out, &Bits, sizeof(Out));
			return true;
		}

		// The game's string: u16 length, the bytes, then padding until the length field and text fill a
		// multiple of 4 bytes. An empty one is refused: no action Rynth sends has an empty text.
		bool String(std::string& Out)
		{
			if (Size - Offset < 2)
			{
				return false;
			}
			const size_t Length = static_cast<size_t>(Bytes[Offset]) | (static_cast<size_t>(Bytes[Offset + 1]) << 8);
			const size_t Padded = (2 + Length + 3) & ~static_cast<size_t>(3);
			if (!Length || Size - Offset < Padded)
			{
				return false;
			}
			Out.assign(reinterpret_cast<const char*>(Bytes + Offset + 2), Length);
			Offset += Padded;
			return Out.find('\0') == std::string::npos;
		}

		bool IsDone() const { return Offset == Size; }

	private:
		const uint8_t* Bytes = nullptr;
		size_t Size = 0;
		size_t Offset = 0;
	};

	static bool IsFraction(float Value)
	{
		return Value >= 0.0f && Value <= 1.0f; // False for NaN too.
	}

	// A vendor order's lines: each an amount (the low 24 bits of the game's word, so never negative there) and an item.
	static bool DecodeVendorLines(FPayloadReader& Reader, FAction& Out)
	{
		uint32_t Count = 0;
		if (!Reader.U32(Out.Object) || !Reader.U32(Count) || !Out.Object || !Count || Count > MaxVendorLines)
		{
			return false;
		}
		constexpr uint32_t MaxAmount = MaxVendorOrderAmount;
		Out.Items.resize(Count);
		Out.Amounts.resize(Count);
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			if (!Reader.U32(Out.Amounts[Index]) || !Reader.U32(Out.Items[Index]) || !Out.Items[Index] ||
				!Out.Amounts[Index] || Out.Amounts[Index] > MaxAmount)
			{
				return false;
			}
		}
		return true;
	}

	// One side of the game's Trade object: each item with a word that is always 0.
	static bool DecodeTradeSide(FPayloadReader& Reader, std::vector<uint32_t>& Out)
	{
		uint32_t Count = 0;
		if (!Reader.U32(Count) || Count > MaxRynthTradeItems)
		{
			return false;
		}
		Out.resize(Count);
		for (uint32_t& Item : Out)
		{
			uint32_t Properties = 0;
			if (!Reader.U32(Item) || !Reader.U32(Properties) || !Item || Properties)
			{
				return false;
			}
		}
		return true;
	}

	static bool DecodeActionFields(uint32_t Type, FPayloadReader& Reader, FAction& Out)
	{
		switch (Type)
		{
		case ActionType::MeleeAttack:
		case ActionType::MissileAttack:
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Reader.F32(Out.Power) && Out.Object &&
				Out.Second >= 1 && Out.Second <= 3 && IsFraction(Out.Power);
		case ActionType::Talk:
		case ActionType::Emote:
		case ActionType::SoulEmote:
			return Reader.String(Out.Text);
		case ActionType::Tell:
			return Reader.String(Out.Text) && Reader.String(Out.Name);
		case ActionType::PutItemInContainer:
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Reader.I32(Out.Placement) && Out.Object &&
				Out.Second && Out.Placement >= 0;
		case ActionType::GetAndWield:
		case ActionType::UseWithTarget:
		case ActionType::CastTargeted:
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Out.Object && Out.Second;
		case ActionType::RaiseVital:
		case ActionType::RaiseAttribute:
		case ActionType::RaiseSkill:
			// The game's XP amounts are signed. A raise of nothing shows no advance to wait for.
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Out.Object && Out.Second &&
				Out.Second <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max());
		case ActionType::TrainSkill:
			// Zero credits is a free train.
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Out.Object;
		case ActionType::Use:
		case ActionType::Drop:
		case ActionType::Identify:
		case ActionType::StopViewingContents:
		case ActionType::TradeOpen:
			return Reader.U32(Out.Object) && Out.Object;
		case ActionType::QueryHealth:
			// Zero stops the query.
			return Reader.U32(Out.Object);
		case ActionType::CastUntargeted:
			return Reader.U32(Out.Second) && Out.Second;
		case ActionType::ChangeCombatMode:
			return Reader.U32(Out.Second) && (Out.Second == 1 || Out.Second == 2 || Out.Second == 4 || Out.Second == 8);
		case ActionType::MergeStacks:
		case ActionType::Give:
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Reader.I32(Out.Amount) && Out.Object &&
				Out.Second && Out.Amount > 0;
		case ActionType::SplitToContainer:
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Reader.I32(Out.Placement) &&
				Reader.I32(Out.Amount) && Out.Object && Out.Second && Out.Placement >= 0 && Out.Amount > 0;
		case ActionType::CancelAttack:
		case ActionType::RecallLifestone:
		case ActionType::RecallHouse:
		case ActionType::RecallMansion:
		case ActionType::RecallMarketplace:
		case ActionType::RecallAllegianceHometown:
		case ActionType::TradeClose:
		case ActionType::TradeDecline:
		case ActionType::TradeReset:
			return true;
		case ActionType::VendorBuy:
			return DecodeVendorLines(Reader, Out) && Reader.U32(Out.Second);
		case ActionType::VendorSell:
			return DecodeVendorLines(Reader, Out);
		case ActionType::TradeAdd:
		{
			// The slot is only a request: the server fills them in order.
			uint32_t Slot = 0;
			return Reader.U32(Out.Object) && Reader.U32(Slot) && Out.Object;
		}
		case ActionType::TradeAccept:
		{
			// The game's Trade object. The session sends its own: which trade, who and what is offered are kept, to compare.
			uint32_t Word = 0;
			uint32_t Stamp[2]{};
			if (!Reader.U32(Out.Object) || !Out.Object || !Reader.U32(Stamp[0]) || !Reader.U32(Stamp[1]))
			{
				return false;
			}
			std::memcpy(&Out.Stamp, Stamp, sizeof(Out.Stamp));
			constexpr uint32_t RegisteredStage = 2; // The game's stage for a trade with a partner.
			if (!Reader.U32(Word) || Word != RegisteredStage)
			{
				return false;
			}
			for (int32_t Index = 0; Index < 3; ++Index) // Flags: whether the player began it, and both acceptances.
			{
				if (!Reader.U32(Word) || Word > 1)
				{
					return false;
				}
			}
			return DecodeTradeSide(Reader, Out.Items) && DecodeTradeSide(Reader, Out.PartnerItems);
		}
		case ActionType::AnswerConfirmation:
			return Reader.U32(Out.Object) && Reader.U32(Out.Second) && Reader.U32(Out.Third) && Out.Third <= 1;
		case ActionType::Salvage:
		{
			uint32_t Count = 0;
			if (!Reader.U32(Out.Object) || !Reader.U32(Count) || !Out.Object || !Count || Count > MaxSalvageItems)
			{
				return false;
			}
			Out.Items.resize(Count);
			for (uint32_t& Item : Out.Items)
			{
				if (!Reader.U32(Item) || !Item)
				{
					return false;
				}
			}
			return true;
		}
		default:
			return false;
		}
	}

	bool DecodeAction(uint32_t Type, const uint8_t* Payload, size_t Size, FAction& Out)
	{
		Out = {};
		Out.Type = Type;
		FPayloadReader Reader(Payload, Size);
		return DecodeActionFields(Type, Reader, Out) && Reader.IsDone();
	}

	bool SplitSendAction(const std::vector<uint8_t>& Body, bool bTracked, uint32_t& OutId, uint32_t& OutActionType,
		const uint8_t*& OutPayload, size_t& OutPayloadSize)
	{
		const size_t Header = bTracked ? 8 : 4;
		if (Body.size() < Header)
		{
			return false;
		}
		OutId = bTracked ? ReadU32(Body.data()) : 0;
		OutActionType = ReadU32(Body.data() + Header - 4);
		OutPayload = Body.data() + Header;
		OutPayloadSize = Body.size() - Header;
		return true;
	}

	void AppendActionResult(std::vector<uint8_t>& Out, uint32_t Id, EActionStatus Status, uint32_t Code)
	{
		std::vector<uint8_t> Body;
		AppendU32(Body, Id);
		Body.push_back(static_cast<uint8_t>(Status));
		AppendU32(Body, Code);
		AppendFrame(Out, ActionResult, Body.data(), Body.size());
	}

	bool DecodeDraw3D(const std::vector<uint8_t>& Body, FDraw3D& Out)
	{
		Out = {};
		if (Body.size() < 8)
		{
			return false;
		}
		const uint8_t* Bytes = Body.data();
		Out.Landblock = ReadU32(Bytes);
		const uint32_t Count = ReadU32(Bytes + 4);
		uint32_t Lines = 0;
		uint32_t Rings = 0;
		uint32_t Triangles = 0;
		size_t Offset = 8;
		for (uint32_t Index = 0; Index < Count && Body.size() - Offset >= 5; ++Index)
		{
			const uint8_t Kind = Bytes[Offset];
			const size_t ValueCount = Kind == Shapes::Line ? 7 : Kind == Shapes::Ring ? 6 : Kind == Shapes::Triangle ? 9 : 0;
			if (!ValueCount || Body.size() - Offset - 5 < ValueCount * 4)
			{
				// A kind this client does not know has a size it cannot know: nothing after it can be read.
				break;
			}
			FShape3D Shape;
			Shape.Kind = Kind;
			Shape.Argb = ReadU32(Bytes + Offset + 1);
			bool bFinite = true;
			for (size_t Value = 0; Value < ValueCount; ++Value)
			{
				Shape.Values[Value] = ReadF32(Bytes + Offset + 5 + Value * 4);
				bFinite &= std::isfinite(Shape.Values[Value]);
			}
			Offset += 5 + ValueCount * 4;
			uint32_t& Taken = Kind == Shapes::Line ? Lines : Kind == Shapes::Ring ? Rings : Triangles;
			const uint32_t Limit = Kind == Shapes::Line ? Shapes::MaxLines : Kind == Shapes::Ring ? Shapes::MaxRings : Shapes::MaxTriangles;
			if (bFinite && Taken < Limit)
			{
				++Taken;
				Out.Shapes.push_back(Shape);
			}
		}
		return true;
	}

	void AppendCamera(std::vector<uint8_t>& Out, uint32_t Landblock, const float (&ViewProjection)[16], float Width, float Height)
	{
		std::vector<uint8_t> Body;
		Body.reserve(76);
		AppendU32(Body, Landblock);
		for (const float Value : ViewProjection)
		{
			AppendF32(Body, Value);
		}
		AppendF32(Body, Width);
		AppendF32(Body, Height);
		AppendFrame(Out, Camera, Body.data(), Body.size());
	}

	static void AppendF64(std::vector<uint8_t>& Out, double Value)
	{
		const double Normalized = Value == 0.0 ? 0.0 : Value;
		uint8_t Bytes[sizeof(double)] = {};
		std::memcpy(Bytes, &Normalized, sizeof(Bytes));
		AppendRaw(Out, Bytes, sizeof(Bytes));
	}

	void AppendCoordinateClick(std::vector<uint8_t>& Out, double NorthSouth, double EastWest)
	{
		std::vector<uint8_t> Body;
		Body.reserve(sizeof(double) * 2);
		AppendF64(Body, NorthSouth);
		AppendF64(Body, EastWest);
		AppendFrame(Out, CoordinateClick, Body.data(), Body.size());
	}

	bool MatchesCommandPrefix(std::string_view Line, const std::vector<std::string>& Prefixes)
	{
		for (const std::string& Prefix : Prefixes)
		{
			if (Prefix.empty() || Line.size() < Prefix.size())
			{
				continue;
			}
			bool bSame = true;
			for (size_t Index = 0; Index < Prefix.size() && bSame; ++Index)
			{
				bSame = LowerAscii(Line[Index]) == LowerAscii(Prefix[Index]);
			}
			if (bSame && (Line.size() == Prefix.size() || Line[Prefix.size()] == ' '))
			{
				return true;
			}
		}
		return false;
	}

	void FFrameReader::Append(const uint8_t* Bytes, size_t Size)
	{
		if (Consumed > 0 && Consumed == Buffer.size())
		{
			Buffer.clear();
			Consumed = 0;
		}
		AppendRaw(Buffer, Bytes, Size);
	}

	FFrameReader::EStatus FFrameReader::Next(FFrame& Out)
	{
		const size_t Available = Buffer.size() - Consumed;
		if (Available < 4)
		{
			return EStatus::NeedMore;
		}
		const uint32_t Length = ReadU32(Buffer.data() + Consumed);
		if (Length == 0 || Length > MaxFrameLength)
		{
			return EStatus::Malformed;
		}
		if (Available - 4 < Length)
		{
			return EStatus::NeedMore;
		}
		const uint8_t* Frame = Buffer.data() + Consumed + 4;
		Out.Type = Frame[0];
		Out.Body.assign(Frame + 1, Frame + Length);
		Consumed += 4 + static_cast<size_t>(Length);
		// Keep the buffer from growing without bound while frames stream through.
		if (Consumed >= 64 * 1024 && Consumed * 2 >= Buffer.size())
		{
			Buffer.erase(Buffer.begin(), Buffer.begin() + static_cast<std::ptrdiff_t>(Consumed));
			Consumed = 0;
		}
		return EStatus::Frame;
	}

	void FFrameReader::Reset()
	{
		Buffer.clear();
		Consumed = 0;
	}
}
