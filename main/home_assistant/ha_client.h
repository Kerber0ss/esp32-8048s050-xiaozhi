#ifndef HA_CLIENT_H
#define HA_CLIENT_H

#include <string>
#include <vector>

namespace ha {

struct Entity {
    std::string entity_id;
    std::string name;
    std::string state;
    bool can_toggle = false;  // light/switch/input_boolean/scene-like domains
};

// Loads the entity list from the configured Home Assistant. The URL and token
// come from the panel storage; nothing is cached in NVS here.
bool FetchEntities(std::vector<Entity>* out, std::string* error);

// Calls <domain>.toggle with the entity id. Used by the touch screen and MCP.
bool Toggle(const std::string& entity_id, std::string* error);

// Last successful list, so the screen can redraw without a network round trip.
std::vector<Entity> GetCachedEntities();

}  // namespace ha

#endif  // HA_CLIENT_H
