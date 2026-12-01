#pragma once

#include <cstddef>

namespace hub {

struct WebAsset {
    const char* path;
    const unsigned char* data;
    unsigned size;
    const char* type;
    bool gzip;
};

const WebAsset* findWebAsset(const char* path);

}  // namespace hub
