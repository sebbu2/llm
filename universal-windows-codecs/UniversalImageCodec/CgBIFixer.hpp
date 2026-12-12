#pragma once
#include <vector>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <zlib.h>

class CgBIFixer {
private:
    static uint32_t ReadBE32(const uint8_t* p) {
        return (static_cast<uint32_t>(p[0]) << 24) |
               (static_cast<uint32_t>(p[1]) << 16) |
               (static_cast<uint32_t>(p[2]) << 8)  |
               static_cast<uint32_t>(p[3]);
    }

    static void WriteBE32(std::vector<uint8_t>& out, uint32_t val) {
        out.push_back(static_cast<uint8_t>((val >> 24) & 0xFF));
        out.push_back(static_cast<uint8_t>((val >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((val >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(val & 0xFF));
    }

    static void AppendChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, size_t len) {
        WriteBE32(out, static_cast<uint32_t>(len));
        size_t crcStart = out.size();
        out.insert(out.end(), reinterpret_cast<const uint8_t*>(type), reinterpret_cast<const uint8_t*>(type) + 4);
        if (len > 0 && data != nullptr) {
            out.insert(out.end(), data, data + len);
        }
        uint32_t crc = static_cast<uint32_t>(crc32(0L, Z_NULL, 0));
        crc = static_cast<uint32_t>(crc32(crc, out.data() + crcStart, static_cast<uInt>(4 + len)));
        WriteBE32(out, crc);
    }

    static uint8_t PaethPredictor(int a, int b, int c) {
        int p = a + b - c;
        int pa = std::abs(p - a);
        int pb = std::abs(p - b);
        int pc = std::abs(p - c);
        if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
        if (pb <= pc) return static_cast<uint8_t>(b);
        return static_cast<uint8_t>(c);
    }

public:
    static bool IsAppleCgBI(const std::vector<uint8_t>& data) {
        static const uint8_t pngSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        if (data.size() < 24) return false;
        if (std::memcmp(data.data(), pngSig, 8) != 0) return false;
        return std::memcmp(data.data() + 12, "CgBI", 4) == 0;
    }

    static std::vector<uint8_t> ConvertToStandardPNG(const std::vector<uint8_t>& cgbiData) {
        if (!IsAppleCgBI(cgbiData)) return cgbiData;

        uint32_t width = 0, height = 0;
        uint8_t bitDepth = 0, colorType = 0;
        std::vector<uint8_t> compressedIdat;
        std::vector<std::pair<std::string, std::vector<uint8_t>>> otherChunks;

        size_t pos = 8;
        while (pos + 12 <= cgbiData.size()) {
            uint32_t len = ReadBE32(cgbiData.data() + pos);
            char ctype[5] = { 0 };
            std::memcpy(ctype, cgbiData.data() + pos + 4, 4);
            if (pos + 12 + len > cgbiData.size()) break;

            const uint8_t* chunkData = cgbiData.data() + pos + 8;
            pos += 12 + len;

            std::string typeStr(ctype, 4);
            if (typeStr == "CgBI") {
                continue; // Strip Apple proprietary chunk
            } else if (typeStr == "IHDR" && len >= 13) {
                width = ReadBE32(chunkData);
                height = ReadBE32(chunkData + 4);
                bitDepth = chunkData[8];
                colorType = chunkData[9];
                otherChunks.emplace_back(typeStr, std::vector<uint8_t>(chunkData, chunkData + len));
            } else if (typeStr == "IDAT") {
                compressedIdat.insert(compressedIdat.end(), chunkData, chunkData + len);
            } else if (typeStr == "IEND") {
                break;
            } else {
                otherChunks.emplace_back(typeStr, std::vector<uint8_t>(chunkData, chunkData + len));
            }
        }

        if (width == 0 || height == 0 || compressedIdat.empty()) {
            throw std::runtime_error("Invalid CgBI PNG structure.");
        }

        // Inflate raw deflate stream (no zlib header: windowBits = -MAX_WBITS)
        int channels = (colorType == 6) ? 4 : (colorType == 2 ? 3 : 4);
        size_t bpp = (bitDepth / 8) * channels;
        if (bpp == 0) bpp = 4;
        size_t stride = width * bpp;
        size_t rawSize = height * (1 + stride);

        std::vector<uint8_t> rawScanlines(rawSize);
        z_stream infStrm{};
        infStrm.next_in = compressedIdat.data();
        infStrm.avail_in = static_cast<uInt>(compressedIdat.size());
        infStrm.next_out = rawScanlines.data();
        infStrm.avail_out = static_cast<uInt>(rawScanlines.size());

        if (inflateInit2(&infStrm, -MAX_WBITS) != Z_OK) {
            throw std::runtime_error("inflateInit2 failed on CgBI IDAT.");
        }
        int infRet = inflate(&infStrm, Z_FINISH);
        inflateEnd(&infStrm);
        if (infRet != Z_STREAM_END && infRet != Z_OK) {
            throw std::runtime_error("inflate failed on CgBI IDAT.");
        }

        // Reconstruct PNG scanline filters so we can swap BGRA -> RGBA and un-premultiply alpha
        std::vector<uint8_t> pixels(height * stride);
        for (uint32_t y = 0; y < height; ++y) {
            uint8_t filterType = rawScanlines[y * (1 + stride)];
            const uint8_t* srcRow = &rawScanlines[y * (1 + stride) + 1];
            uint8_t* dstRow = &pixels[y * stride];
            const uint8_t* prevRow = (y > 0) ? &pixels[(y - 1) * stride] : nullptr;

            for (size_t x = 0; x < stride; ++x) {
                uint8_t a = (x >= bpp) ? dstRow[x - bpp] : 0;
                uint8_t b = prevRow ? prevRow[x] : 0;
                uint8_t c = (prevRow && x >= bpp) ? prevRow[x - bpp] : 0;
                uint8_t val = srcRow[x];

                switch (filterType) {
                    case 0: dstRow[x] = val; break;
                    case 1: dstRow[x] = static_cast<uint8_t>(val + a); break;
                    case 2: dstRow[x] = static_cast<uint8_t>(val + b); break;
                    case 3: dstRow[x] = static_cast<uint8_t>(val + ((a + b) >> 1)); break;
                    case 4: dstRow[x] = static_cast<uint8_t>(val + PaethPredictor(a, b, c)); break;
                    default: dstRow[x] = val; break;
                }
            }

            // Convert BGRA (premultiplied) -> RGBA (straight alpha)
            if (bitDepth == 8 && (colorType == 6 || colorType == 2)) {
                for (uint32_t px = 0; px < width; ++px) {
                    uint8_t* p = dstRow + px * bpp;
                    uint8_t blue = p[0];
                    uint8_t green = p[1];
                    uint8_t red = p[2];
                    if (colorType == 6) {
                        uint8_t alpha = p[3];
                        if (alpha > 0 && alpha < 255) {
                            red   = static_cast<uint8_t>(std::min(255, (red * 255 + (alpha / 2)) / alpha));
                            green = static_cast<uint8_t>(std::min(255, (green * 255 + (alpha / 2)) / alpha));
                            blue  = static_cast<uint8_t>(std::min(255, (blue * 255 + (alpha / 2)) / alpha));
                        }
                        p[0] = red;
                        p[1] = green;
                        p[2] = blue;
                        p[3] = alpha;
                    } else {
                        p[0] = red;
                        p[1] = green;
                        p[2] = blue;
                    }
                }
            }
        }

        // Re-encode with filter type 0 (None) and standard zlib header
        std::vector<uint8_t> cleanScanlines(height * (1 + stride));
        for (uint32_t y = 0; y < height; ++y) {
            cleanScanlines[y * (1 + stride)] = 0; // Filter None
            std::memcpy(&cleanScanlines[y * (1 + stride) + 1], &pixels[y * stride], stride);
        }

        uLongf bound = compressBound(static_cast<uLong>(cleanScanlines.size()));
        std::vector<uint8_t> standardZlib(bound);
        if (compress2(standardZlib.data(), &bound, cleanScanlines.data(), static_cast<uLong>(cleanScanlines.size()), Z_DEFAULT_COMPRESSION) != Z_OK) {
            throw std::runtime_error("Failed to compress normalized PNG data.");
        }
        standardZlib.resize(bound);

        // Assemble standard PNG
        std::vector<uint8_t> output;
        static const uint8_t pngSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        output.insert(output.end(), pngSig, pngSig + 8);

        for (const auto& ch : otherChunks) {
            AppendChunk(output, ch.first.c_str(), ch.second.data(), ch.second.size());
        }
        AppendChunk(output, "IDAT", standardZlib.data(), standardZlib.size());
        AppendChunk(output, "IEND", nullptr, 0);

        return output;
    }
};
