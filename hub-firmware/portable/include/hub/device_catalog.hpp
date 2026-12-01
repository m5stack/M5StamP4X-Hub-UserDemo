#pragma once

#include <string>

#include "hub/json.hpp"

namespace hub {

Json deviceCatalogJson();
bool catalogContains(const std::string& id);
std::string catalogMode(const std::string& id);
std::string catalogSupport(const std::string& id);

}  // namespace hub
