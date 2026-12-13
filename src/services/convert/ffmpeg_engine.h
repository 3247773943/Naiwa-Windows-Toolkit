#pragma once

#include "services/convert/conversion_types.h"

#include <QString>
#include <functional>

namespace convert {

class FfmpegEngine {
public:
    using ProgressFn = std::function<void(int)>;

    static QString executablePath();
    static bool available();
    static QString version();

    static ConversionResult extractFrames(const ConversionJob& job, ProgressFn progress = {});
    static ConversionResult extractAudio(const ConversionJob& job, ProgressFn progress = {});
    static ConversionResult toGif(const ConversionJob& job, ProgressFn progress = {});
    static ConversionResult transcode(const ConversionJob& job, ProgressFn progress = {});
};

} // namespace convert
