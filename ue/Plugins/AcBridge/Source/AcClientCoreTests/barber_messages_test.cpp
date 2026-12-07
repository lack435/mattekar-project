#include "AcCore/AcBarberMessages.h"

#include <cassert>
#include <cstring>

int main()
{
	uint32_t Start[] = {0xF7B0u, 0x50000003u, 7u, 0x0075u,
		0x04000101u, 0x01000020u, 0x05000101u, 0x05000102u,
		0x05000103u, 0x05000104u, 0x05000105u, 0x05000106u, 0x05000107u, 0x05000108u,
		0x04000102u, 0x04000103u, 0x04000104u, 0x02000030u, 1u, 0u};
	const auto* Bytes = reinterpret_cast<const uint8_t*>(Start);
	AcCore::FStartBarberEvent Event;
	assert(AcCore::DecodeStartBarber(Bytes, sizeof(Start), Event));
	assert(Event.Envelope.ObjectId == Start[1] && Event.Envelope.Sequence == 7u);
	assert(Event.Appearance.BasePaletteId == 0x04000101u && Event.Appearance.HeadObjectId == 0x01000020u);
	assert(Event.Appearance.Hair.TextureId == 0x05000101u && Event.Appearance.Eyes.DefaultTextureId == 0x05000104u);
	assert(Event.Appearance.Nose.TextureId == 0x05000105u && Event.Appearance.Mouth.DefaultTextureId == 0x05000108u);
	assert(Event.Appearance.SkinPaletteId == 0x04000102u && Event.Appearance.EyesPaletteId == 0x04000104u);
	assert(Event.Appearance.SetupId == 0x02000030u && Event.Appearance.BoundOption == 1u);
	const auto Finish = AcCore::EncodeFinishBarber(23u, Event.Appearance);
	const uint32_t Header[] = {0xF7B1u, 23u, 0x0311u};
	assert(Finish.size() == 76u);
	assert(std::memcmp(Finish.data(), Header, sizeof(Header)) == 0);
	assert(std::memcmp(Finish.data() + sizeof(Header), Start + 4, sizeof(Start) - 16) == 0);
	assert(!AcCore::DecodeStartBarber(Bytes, sizeof(Start) - 1, Event));
	assert(Event.Envelope.ObjectId == 0u && Event.Appearance.BasePaletteId == 0u);
	Start[3] = 0x0311u;
	assert(!AcCore::DecodeStartBarber(Bytes, sizeof(Start), Event));
}
