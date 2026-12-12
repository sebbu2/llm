#pragma once
#include <vector>
#include <cstdint>
#include <cstring>
#include <Magick++.h>

struct DecodedRasterFrame {
    unsigned int width = 0;
    unsigned int height = 0;
    unsigned int delayMs = 100;
    std::vector<uint8_t> bgraPixels;
};

class MagickBackend {
public:
    static void Initialize() {
        Magick::InitializeMagick(nullptr);
    }

    static std::vector<DecodedRasterFrame> DecodeAllFrames(const std::vector<uint8_t>& buffer) {
        Magick::Blob blob(buffer.data(), buffer.size());
        std::vector<Magick::Image> rawFrames;
        Magick::readImages(&rawFrames, blob);

        std::vector<DecodedRasterFrame> result;
        if (rawFrames.empty()) return result;

#if defined(USE_GRAPHICSMAGICK) && USE_GRAPHICSMAGICK == 1
        // GraphicsMagick++: coalesce multi-frame animations if >1 frame
        std::vector<Magick::Image> frames;
        if (rawFrames.size() > 1) {
            Magick::coalesceImages(&frames, rawFrames.begin(), rawFrames.end());
        } else {
            frames = std::move(rawFrames);
        }

        for (auto& img : frames) {
            unsigned int w = static_cast<unsigned int>(img.columns());
            unsigned int h = static_cast<unsigned int>(img.rows());
            if (w == 0 || h == 0) continue;

            DecodedRasterFrame out;
            out.width = w;
            out.height = h;
            out.delayMs = static_cast<unsigned int>(img.animationDelay() * 10);
            out.bgraPixels.resize(static_cast<size_t>(w) * h * 4);
            img.write(0, 0, w, h, "BGRA", Magick::CharPixel, out.bgraPixels.data());
            result.push_back(std::move(out));
        }
#else
        // ImageMagick++
        std::vector<Magick::Image> coalesced;
        Magick::coalesceImages(&coalesced, rawFrames.begin(), rawFrames.end());

        for (auto& img : coalesced) {
            unsigned int w = static_cast<unsigned int>(img.columns());
            unsigned int h = static_cast<unsigned int>(img.rows());
            if (w == 0 || h == 0) continue;

            DecodedRasterFrame out;
            out.width = w;
            out.height = h;
            out.delayMs = static_cast<unsigned int>(img.animationDelay() * 10);
            out.bgraPixels.resize(static_cast<size_t>(w) * h * 4);
            img.write(0, 0, w, h, "BGRA", Magick::CharPixel, out.bgraPixels.data());
            result.push_back(std::move(out));
        }
#endif
        return result;
    }

    static DecodedRasterFrame DecodeThumbnail(const std::vector<uint8_t>& buffer, unsigned int maxDim) {
        Magick::Blob blob(buffer.data(), buffer.size());
        Magick::Image img;
        img.read(blob);
        img.thumbnail(Magick::Geometry(maxDim, maxDim));

        DecodedRasterFrame out;
        out.width = static_cast<unsigned int>(img.columns());
        out.height = static_cast<unsigned int>(img.rows());
        out.bgraPixels.resize(static_cast<size_t>(out.width) * out.height * 4);
        img.write(0, 0, out.width, out.height, "BGRA", Magick::CharPixel, out.bgraPixels.data());
        return out;
    }
};
