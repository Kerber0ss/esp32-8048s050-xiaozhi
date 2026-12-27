#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mp3 {
constexpr size_t kPageSize = 12;
struct Entry {
    std::string name;
    bool folder;
};
struct Page {
    std::vector<Entry> entries;
    bool more = false;
    std::string error;
};

class File {
public:
    virtual ~File() = default;
    // Called only from the playback task. Zero is EOF, negative means removal/error.
    virtual int Read(uint8_t* data, size_t capacity) = 0;
};

// Hardware boundary. A future board driver owns the mux, mount and card lifetime.
// CachedPage must return immediately (schedule a scan on cache miss). Only Open
// and Read may wait for the card. All paths are relative to the music root.
class Storage {
public:
    virtual ~Storage() = default;
    virtual bool Ready() const = 0;
    virtual Page CachedPage(const std::string& folder, unsigned page) = 0;
    virtual std::unique_ptr<File> Open(const std::string& path, size_t offset) = 0;
};

bool Ready();
bool IsTrack(const std::string& path);
Page Browse(const std::string& folder, unsigned page);
std::unique_ptr<File> Open(const std::string& path, size_t offset);
std::string Join(const std::string& folder, const std::string& name);
}  // namespace mp3
