#pragma once

// Own ZIP reader/writer (PKWARE APPNOTE 6.3): the .lmb container.
// Methods: stored (0) and deflate (8, own deflate/inflate); UTF-8 names (flag 11);
// ZIP64 for sizes/offsets >= 4 GiB and more than 65535 entries. No encryption,
// no multi-disk archives, no data descriptors on write (the reader accepts them).

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace lmb::detail {

class ZipWriter {
public:
    explicit ZipWriter(std::time_t modified = std::time(nullptr));
    // level 0: stored; 1..9: deflate (stored anyway when that is not smaller)
    void add(const std::string& name, const std::uint8_t* data, std::size_t size, int level);
    void add(const std::string& name, const std::vector<std::uint8_t>& data, int level) {
        add(name, data.data(), data.size(), level);
    }
    std::vector<std::uint8_t> finish(); // the whole archive; the writer is empty afterwards

private:
    struct Entry {
        std::string name;
        std::uint32_t crc = 0;
        std::uint64_t size = 0, packed = 0, offset = 0;
        std::uint16_t method = 0;
    };
    std::vector<std::uint8_t> out_;
    std::vector<Entry> entries_;
    std::uint16_t dosTime_ = 0, dosDate_ = 0;
};

class ZipReader {
public:
    struct Entry {
        std::string name;
        std::uint32_t crc = 0;
        std::uint64_t size = 0, packed = 0, offset = 0;
        std::uint16_t method = 0, flags = 0;
    };
    // Keeps a reference to `archive`: it must outlive the reader.
    bool open(const std::vector<std::uint8_t>& archive, std::string& error);
    const std::vector<Entry>& entries() const { return entries_; }
    const Entry* find(const std::string& name) const;
    // Decompresses and checks the CRC; fails above maxSize bytes.
    bool read(const Entry& e, std::vector<std::uint8_t>& out, std::string& error,
              std::size_t maxSize = std::size_t(1) << 32) const;
    bool read(const std::string& name, std::vector<std::uint8_t>& out, std::string& error,
              std::size_t maxSize = std::size_t(1) << 32) const;

private:
    const std::vector<std::uint8_t>* data_ = nullptr;
    std::vector<Entry> entries_;
};

} // namespace lmb::detail
