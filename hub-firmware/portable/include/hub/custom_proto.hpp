#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "hub/json.hpp"

namespace hub {

// Parse hex string (allows spaces, commas, optional 0x prefixes) into raw bytes.
bool parseProtoHex(const std::string& text, std::vector<uint8_t>& out);

// Encode hex string + optional template substitutions (e.g. "11 {value:u8}", "{r:u8}{g:u8}{b:u8}")
// or ASCII text with \r \n escapes and {param} substitutions, then append optional checksum
// ("none" | "modbus16" | "sum8" | "xor8").
bool buildProtoPayload(const Json& spec, const Json& params, std::vector<uint8_t>& out, std::string* error = nullptr);

// Parse an I2C address field which may be a JSON number (68) or string ("0x44" / "68").
int parseProtoAddress(const Json& value, int fallback = -1);

// Evaluate all `fields` definitions in `protocol` against a raw response byte buffer,
// writing extracted & scaled metrics into `metricsOut`.
void evaluateProtoFields(const Json& protocol, const uint8_t* data, size_t len, Json& metricsOut);

// Append checksum bytes in-place ("none" | "modbus16" | "sum8" | "xor8").
void appendProtoChecksum(const std::string& kind, std::vector<uint8_t>& bytes);

}  // namespace hub
