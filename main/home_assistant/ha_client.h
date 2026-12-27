#pragma once

#include <string>
#include <vector>
#include "cjson_utils.h"

namespace ha {
struct Box {
    int x = 0, y = 0, w = 4, h = 1;
};
struct Panel {
    int index = 0, count = 1;
    std::string title = "Дом";
};
constexpr int kIconCount = 12;
struct Entity {
    std::string entity_id;
    std::string name;
    std::string state;
    bool can_toggle = false;
    Box box{};
    bool button = false;
    int icon = 0;
};

bool ValidateDashboard(const cJSON* cards, std::string& error);
CJsonUniquePtr Catalog(int offset, std::string& error);
void Invalidate();
void RefreshAsync(const std::string& toggle_id = {});
void ChangePanel(int delta);
std::vector<Entity> GetCachedEntities(std::string& status, Panel* page = nullptr);
}  // namespace ha
