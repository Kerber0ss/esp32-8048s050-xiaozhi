#ifndef RADIO_SEARCH_H
#define RADIO_SEARCH_H

#include <string>
#include <vector>

#include "panel/panel_storage.h"

namespace radio {

struct Candidate {
    std::string id;  // local catalog id or "browser:<uuid>"
    std::string name;
    std::string url;
    std::string detail;  // country for Radio Browser hits
    bool local = false;
    int bitrate = 0;
    bool aac = false;
};

// Looks in the device catalog first, then asks Radio Browser. Results are kept
// so PlayCandidate() can start a station the model only saw by id.
bool Search(const std::string& query, int limit, std::vector<Candidate>* out, std::string* error);

// Only use metadata from a matching recent directory result, never a client claim.
void ApplyCatalogQuality(panel::RadioStation& station);

// Resolves an id from the last search (or the catalog) into a playable station.
bool ResolveCandidate(const std::string& id, panel::RadioStation* out, std::string* error);

}  // namespace radio

#endif  // RADIO_SEARCH_H
