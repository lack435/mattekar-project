#pragma once

#include "Containers/ArrayView.h"

// #4807: keeps the opening of each of the music bank's mapped recordings in RAM (the rest streams,
// AcMusicStream.h), so the audio render thread never waits on
// the disk for a note. A mapped page is clean and file-backed: under memory pressure Windows drops it
// first, and on a slow or busy drive the fault that brings it back can outlast a mixer callback.
//
// Reads the ranges in with large I/Os, raises the process's working-set quota by their size and
// locks them. The quota call must never trim the process (#10168). Returns the bytes it added to the quota, for UnpinAcMusicBankPages. Where the platform
// cannot lock (or Windows refuses the quota), it only touches the pages so they are resident at load,
// and returns 0.
int64 PinAcMusicBankPages(TConstArrayView<TConstArrayView<uint8>> Openings);

// Gives back what PinAcMusicBankPages added, once its files are unmapped (unmapping drops the locks).
void UnpinAcMusicBankPages(int64 PinnedBytes);
