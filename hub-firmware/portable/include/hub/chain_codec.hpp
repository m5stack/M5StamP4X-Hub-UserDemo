#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace hub {

struct ChainFrame {
    uint8_t index = 0;
    uint8_t cmd   = 0;
    std::vector<uint8_t> data;
};

enum class ChainDecodeStatus { NeedMore, Ok, Resync };

struct ChainDecodeResult {
    ChainDecodeStatus status = ChainDecodeStatus::NeedMore;
    size_t consumed          = 0;
    ChainFrame frame;
};

constexpr uint8_t kChainCmdSetRgb        = 0x20;
constexpr uint8_t kChainCmdGetRgb        = 0x21;
constexpr uint8_t kChainCmdSetBrightness = 0x22;
constexpr uint8_t kChainCmdGetBrightness = 0x23;
constexpr uint8_t kChainCmdGetUid        = 0xF8;
constexpr uint8_t kChainCmdGetBoot       = 0xF9;
constexpr uint8_t kChainCmdGetVersion    = 0xFA;
constexpr uint8_t kChainCmdGetType       = 0xFB;
constexpr uint8_t kChainCmdEnumPlease    = 0xFC;
constexpr uint8_t kChainCmdHeartbeat     = 0xFD;
constexpr uint8_t kChainCmdEnum          = 0xFE;

uint8_t chainCrc(uint8_t index, uint8_t cmd, const uint8_t* data, size_t size);
std::vector<uint8_t> encodeChain(const ChainFrame& frame);
ChainDecodeResult decodeChain(const uint8_t* data, size_t size);
const char* chainTypeName(uint16_t type);

}  // namespace hub
