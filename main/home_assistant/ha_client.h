#pragma once

#include <string>
#include <vector>
#include "cjson_utils.h"

namespace ha {
struct Entity {
    std::string entity_id;
    std::string name;
    std::string state;
    bool can_toggle = false;
};

bool ValidateDashboard(const cJSON* cards, std::string& error);
CJsonUniquePtr Catalog(int offset, std::string& error);
void Invalidate();
void RefreshAsync(const std::string& toggle_id = {});
std::vector<Entity> GetCachedEntities(std::string& status);
}  // namespace ha
