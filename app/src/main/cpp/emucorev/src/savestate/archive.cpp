#include <emucorev/savestate/archive.h>

#include <miniz.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

#include <atomic>
#include <cstring>
#include <algorithm>
#include <array>
#include <limits>
#include <set>

namespace emucorev::savestate {

namespace {

// archive.cpp has no logger dependency (host test shims build it alone); report through the platform log.
void log_backup_skipped(const fs::path &path, uint64_t size) {
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_WARN, "emucorev", "[savestate] no .bak for %s: storage cannot hard-link and the state (%llu bytes) is too big to copy",
        path.string().c_str(), static_cast<unsigned long long>(size));
#else
    std::fprintf(stderr, "[savestate] no .bak for %s: storage cannot hard-link and the state (%llu bytes) is too big to copy\n",
        path.string().c_str(), static_cast<unsigned long long>(size));
#endif
}

bool file_size_of(FILE *file, uint64_t &size) {
    const int64_t current = std::ftell(file);
    if (current < 0)
        return false;
    if (std::fseek(file, 0, SEEK_END) != 0)
        return false;
    const int64_t end = std::ftell(file);
    if (end < 0)
        return false;
    if (std::fseek(file, current, SEEK_SET) != 0)
        return false;
    size = static_cast<uint64_t>(end);
    return true;
}

// mz_compressBound in 64 bits (mz_ulong is 32-bit on Windows hosts).
uint64_t deflate_bound(uint64_t raw_size) {
    return std::max<uint64_t>(128 + (raw_size * 110) / 100, 128 + raw_size + ((raw_size / (31 * 1024)) + 1) * 5);
}

constexpr size_t kStreamPiece = 1u << 30; // mz_stream counts in unsigned int

} // namespace

std::string describe_error(const char *what) {
    return what ? std::string(what) : std::string();
}

uint32_t crc32_buffer(const void *data, size_t size, uint32_t seed) {
    return static_cast<uint32_t>(mz_crc32(seed, static_cast<const unsigned char *>(data), size));
}

bool compress_buffer(const void *data, size_t size, std::vector<uint8_t> &out, std::string &error) {
    const mz_ulong bound = mz_compressBound(static_cast<mz_ulong>(size));
    out.resize(bound);
    mz_ulong out_len = bound;
    const int result = mz_compress2(out.data(), &out_len, static_cast<const unsigned char *>(data),
        static_cast<mz_ulong>(size), MZ_BEST_SPEED);
    if (result != MZ_OK) {
        error = "compression failed";
        out.clear();
        return false;
    }
    out.resize(out_len);
    return true;
}

bool decompress_buffer(const void *data, size_t size, size_t raw_size, std::vector<uint8_t> &out, std::string &error) {
    out.resize(raw_size);
    if (raw_size == 0)
        return true;
    mz_ulong out_len = static_cast<mz_ulong>(raw_size);
    const int result = mz_uncompress(out.data(), &out_len, static_cast<const unsigned char *>(data),
        static_cast<mz_ulong>(size));
    if (result != MZ_OK || out_len != raw_size) {
        error = "decompression failed";
        out.clear();
        return false;
    }
    return true;
}

Writer::~Writer() {
    if (!finalized_)
        abort();
    release_deflate();
}

void Writer::release_deflate() {
    if (!deflate_)
        return;
    mz_deflateEnd(deflate_);
    delete deflate_;
    deflate_ = nullptr;
}

bool Writer::deflate_pending(const uint8_t *data, size_t size, bool finish, std::string &error) {
    if (!deflate_) {
        if (finish)
            return true; // nothing was appended: an empty section stores no deflate stream
        deflate_ = new mz_stream{};
        if (mz_deflateInit(deflate_, MZ_BEST_SPEED) != MZ_OK) {
            release_deflate();
            error = "compression failed";
            return false;
        }
    }
    size_t offset = 0;
    do {
        const size_t piece = std::min(size - offset, kStreamPiece);
        const bool last = finish && offset + piece == size;
        deflate_->next_in = data ? data + offset : nullptr;
        deflate_->avail_in = static_cast<unsigned int>(piece);
        for (;;) {
            deflate_->next_out = comp_buf_.data();
            deflate_->avail_out = static_cast<unsigned int>(comp_buf_.size());
            const int status = mz_deflate(deflate_, last ? MZ_FINISH : MZ_NO_FLUSH);
            const size_t produced = comp_buf_.size() - deflate_->avail_out;
            if (status != MZ_OK && status != MZ_STREAM_END && !(status == MZ_BUF_ERROR && !last)) {
                error = "compression failed";
                return false;
            }
            if (!write_bytes(comp_buf_.data(), produced, error))
                return false;
            section_stored_size_ += produced;
            if (last ? status == MZ_STREAM_END : (status == MZ_BUF_ERROR || (deflate_->avail_in == 0 && deflate_->avail_out != 0)))
                break;
        }
        offset += piece;
    } while (offset < size);
    return true;
}

bool Writer::open(const fs::path &path, std::string &error) {
    if (file_) {
        error = "writer already open";
        return false;
    }

    path_ = path;
    temp_path_ = path;
    temp_path_ += fs::unique_path(".%%%%-%%%%-%%%%.tmp").native();

    file_ = FOPEN(temp_path_.c_str(), "wb");
    if (!file_) {
        error = "unable to create " + temp_path_.string();
        return false;
    }

    comp_buf_.resize(mz_compressBound(kMaxChunkRawSize) + 16);
    return true;
}

bool Writer::write_bytes(const void *data, size_t size, std::string &error) {
    if (size == 0)
        return true;
    if (std::fwrite(data, 1, size, file_) != size) {
        error = "write failed";
        return false;
    }
    return true;
}

bool Writer::flush_pending(std::string &error) {
    if (in_buf_used_ == 0)
        return true;
    if (!write_bytes(in_buf_, in_buf_used_, error))
        return false;
    in_buf_used_ = 0;
    return true;
}

bool Writer::write_section(SectionId id, const void *data, size_t size, bool compress, std::string &error) {
    if (kept_ && id != SectionId::Gpu) {
        const auto *bytes = static_cast<const uint8_t *>(data);
        (*kept_)[id].assign(bytes, bytes + size);
    }
    if (!begin_section(id, compress, error))
        return false;
    if (!append_section_data(data, size, error)) {
        abort();
        return false;
    }
    return end_section(error);
}

bool Writer::begin_section(SectionId id, bool compress, std::string &error) {
    if (!file_) {
        error = "writer not open";
        return false;
    }
    if (in_section_) {
        error = "section already open";
        return false;
    }
    if (static_cast<uint32_t>(id) == 0 || index_.size() >= 64) {
        error = "invalid section identifier or count";
        return false;
    }
    if (std::any_of(index_.begin(), index_.end(), [id](const auto &entry) { return entry.id == static_cast<uint32_t>(id); })) {
        error = "duplicate section";
        return false;
    }

    const int64_t offset = std::ftell(file_);
    if (offset < 0) {
        error = "unable to tell file position";
        return false;
    }

    in_section_ = true;
    section_id_ = id;
    section_compress_ = compress;
    section_offset_ = static_cast<uint64_t>(offset);
    section_raw_size_ = 0;
    section_stored_size_ = 0;
    section_crc_ = 0;
    in_buf_used_ = 0;
    release_deflate();
    if (compress) {
        // size prefix (raw, stored), patched by end_section once the stream is complete
        const uint8_t prefix[16] = {};
        if (!write_bytes(prefix, sizeof(prefix), error))
            return false;
        section_stored_size_ = sizeof(prefix);
    }
    return true;
}

bool Writer::append_section_data(const void *data, size_t size, std::string &error) {
    if (!in_section_) {
        error = "no open section";
        return false;
    }
    if (size == 0)
        return true;
    if (section_compress_ && size > kMaxSectionRawSize - section_raw_size_) {
        error = "section exceeds the save-state format size bound";
        return false;
    }

    const auto *bytes = static_cast<const uint8_t *>(data);
    section_crc_ = crc32_buffer(bytes, size, section_crc_);

    if (section_compress_) {
        section_raw_size_ += size;
        return deflate_pending(bytes, size, false, error);
    }

    if (!flush_pending(error))
        return false;
    if (!write_bytes(bytes, size, error))
        return false;
    section_stored_size_ += size;
    section_raw_size_ += size;
    return true;
}

bool Writer::end_section(std::string &error) {
    if (!in_section_) {
        error = "no open section";
        return false;
    }

    if (section_compress_) {
        if (!deflate_pending(nullptr, 0, true, error))
            return false;
        release_deflate();
        const uint64_t raw_size = section_raw_size_;
        const uint64_t stored_size = section_stored_size_ - 16;
        uint8_t prefix[16];
        std::memcpy(prefix, &raw_size, 8);
        std::memcpy(prefix + 8, &stored_size, 8);
        if (std::fseek(file_, static_cast<int64_t>(section_offset_), SEEK_SET) != 0
            || !write_bytes(prefix, sizeof(prefix), error) || std::fseek(file_, 0, SEEK_END) != 0) {
            if (error.empty())
                error = "unable to patch section header";
            return false;
        }
    } else {
        if (!flush_pending(error))
            return false;
    }

    SectionIndexEntry entry;
    entry.id = static_cast<uint32_t>(section_id_);
    entry.flags = section_compress_ ? kSectionFlagCompressed : kSectionFlagNone;
    entry.offset = section_offset_;
    entry.stored_size = section_stored_size_;
    entry.raw_size = section_raw_size_;
    entry.checksum = section_crc_;
    index_.push_back(entry);

    in_section_ = false;
    return true;
}

bool Writer::finalize(std::string &error) {
    if (!file_) {
        error = "writer not open";
        return false;
    }
    if (in_section_) {
        error = "section still open";
        return false;
    }
    if (index_.empty()) {
        error = "save state has no sections";
        return false;
    }

    const int64_t index_offset = std::ftell(file_);
    if (index_offset < 0) {
        error = "unable to tell file position";
        return false;
    }

    if (!index_.empty()) {
        if (!write_bytes(index_.data(), index_.size() * sizeof(SectionIndexEntry), error))
            return false;
    }

    const int64_t end_offset = std::ftell(file_);
    if (end_offset < 0) {
        error = "unable to tell file position";
        return false;
    }

    Footer footer;
    footer.index_offset = static_cast<uint64_t>(index_offset);
    footer.section_count = static_cast<uint32_t>(index_.size());
    footer.file_size = static_cast<uint64_t>(end_offset) + sizeof(Footer);
    footer.checksum = crc32_buffer(&footer, sizeof(Footer));

    if (!write_bytes(&footer, sizeof(Footer), error))
        return false;

    if (std::fflush(file_) != 0) {
        error = "flush failed";
        return false;
    }

    const int close_result = std::fclose(file_);
    file_ = nullptr;
    if (close_result != 0) {
        error = "close failed";
        return false;
    }

    boost::system::error_code ec;
    // Keep exactly one previous state as "<slot>.bak" so a slot that later vanishes or fails to load can still
    // be recovered by hand. The .bak is a hard link to the old data, so the slot is never renamed away: the
    // single rename below replaces it atomically and the main file exists at every point. A failed backup must
    // never block publishing the new state.
    fs::path backup_path = path_;
    backup_path += ".bak";
    if (fs::is_regular_file(path_, ec)) {
        fs::remove(backup_path, ec);
        bool backed_up = false;
        if (!backup_hard_link_disabled) {
            fs::create_hard_link(path_, backup_path, ec);
            backed_up = !ec;
        }
        if (!backed_up) {
            // Storage without hard links (FUSE/sdcardfs): copy small states, skip big ones.
            const auto size = fs::file_size(path_, ec);
            if (!ec && size <= backup_copy_limit) {
                fs::copy_file(path_, backup_path, ec);
            } else {
                static std::atomic<bool> logged{false};
                if (!logged.exchange(true))
                    log_backup_skipped(path_, size);
            }
        }
    }
    // rename replaces the slot atomically on Android/POSIX and uses MOVEFILE_REPLACE_EXISTING on Windows.
    fs::rename(temp_path_, path_, ec);
    if (ec) {
        error = "unable to commit file: " + ec.message();
        fs::remove(temp_path_, ec);
        return false;
    }

    finalized_ = true;
    return true;
}

void Writer::abort() {
    if (file_) {
        std::fclose(file_);
        file_ = nullptr;
    }
    release_deflate();
    if (!temp_path_.empty()) {
        boost::system::error_code ec;
        fs::remove(temp_path_, ec);
    }
    in_section_ = false;
}

uint64_t Writer::bytes_written() const {
    if (!file_)
        return 0;
    const int64_t pos = std::ftell(file_);
    return pos < 0 ? 0 : static_cast<uint64_t>(pos);
}

Reader::~Reader() {
    if (file_)
        std::fclose(file_);
}

bool Reader::open(const fs::path &path, std::string &error) {
    if (file_) {
        error = "reader already open";
        return false;
    }

    path_ = path;
    file_ = FOPEN(path_.c_str(), "rb");
    if (!file_) {
        error = "unable to open " + path_.string();
        return false;
    }

    uint64_t size = 0;
    if (!file_size_of(file_, size) || size < sizeof(Footer)) {
        error = "file is too small to be a save state";
        return false;
    }

    if (size > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())
        || std::fseek(file_, static_cast<int64_t>(size - sizeof(Footer)), SEEK_SET) != 0) {
        error = "unable to read footer";
        return false;
    }

    if (std::fread(&footer_, 1, sizeof(Footer), file_) != sizeof(Footer)) {
        error = "unable to read footer";
        return false;
    }

    if (footer_.magic != kFooterMagic) {
        error = "not an EmuCoreV save state";
        return false;
    }
    if (footer_.version != kFormatVersion) {
        error = "unsupported save state version";
        return false;
    }
    if (footer_.file_size != size) {
        error = "save state is truncated";
        return false;
    }

    const uint32_t expected_crc = footer_.checksum;
    footer_.checksum = 0;
    if (crc32_buffer(&footer_, sizeof(Footer)) != expected_crc) {
        error = "save state footer is corrupted";
        return false;
    }
    footer_.checksum = expected_crc;

    if (footer_.section_count == 0 || footer_.section_count > 64) {
        error = "invalid save state index";
        return false;
    }

    index_.resize(footer_.section_count);
    const uint64_t index_bytes = static_cast<uint64_t>(footer_.section_count) * sizeof(SectionIndexEntry);
    const uint64_t payload_end = size - sizeof(Footer);
    if (index_bytes > payload_end || footer_.index_offset != payload_end - index_bytes) {
        error = "invalid save state index";
        return false;
    }
    if (std::fseek(file_, static_cast<int64_t>(footer_.index_offset), SEEK_SET) != 0
        || std::fread(index_.data(), 1, index_bytes, file_) != index_bytes) {
        error = "unable to read save state index";
        return false;
    }

    std::set<uint32_t> ids;
    std::vector<SectionIndexEntry> ordered = index_;
    std::sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) { return a.offset < b.offset; });
    uint64_t previous_end = 0;
    for (const SectionIndexEntry &entry : ordered) {
        if (!entry.id || !ids.insert(entry.id).second || (entry.flags & ~kSectionFlagCompressed)
            || entry.reserved != 0 || entry.offset > footer_.index_offset
            || entry.stored_size > footer_.index_offset - entry.offset
            || entry.offset < previous_end) {
            error = "save state section is out of bounds";
            return false;
        }
        if ((entry.flags & kSectionFlagCompressed)
            ? (entry.stored_size < 16 || entry.raw_size > kMaxSectionRawSize
                || entry.stored_size - 16 > deflate_bound(entry.raw_size)
                || entry.raw_size / kMaxDeflateRatio > entry.stored_size - 16)
            : (entry.raw_size != entry.stored_size)) {
            error = "invalid save state section size";
            return false;
        }
        previous_end = entry.offset + entry.stored_size;
    }

    return true;
}

const SectionIndexEntry *Reader::find(SectionId id) const {
    for (const SectionIndexEntry &entry : index_) {
        if (entry.id == static_cast<uint32_t>(id))
            return &entry;
    }
    return nullptr;
}

bool Reader::has_section(SectionId id) const {
    return find(id) != nullptr;
}

bool Reader::read_raw(uint64_t offset, void *dst, size_t size, std::string &error) {
    if (offset > footer_.index_offset || size > footer_.index_offset - offset
        || std::fseek(file_, static_cast<int64_t>(offset), SEEK_SET) != 0) {
        error = "seek failed";
        return false;
    }
    if (size && std::fread(dst, 1, size, file_) != size) {
        error = "short read";
        return false;
    }
    return true;
}

bool Reader::read_section(SectionId id, std::vector<uint8_t> &out, std::string &error) {
    const SectionIndexEntry *entry = find(id);
    if (!entry) {
        error = "section not found";
        return false;
    }

    const bool compressed = (entry->flags & kSectionFlagCompressed) != 0;
    uint32_t checksum = 0;
    if (!compressed) {
        // raw_size == stored_size, which open() bounded by the file size
        out.resize(entry->raw_size);
        if (entry->raw_size && !read_raw(entry->offset, out.data(), out.size(), error))
            return false;
        checksum = crc32_buffer(out.data(), out.size());
    } else if (!inflate_section(*entry, &out, checksum, error)) {
        out.clear();
        return false;
    }

    if (checksum != entry->checksum) {
        error = "section checksum mismatch";
        out.clear();
        return false;
    }
    return true;
}

bool Reader::inflate_section(const SectionIndexEntry &entry, std::vector<uint8_t> *out, uint32_t &checksum, std::string &error) {
    uint8_t prefix[16];
    if (!read_raw(entry.offset, prefix, sizeof(prefix), error))
        return false;
    uint64_t raw_size = 0;
    uint64_t stored_size = 0;
    std::memcpy(&raw_size, prefix, 8);
    std::memcpy(&stored_size, prefix + 8, 8);
    if (raw_size != entry.raw_size || stored_size != entry.stored_size - sizeof(prefix)
        || (raw_size == 0 && stored_size != 0)) {
        error = "corrupted section header";
        return false;
    }
    checksum = 0;
    if (out)
        out->clear();
    if (raw_size == 0)
        return true;

    mz_stream stream{};
    if (mz_inflateInit(&stream) != MZ_OK) {
        error = "decompression failed";
        return false;
    }
    // The output grows only with what the stream really inflates to; open() already tied raw_size to the
    // stored size, so a malformed index cannot make this allocate ahead of the file's data.
    std::vector<uint8_t> input(static_cast<size_t>(std::min<uint64_t>(stored_size, 1u << 20)));
    std::vector<uint8_t> scratch(out ? 0 : static_cast<size_t>(std::min<uint64_t>(raw_size, 1u << 20)));
    uint8_t overflow = 0;
    uint64_t consumed = 0;
    uint64_t produced = 0;
    int status = MZ_OK;
    bool failed = false;
    while (status != MZ_STREAM_END) {
        if (stream.avail_in == 0) {
            if (consumed == stored_size) {
                failed = true;
                break;
            }
            const size_t piece = static_cast<size_t>(std::min<uint64_t>(input.size(), stored_size - consumed));
            if (!read_raw(entry.offset + sizeof(prefix) + consumed, input.data(), piece, error)) {
                mz_inflateEnd(&stream);
                return false;
            }
            consumed += piece;
            stream.next_in = input.data();
            stream.avail_in = static_cast<unsigned int>(piece);
        }
        uint8_t *dst = &overflow;
        size_t room = 1; // past the declared size: any further output marks a malformed section
        if (produced < raw_size) {
            if (out) {
                if (produced == out->size())
                    out->resize(static_cast<size_t>(std::min<uint64_t>(raw_size, std::max<uint64_t>(produced * 2, 4u << 20))));
                dst = out->data() + produced;
                room = std::min(out->size() - static_cast<size_t>(produced), kStreamPiece);
            } else {
                dst = scratch.data();
                room = static_cast<size_t>(std::min<uint64_t>(scratch.size(), raw_size - produced));
            }
        }
        stream.next_out = dst;
        stream.avail_out = static_cast<unsigned int>(room);
        status = mz_inflate(&stream, MZ_NO_FLUSH);
        const size_t got = room - stream.avail_out;
        if ((status != MZ_OK && status != MZ_STREAM_END) || (dst == &overflow && got)) {
            failed = true;
            break;
        }
        checksum = crc32_buffer(dst, got, checksum);
        produced += got;
    }
    mz_inflateEnd(&stream);
    if (failed || produced != raw_size || consumed != stored_size || stream.avail_in != 0) {
        error = "decompression failed";
        return false;
    }
    return true;
}

std::unique_ptr<SectionReader> Reader::open_section(SectionId id, std::string &error) {
    const SectionIndexEntry *entry = find(id);
    if (!entry) {
        error = "section not found";
        return nullptr;
    }
    if (entry->flags & kSectionFlagCompressed) {
        error = "section is compressed";
        return nullptr;
    }

    auto section = std::make_unique<SectionReader>();
    section->owner_ = this;
    section->start_ = entry->offset;
    section->size_ = entry->stored_size;
    section->offset_ = 0;
    section->compressed_ = false;
    return section;
}

bool SectionReader::read(void *dst, size_t size, std::string &error) {
    if (compressed_) {
        error = "compressed section streaming is not supported";
        return false;
    }
    if (size > size_ - offset_) {
        error = "read past end of section";
        return false;
    }
    if (size && !owner_->read_raw(start_ + offset_, dst, size, error))
        return false;
    offset_ += size;
    return true;
}

bool SectionReader::skip(uint64_t size, std::string &error) {
    if (size > size_ - offset_) {
        error = "skip past end of section";
        return false;
    }
    offset_ += size;
    return true;
}

bool Reader::validate_sections(std::string &error) {
    std::array<uint8_t, 1u << 16> chunk;
    for (const auto &entry : index_) {
        if (entry.flags & kSectionFlagCompressed) {
            uint32_t checksum = 0;
            if (!inflate_section(entry, nullptr, checksum, error))
                return false;
            if (checksum != entry.checksum) {
                error = "section checksum mismatch";
                return false;
            }
            continue;
        }
        uint64_t offset = 0;
        uint32_t checksum = 0;
        while (offset < entry.stored_size) {
            const size_t count = static_cast<size_t>(std::min<uint64_t>(chunk.size(), entry.stored_size - offset));
            if (!read_raw(entry.offset + offset, chunk.data(), count, error))
                return false;
            checksum = crc32_buffer(chunk.data(), count, checksum);
            offset += count;
        }
        if (checksum != entry.checksum) {
            error = "section checksum mismatch";
            return false;
        }
    }
    return true;
}

} // namespace emucorev::savestate
