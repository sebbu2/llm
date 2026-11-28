#pragma once

#include "Archive/IArchive.h"

// Handler ID byte (class ID = {23170F69-40C1-278A-1000-000110F70000}).
// Change it if it collides with another plugin.
static const unsigned char kPckHandlerId = 0xF7;

extern const GUID kPckClsid;
extern const unsigned char kPckSignature[4];

IInArchive *CreatePckHandler();
