#pragma once
// Correct retail's cursor alignment for buffers above 2 GiB (issue #4059;
// re/offsets/pointer-alignment.md).
//
// The client pads its pack/unpack cursors to 4 bytes with a signed `ptr % 4`. It is large-
// address aware, so on 64-bit Windows a network buffer can sit at or above 0x80000000, where
// that remainder comes out negative and every alignment moves the cursor 4 bytes too far: an
// appraisal then reads text as a spell count and the client dies asking for gigabytes, and a
// pack writes 4 bytes past its buffer. The fix rewrites the mask at each of the 190 alignment
// sites from 0x80000003 to 0x00000003 -- one immediate byte each. The result is unchanged for
// every address below 2 GiB and correct above it.
//
// Applied from the bridge init thread and reverted on a real unload. All or nothing: if any
// site does not hold the expected instructions (a different client build), nothing is
// patched and the diagnostic log says which site refused.
void AcBridge_StartPointerAlignFix();
void AcBridge_StopPointerAlignFix();
