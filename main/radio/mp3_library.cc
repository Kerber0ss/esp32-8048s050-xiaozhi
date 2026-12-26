#include "mp3_library.h"
#include <algorithm>
#include <cctype>

namespace mp3 {
namespace {
// Intentionally unbound: GPIO11-13 belong exclusively to INMP441 on this board.
// No probing, VFS access, SPI initialization or switching until hardware is ready.
Storage* Backend() { return nullptr; }

bool ValidPath(const std::string& path) {
    if (path.empty() || path.size() > 512 || path.back() == '/' ||
        path.find_first_of("\\:") != std::string::npos ||
        std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 32; }))
        return false;
    size_t start = 0;
    while (start < path.size()) {
        const auto end = path.find('/', start);
        auto part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == ".." || part.size() > 255)
            return false;
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return true;
}
}  // namespace

bool Ready() {
    auto* storage = Backend();
    return storage && storage->Ready();
}

bool IsTrack(const std::string& path) {
    if (!ValidPath(path) || path.size() < 5)
        return false;
    auto ext = path.substr(path.size() - 4);
    for (auto& c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".mp3" && path[path.size() - 5] != '/';
}

std::string Join(const std::string& folder, const std::string& name) {
    return folder.empty() ? name : folder + "/" + name;
}

Page Browse(const std::string& folder, unsigned page) {
    if (!Ready())
        return {{}, false, "SD-карта отключена"};
    if ((!folder.empty() && !ValidPath(folder)) || page > 65535)
        return {{}, false, "Неверная папка"};
    auto listing = Backend()->CachedPage(folder, page);
    if (listing.entries.size() > kPageSize)
        return {{}, false, "Слишком много записей"};
    std::erase_if(listing.entries, [&](const Entry& entry) {
        auto path = Join(folder, entry.name);
        return entry.name.find('/') != std::string::npos || !ValidPath(path) ||
               (!entry.folder && !IsTrack(path));
    });
    return listing;
}
std::unique_ptr<File> Open(const std::string& path, size_t offset) {
    if (!Ready() || !IsTrack(path))
        return {};
    return Backend()->Open(path, offset);
}
}  // namespace mp3
