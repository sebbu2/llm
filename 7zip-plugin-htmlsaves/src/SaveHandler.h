#pragma once
#include "Common/Common.h"
#include "Archive/IArchive.h"

namespace NArchive {
namespace NSaves {
// bundle == false: ".save"   bundle == true: ".savesbundle"
IInArchive *CreateInArchive(bool bundle);
IOutArchive *CreateOutArchive(bool bundle);
}  // namespace NSaves
}  // namespace NArchive
