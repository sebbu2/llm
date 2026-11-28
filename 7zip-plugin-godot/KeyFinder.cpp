#include "KeyFinder.h"

#include <algorithm>
#include <cstring>

namespace KeyFinder {

using PckCrypto::Aes256;
using PckCrypto::Byte;

namespace {

const char kAnchor[] = "Can't open encrypted pack directory.";
const size_t kAnchorLen = sizeof(kAnchor) - 1; // exclude the trailing NUL of the C string
const size_t kMovWindow = 512;    // bytes scanned after a matching LEA for the MOV
const size_t kMaxCandidates = 256; // hard cap so a pathological file can't run forever

inline uint16_t Le16(const Byte *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t Le32(const Byte *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline uint64_t Le64(const Byte *p) { return (uint64_t)Le32(p) | ((uint64_t)Le32(p + 4) << 32); }
inline int32_t LeS32(const Byte *p) { return (int32_t)Le32(p); }

// ---------------------------------------------------------------------------
// Minimal PE32+ reader: just enough to map RVA <-> file offset and to tell
// executable/writable-data sections apart. No external dependency.
// ---------------------------------------------------------------------------

struct Section
{
    uint32_t va, vsize, rawOff, rawSize, characteristics;
    bool ContainsVa(uint64_t imageBase, uint64_t va64) const
    {
        const uint64_t base = imageBase + va;
        return va64 >= base && va64 < base + std::max<uint32_t>(vsize, rawSize);
    }
};

struct PeImage
{
    bool valid = false;
    uint64_t imageBase = 0;
    std::vector<Section> sections;

    bool Parse(const std::vector<Byte> &f)
    {
        if (f.size() < 0x40 || f[0] != 'M' || f[1] != 'Z')
            return false;
        const uint32_t peOff = Le32(&f[0x3C]);
        if ((uint64_t)peOff + 24 > f.size())
            return false;
        if (f[peOff] != 'P' || f[peOff + 1] != 'E' || f[peOff + 2] != 0 || f[peOff + 3] != 0)
            return false;

        const Byte *fh = &f[peOff + 4]; // IMAGE_FILE_HEADER
        const uint16_t numSections = Le16(fh + 2);
        const uint16_t sizeOptHdr = Le16(fh + 16);
        const size_t optOff = peOff + 4 + 20;
        if (optOff + sizeOptHdr > f.size() || sizeOptHdr < 24 + 8)
            return false;

        const uint16_t magic = Le16(&f[optOff]);
        if (magic != 0x20B) // PE32+ (x64) only; 32-bit export templates aren't covered here
            return false;
        imageBase = Le64(&f[optOff + 24]);

        const size_t secOff0 = optOff + sizeOptHdr;
        if (secOff0 + (size_t)numSections * 40 > f.size())
            return false;

        sections.reserve(numSections);
        for (uint32_t i = 0; i < numSections; i++)
        {
            const Byte *s = &f[secOff0 + i * 40];
            Section sec;
            sec.vsize = Le32(s + 8);
            sec.va = Le32(s + 12);
            sec.rawSize = Le32(s + 16);
            sec.rawOff = Le32(s + 20);
            sec.characteristics = Le32(s + 36);
            // A section whose raw data would run off the end of the file is ignored
            // rather than trusted, since the file may be truncated or hostile.
            if ((uint64_t)sec.rawOff + sec.rawSize <= f.size())
                sections.push_back(sec);
        }
        valid = !sections.empty();
        return valid;
    }

    // Offset of a byte range already known to lie in `f`, given its virtual address.
    bool VaToOffset(uint64_t va, uint32_t len, uint64_t fileSize, uint64_t &outOffset) const
    {
        if (va < imageBase)
            return false;
        const uint64_t rva64 = va - imageBase;
        if (rva64 > 0xFFFFFFFFu)
            return false;
        const uint32_t rva = (uint32_t)rva64;
        for (const Section &s : sections)
        {
            if (rva >= s.va && rva - s.va < s.rawSize)
            {
                const uint64_t within = rva - s.va;
                if (within + len > s.rawSize)
                    continue;
                const uint64_t off = (uint64_t)s.rawOff + within;
                if (off + len > fileSize)
                    continue;
                outOffset = off;
                return true;
            }
        }
        return false;
    }

    uint64_t OffsetToVa(uint64_t fileOffset) const
    {
        for (const Section &s : sections)
            if (fileOffset >= s.rawOff && fileOffset - s.rawOff < s.rawSize)
                return imageBase + s.va + (fileOffset - s.rawOff);
        return 0;
    }

    static const uint32_t kCode = 0x20;         // IMAGE_SCN_CNT_CODE
    static const uint32_t kExecute = 0x20000000; // IMAGE_SCN_MEM_EXECUTE
    static const uint32_t kWrite = 0x80000000;   // IMAGE_SCN_MEM_WRITE
};

// Every byte offset in `hay` where `needle` occurs, up to `maxHits`.
std::vector<size_t> FindAll(const std::vector<Byte> &hay, const char *needle, size_t needleLen, size_t maxHits)
{
    std::vector<size_t> hits;
    if (needleLen == 0 || hay.size() < needleLen)
        return hits;
    const Byte first = (Byte)needle[0];
    for (size_t i = 0; i + needleLen <= hay.size() && hits.size() < maxHits; i++)
    {
        if (hay[i] == first && std::memcmp(&hay[i], needle, needleLen) == 0)
            hits.push_back(i);
    }
    return hits;
}

// `lea reg64, [rip+disp32]`: REX.W (0x48/0x4C) + 0x8D + modrm(mod=00, rm=101).
// `mov reg64, [rip+disp32]`: REX.W (0x48/0x4C) + 0x8B + modrm(mod=00, rm=101).
// Only the REX.W and REX.R bits can vary for our purposes (reg field picks the register,
// which we don't need to know); 7 bytes total: REX, opcode, modrm, disp32.
bool IsRipInstr(const Byte *p, size_t avail, Byte opcode)
{
    if (avail < 7)
        return false;
    const Byte rex = p[0];
    if ((rex & 0xFE) != 0x48) // must be 0100_1W0_0 with W=1, i.e. 0x48 or 0x4C (REX.WR)
        return false;
    if (p[1] != opcode)
        return false;
    return (p[2] & 0xC7) == 0x05; // mod==00, rm==101 (RIP-relative), any reg
}

// Tries every 32-byte key starting inside [begin, end) of `f`, cheapest filter first.
bool ScanRange(const std::vector<Byte> &f, size_t begin, size_t end,
                const std::function<bool(const Byte key[32])> &verify, Byte outKey[32],
                uint64_t &budget)
{
    if (end > f.size())
        end = f.size();
    if (begin + 32 > end)
        return false;
    for (size_t i = begin; i + 32 <= end; i++)
    {
        if (budget == 0)
            return false;
        budget--;
        if (verify(&f[i]))
        {
            std::memcpy(outKey, &f[i], 32);
            return true;
        }
    }
    return false;
}

} // namespace

bool FindEncryptionKey(const std::vector<Byte> &f,
                       const std::function<bool(const Byte key[32])> &verify,
                       Byte outKey[32], const Options &options)
{
    // --- Strategy 1: PE heuristic -------------------------------------------------
    PeImage pe;
    if (pe.Parse(f))
    {
        const std::vector<size_t> anchors = FindAll(f, kAnchor, kAnchorLen, 16);
        size_t tried = 0;

        for (const Section &codeSec : pe.sections)
        {
            if (!(codeSec.characteristics & (PeImage::kCode | PeImage::kExecute)))
                continue;
            if ((uint64_t)codeSec.rawOff + codeSec.rawSize > f.size())
                continue;

            for (size_t anchorOff : anchors)
            {
                const uint64_t anchorVa = pe.OffsetToVa(anchorOff);
                if (anchorVa == 0)
                    continue;

                const size_t codeEnd = codeSec.rawOff + codeSec.rawSize;
                for (size_t p = codeSec.rawOff; p + 7 <= codeEnd; p++)
                {
                    if (!IsRipInstr(&f[p], codeEnd - p, 0x8D)) // lea
                        continue;
                    const uint64_t instrVa = pe.OffsetToVa(p);
                    if (instrVa == 0)
                        continue;
                    const int32_t disp = LeS32(&f[p + 3]);
                    const uint64_t target = instrVa + 7 + (int64_t)disp;
                    if (target != anchorVa)
                        continue;

                    // Found the LEA referencing our anchor string: look for the MOV
                    // that loads a pointer to the key within a short window after it.
                    const size_t winEnd = std::min(p + 7 + kMovWindow, codeEnd);
                    for (size_t q = p + 7; q + 7 <= winEnd; q++)
                    {
                        if (!IsRipInstr(&f[q], winEnd - q, 0x8B)) // mov
                            continue;
                        const uint64_t movVa = pe.OffsetToVa(q);
                        if (movVa == 0)
                            continue;
                        const int32_t movDisp = LeS32(&f[q + 3]);
                        const uint64_t ptrFieldVa = movVa + 7 + (int64_t)movDisp;

                        uint64_t ptrFieldOff;
                        if (!pe.VaToOffset(ptrFieldVa, 8, f.size(), ptrFieldOff))
                            continue;
                        const uint64_t blobVa = Le64(&f[ptrFieldOff]);

                        uint64_t blobOff;
                        if (!pe.VaToOffset(blobVa, 32, f.size(), blobOff))
                            continue;

                        if (++tried > kMaxCandidates)
                            return false;
                        if (verify(&f[blobOff]))
                        {
                            std::memcpy(outKey, &f[blobOff], 32);
                            return true;
                        }
                    }
                }
            }
        }
    }

    // --- Strategy 2: brute force --------------------------------------------------
    uint64_t budget = options.bruteForceByteBudget;
    if (pe.valid)
    {
        // Static data lives in writable, non-code sections (.data, .rdata, .bss-like);
        // scanning just those instead of the whole image keeps this fast in practice.
        for (const Section &s : pe.sections)
        {
            if (s.characteristics & PeImage::kExecute)
                continue;
            if (ScanRange(f, s.rawOff, (uint64_t)s.rawOff + s.rawSize, verify, outKey, budget))
                return true;
            if (budget == 0)
                return false;
        }
        return false;
    }
    // Unrecognized format (ELF, Mach-O, .wasm, raw dump, ...): scan the whole file,
    // up to the byte budget.
    return ScanRange(f, 0, f.size(), verify, outKey, budget);
}

std::vector<std::wstring> CandidateCompanionNames(const std::wstring &pckName)
{
    std::wstring base = pckName;
    const size_t dot = base.find_last_of(L'.');
    if (dot != std::wstring::npos)
        base = base.substr(0, dot);

    std::vector<std::wstring> out;
    out.push_back(base + L".exe");            // Windows
    out.push_back(base);                       // Linux, no extension
    out.push_back(base + L".x86_64");          // Linux, common export suffix
    out.push_back(base + L".x86_32");
    out.push_back(base + L".bin");
    out.push_back(base + L".app/Contents/MacOS/" + base); // macOS bundle (if unpacked)
    return out;
}

} // namespace KeyFinder
