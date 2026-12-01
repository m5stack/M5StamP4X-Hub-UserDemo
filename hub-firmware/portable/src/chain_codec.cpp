#include "hub/chain_codec.hpp"

namespace hub {
namespace {
constexpr uint8_t kHead0     = 0xAA;
constexpr uint8_t kHead1     = 0x55;
constexpr uint8_t kTail0     = 0x55;
constexpr uint8_t kTail1     = 0xAA;
constexpr size_t kMaxPayload = 240;
}  // namespace

uint8_t chainCrc(uint8_t index, uint8_t cmd, const uint8_t* data, size_t size)
{
    unsigned sum = static_cast<unsigned>(index) + cmd;
    for (size_t i = 0; i < size; ++i) sum += data[i];
    return static_cast<uint8_t>(sum & 0xFF);
}

std::vector<uint8_t> encodeChain(const ChainFrame& frame)
{
    const uint16_t length = static_cast<uint16_t>(frame.data.size() + 3);
    std::vector<uint8_t> bytes;
    bytes.reserve(length + 6);
    bytes.push_back(kHead0);
    bytes.push_back(kHead1);
    bytes.push_back(static_cast<uint8_t>(length & 0xFF));
    bytes.push_back(static_cast<uint8_t>((length >> 8) & 0xFF));
    bytes.push_back(frame.index);
    bytes.push_back(frame.cmd);
    bytes.insert(bytes.end(), frame.data.begin(), frame.data.end());
    bytes.push_back(chainCrc(frame.index, frame.cmd, frame.data.data(), frame.data.size()));
    bytes.push_back(kTail0);
    bytes.push_back(kTail1);
    return bytes;
}

ChainDecodeResult decodeChain(const uint8_t* data, size_t size)
{
    ChainDecodeResult result;
    if (data == nullptr || size == 0) return result;
    if (data[0] != kHead0 || (size > 1 && data[1] != kHead1)) {
        result.status   = ChainDecodeStatus::Resync;
        result.consumed = 1;
        return result;
    }
    if (size < 2) return result;
    if (size < 4) return result;
    const uint16_t length = static_cast<uint16_t>(data[2] | (data[3] << 8));
    if (length < 3 || length > kMaxPayload) {
        result.status   = ChainDecodeStatus::Resync;
        result.consumed = 2;
        return result;
    }
    const size_t total = static_cast<size_t>(length) + 6;
    if (size < total) return result;
    if (data[total - 2] != kTail0 || data[total - 1] != kTail1) {
        result.status   = ChainDecodeStatus::Resync;
        result.consumed = 2;
        return result;
    }
    ChainFrame frame;
    frame.index          = data[4];
    frame.cmd            = data[5];
    const size_t dataLen = static_cast<size_t>(length) - 3;
    frame.data.assign(data + 6, data + 6 + dataLen);
    const uint8_t crc = data[6 + dataLen];
    if (crc != chainCrc(frame.index, frame.cmd, frame.data.data(), frame.data.size())) {
        result.status   = ChainDecodeStatus::Resync;
        result.consumed = 2;
        return result;
    }
    result.status   = ChainDecodeStatus::Ok;
    result.consumed = total;
    result.frame    = std::move(frame);
    return result;
}

const char* chainTypeName(uint16_t type)
{
    switch (type) {
        case 0x0001:
            return "Chain Encoder";
        case 0x0002:
            return "Chain Angle";
        case 0x0003:
            return "Chain Key";
        case 0x0004:
            return "Chain Joystick";
        case 0x0005:
            return "Chain ToF";
        case 0x0006:
            return "Unit ChainBus";
        case 0x0007:
            return "Chain Switch";
        case 0x0008:
            return "Chain Pedal";
        case 0x0009:
            return "Chain PIR";
        case 0x000A:
            return "Chain MIC";
        case 0x000B:
            return "Chain Buzzer";
        case 0x000C:
            return "Unit 8Servos2";
        case 0x000D:
            return "Chain Mono";
        case 0x000E:
            return "Chain RGB";
        case 0x000F:
            return "Chain ENV";
        case 0x0010:
            return "Chain IMU";
        case 0x0011:
            return "Chain DLight";
        default:
            return "Unknown";
    }
}

}  // namespace hub
