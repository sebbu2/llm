#pragma once

#include "Archive/IArchive.h"

// Handler ID byte (class ID = {23170F69-40C1-278A-1000-000110F70000}).
// Change it if it collides with another plugin.
static const unsigned char kPckHandlerId = 0xF7;

extern const GUID kPckClsid;
extern const unsigned char kPckSignature[4];

// Declared by the 7-Zip SDK's own headers (IArchive.h / Common/MyInitGuid.h convention);
// referenced here, not defined -- DllMain.cpp's inclusion of MyInitGuid.h before the SDK
// headers is what actually instantiates every IID_* constant, this one included.
extern const GUID IID_IArchiveOpenVolumeCallback;

IInArchive *CreatePckHandler();
