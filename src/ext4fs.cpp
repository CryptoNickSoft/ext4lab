#include "ext4fs.h"
#include "blockdev.h"
#include "crc32c.h"
#include "bitops.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>
#include <cstdio>
#include <ctime>
#include <algorithm>
#include <functional>

namespace e4t {

namespace {

uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

std::vector<std::string> splitPath(const std::string& p) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i <= p.size()) {
        size_t j = p.find('/', i);
        if (j == std::string::npos) j = p.size();
        if (j > i) out.push_back(p.substr(i, j - i));
        i = j + 1;
    }
    return out;
}

std::wstring utf16(const std::string& u) {
    if (u.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), &w[0], n);
    return w;
}

uint64_t inodeSizeOf(const Inode* in) {
    return (uint64_t)in->i_size_lo | ((uint64_t)in->i_size_high << 32);
}

uint32_t popcount(const uint8_t* bm, uint32_t bits) {
    uint32_t c = 0;
    uint32_t full = bits >> 3;
    for (uint32_t i = 0; i < full; ++i) {
        uint8_t b = bm[i];
        while (b) { b &= (uint8_t)(b - 1); ++c; }
    }
    uint32_t rem = bits & 7;
    if (rem) {
        uint8_t b = (uint8_t)(bm[full] & ((1u << rem) - 1u));
        while (b) { b &= (uint8_t)(b - 1); ++c; }
    }
    return c;
}

uint32_t now32() { return (uint32_t)std::time(nullptr); }

}

bool FileInfo::isDir() const { return (mode & mode::IFMT) == mode::IFDIR; }
bool FileInfo::isReg() const { return (mode & mode::IFMT) == mode::IFREG; }
bool FileInfo::isSymlink() const { return (mode & mode::IFMT) == mode::IFLNK; }
char FileInfo::typeChar() const {
    switch (mode & mode::IFMT) {
        case mode::IFDIR: return 'd';
        case mode::IFLNK: return 'l';
        case mode::IFCHR: return 'c';
        case mode::IFBLK: return 'b';
        case mode::IFIFO: return 'p';
        case mode::IFSOCK: return 's';
        default: return '-';
    }
}

struct Ext4Fs::Cache {
    struct E { uint64_t blk; std::vector<uint8_t> data; bool dirty; uint64_t stamp; };
    size_t cap;
    std::vector<E> v;
    uint64_t seq = 0;
    explicit Cache(size_t c) : cap(c) { v.reserve(c); }
};

Ext4Fs::Ext4Fs(BlockDevice& d, Mode m) : dev(d), mode(m), rw(m == Mode::RW) {
    std::memset(&sb, 0, sizeof(sb));
    cache_ = std::make_unique<Cache>(256);
}

Ext4Fs::~Ext4Fs() {}

void Ext4Fs::load() {
    dev.readAt(1024, &sb, sizeof(sb));
    if (sb.s_magic != SUPER_MAGIC)
        throw Error("не ext4/ext2: неверная сигнатура суперблока (0x" + std::to_string(sb.s_magic) + ")");

    uint32_t log = sb.s_log_block_size;
    blockSize_ = 1024u << log;
    if (blockSize_ < 1024 || blockSize_ > 65536 || (blockSize_ & (blockSize_ - 1)))
        throw Error("некорректный размер блока");

    inodeSize_ = sb.s_inode_size ? sb.s_inode_size : 128;
    if (inodeSize_ < 128) throw Error("некорректный размер inode");

    firstDataBlock_ = sb.s_first_data_block;
    blocksPerGroup_ = sb.s_blocks_per_group;
    inodesPerGroup_ = sb.s_inodes_per_group;
    if (blocksPerGroup_ == 0 || inodesPerGroup_ == 0) throw Error("битые параметры ФС");

    uint32_t c = sb.s_feature_compat;
    uint32_t ic = sb.s_feature_incompat;
    uint32_t rc = sb.s_feature_ro_compat;
    hasFiletype_   = (ic & feat::INCOMPAT_FILETYPE) != 0;
    hasExtents_    = (ic & feat::INCOMPAT_EXTENTS) != 0;
    has64bit_      = (ic & feat::INCOMPAT_64BIT) != 0;
    hasFlexBg_     = (ic & feat::INCOMPAT_FLEX_BG) != 0;
    hasDirIndex_   = (c & feat::COMPAT_DIR_INDEX) != 0;
    hasInlineData_ = (ic & feat::INCOMPAT_INLINE_DATA) != 0;
    hasEncrypt_    = (ic & feat::INCOMPAT_ENCRYPT) != 0;
    hasMetaBg_     = (ic & feat::INCOMPAT_META_BG) != 0;
    hasCasefold_   = (ic & feat::INCOMPAT_CASEFOLD) != 0;
    hasCsumSeed_   = (ic & feat::INCOMPAT_CSUM_SEED) != 0;
    hasMetadataCsum_= (rc & feat::RO_METADATA_CSUM) != 0;
    hasGdtCsum_    = (rc & feat::RO_GDT_CSUM) != 0;
    hasBigalloc_   = (rc & feat::RO_BIGALLOC) != 0;

    if (!hasFiletype_)
        throw Error("ФС без признака FILETYPE не поддерживается");
    if (hasMetaBg_)
        throw Error("ФС с meta_bg не поддерживается");
    if (hasBigalloc_)
        throw Error("ФС с bigalloc не поддерживается");
    if (hasInlineData_)
        throw Error("ФС с inline_data не поддерживается");
    if (hasEncrypt_)
        throw Error("ФС с шифрованием не поддерживается");
    if (hasCasefold_)
        throw Error("ФС с casefold не поддерживается");
    if (sb.s_feature_incompat & feat::INCOMPAT_RECOVER) {
        if (rw) throw Error("в журнале есть невыполненные операции — удаление невозможно до e2fsck");
    }
    if (rw && (sb.s_state & STATE_VALID_FS) == 0)
        throw Error("ФС не была чисто размонтирована — удаление невозможно без e2fsck");

    blocksCount_ = (uint64_t)sb.s_blocks_count_lo | ((uint64_t)sb.s_blocks_count_hi << 32);
    inodesCount_ = sb.s_inodes_count;
    if (blocksCount_ == 0) throw Error("пустая ФС");

    groupCount_ = (uint32_t)((blocksCount_ - firstDataBlock_ + blocksPerGroup_ - 1) / blocksPerGroup_);
    descSize_ = has64bit_ ? sb.s_desc_size : 32;
    if (descSize_ < 32) descSize_ = 32;
    if (has64bit_ && descSize_ < 64) throw Error("64bit ФС с desc_size < 64 не поддерживается");

    if (hasCsumSeed_)
        csumSeed_ = sb.s_checksum_seed;
    else
        csumSeed_ = crc32c(~0u, sb.s_uuid, 16);

    loadGdt();
}

void Ext4Fs::loadGdt() {
    uint64_t size = (uint64_t)groupCount_ * descSize_;
    gdt_.resize((size_t)size);
    dev.readAt(gdOffset(0), gdt_.data(), gdt_.size());
    dirtyGdt_ = false;
}

uint64_t Ext4Fs::gdOffset(uint32_t grp) const {
    return (uint64_t)(firstDataBlock_ + 1u) * blockSize_ + (uint64_t)grp * descSize_;
}

GroupDesc* Ext4Fs::gd(uint32_t grp) {
    return reinterpret_cast<GroupDesc*>(gdt_.data() + (size_t)grp * descSize_);
}

const GroupDesc* Ext4Fs::gd(uint32_t grp) const {
    return reinterpret_cast<const GroupDesc*>(gdt_.data() + (size_t)grp * descSize_);
}

uint32_t Ext4Fs::bgBlockBitmap(uint32_t grp) const {
    const GroupDesc* g = gd(grp);
    return g->bg_block_bitmap_lo | ((uint64_t)g->bg_block_bitmap_hi << 32);
}

uint32_t Ext4Fs::bgInodeBitmap(uint32_t grp) const {
    const GroupDesc* g = gd(grp);
    return g->bg_inode_bitmap_lo | ((uint64_t)g->bg_inode_bitmap_hi << 32);
}

uint32_t Ext4Fs::bgInodeTable(uint32_t grp) const {
    const GroupDesc* g = gd(grp);
    return g->bg_inode_table_lo | ((uint64_t)g->bg_inode_table_hi << 32);
}

uint32_t Ext4Fs::bgFreeBlocks(uint32_t grp) const {
    const GroupDesc* g = gd(grp);
    return (uint32_t)g->bg_free_blocks_count_lo | ((uint32_t)g->bg_free_blocks_count_hi << 16);
}

uint32_t Ext4Fs::bgFreeInodes(uint32_t grp) const {
    const GroupDesc* g = gd(grp);
    return (uint32_t)g->bg_free_inodes_count_lo | ((uint32_t)g->bg_free_inodes_count_hi << 16);
}

uint32_t Ext4Fs::bgUsedDirs(uint32_t grp) const {
    const GroupDesc* g = gd(grp);
    return (uint32_t)g->bg_used_dirs_count_lo | ((uint32_t)g->bg_used_dirs_count_hi << 16);
}

void Ext4Fs::setBgFreeBlocks(uint32_t grp, uint32_t v) {
    GroupDesc* g = gd(grp);
    g->bg_free_blocks_count_lo = (uint16_t)v;
    g->bg_free_blocks_count_hi = (uint16_t)(v >> 16);
}

void Ext4Fs::setBgFreeInodes(uint32_t grp, uint32_t v) {
    GroupDesc* g = gd(grp);
    g->bg_free_inodes_count_lo = (uint16_t)v;
    g->bg_free_inodes_count_hi = (uint16_t)(v >> 16);
}

void Ext4Fs::setBgUsedDirs(uint32_t grp, uint32_t v) {
    GroupDesc* g = gd(grp);
    g->bg_used_dirs_count_lo = (uint16_t)v;
    g->bg_used_dirs_count_hi = (uint16_t)(v >> 16);
}

void Ext4Fs::bumpFreeBlocks(int delta) {
    uint64_t f = (uint64_t)sb.s_free_blocks_count_lo | ((uint64_t)sb.s_free_blocks_count_hi << 32);
    f = (uint64_t)((int64_t)f + delta);
    sb.s_free_blocks_count_lo = (uint32_t)f;
    sb.s_free_blocks_count_hi = (uint32_t)(f >> 32);
    dirtySb_ = true;
}

void Ext4Fs::bumpFreeInodes(int delta) {
    uint64_t f = (uint64_t)sb.s_free_inodes_count;
    f = (uint64_t)((int64_t)f + delta);
    sb.s_free_inodes_count = (uint32_t)f;
    dirtySb_ = true;
}

uint32_t Ext4Fs::groupBlocks(uint32_t grp) const {
    uint64_t start = firstDataBlock_ + (uint64_t)grp * blocksPerGroup_;
    if (start >= blocksCount_) return 0;
    uint64_t end = start + blocksPerGroup_;
    if (end > blocksCount_) end = blocksCount_;
    return (uint32_t)(end - start);
}

uint32_t Ext4Fs::blockGroupOf(uint64_t blk) const {
    return (uint32_t)((blk - firstDataBlock_) / blocksPerGroup_);
}

uint32_t Ext4Fs::sbChecksum() const {
    return crc32c(~0u, &sb, 0x3FCu);
}

void Ext4Fs::updateSbChecksum() {
    if (hasMetadataCsum_)
        sb.s_checksum = sbChecksum();
}

uint32_t Ext4Fs::gdChecksum(uint32_t grp) const {
    if (!hasMetadataCsum_ && !hasGdtCsum_) return 0;
    uint32_t leGrp = grp;
    uint32_t crc = crc32c(csumSeed_, &leGrp, 4);
    const uint8_t* g = gdt_.data() + (size_t)grp * descSize_;
    crc = crc32c(crc, g, 0x1Eu);
    if (descSize_ > 0x20u)
        crc = crc32c(crc, g + 0x20u, descSize_ - 0x20u);
    return crc & 0xFFFFu;
}

void Ext4Fs::updateGdChecksum(uint32_t grp) {
    if (hasMetadataCsum_ || hasGdtCsum_)
        gd(grp)->bg_checksum = (uint16_t)gdChecksum(grp);
}

uint32_t Ext4Fs::blockBitmapChecksum(uint32_t grp, const uint8_t* bm) {
    (void)grp;
    if (!hasMetadataCsum_) return 0;
    uint32_t size = blocksPerGroup_ / 8;
    if (size > blockSize_) size = blockSize_;
    return crc32c(csumSeed_, bm, size);
}

uint32_t Ext4Fs::inodeBitmapChecksum(uint32_t grp, const uint8_t* bm) {
    (void)grp;
    if (!hasMetadataCsum_) return 0;
    uint32_t size = inodesPerGroup_ / 8;
    if (size > blockSize_) size = blockSize_;
    return crc32c(csumSeed_, bm, size);
}

uint32_t Ext4Fs::inodeChecksum(uint32_t ino, const uint8_t* raw) const {
    if (!hasMetadataCsum_) return 0;
    uint8_t zero[2] = {0, 0};
    uint32_t n = ino;
    uint32_t gen;
    std::memcpy(&gen, raw + 0x64, 4);
    uint32_t crc = crc32c(csumSeed_, &n, 4);
    crc = crc32c(crc, &gen, 4);
    crc = crc32c(crc, raw, 0x7Cu);
    crc = crc32c(crc, zero, 2);
    crc = crc32c(crc, raw + 0x7Eu, 128 - 0x7Eu);
    if (inodeSize_ > 128) {
        crc = crc32c(crc, raw + 128, 0x82u - 128u);
        uint16_t extra = (uint16_t)(raw[0x80] | (raw[0x81] << 8));
        if (extra >= 4) {
            crc = crc32c(crc, zero, 2);
            crc = crc32c(crc, raw + 0x84u, inodeSize_ - 0x84u);
        } else {
            crc = crc32c(crc, raw + 0x82u, inodeSize_ - 0x82u);
        }
    }
    return crc;
}

void Ext4Fs::setInodeChecksum(uint32_t ino, uint8_t* raw) const {
    if (!hasMetadataCsum_) return;
    uint32_t c = inodeChecksum(ino, raw);
    raw[0x7C] = (uint8_t)(c & 0xFF);
    raw[0x7D] = (uint8_t)((c >> 8) & 0xFF);
    if (inodeSize_ > 128) {
        uint16_t extra = (uint16_t)(raw[0x80] | (raw[0x81] << 8));
        if (extra >= 4) {
            raw[0x82] = (uint8_t)((c >> 16) & 0xFF);
            raw[0x83] = (uint8_t)((c >> 24) & 0xFF);
        }
    }
}

uint32_t Ext4Fs::dirTailChecksum(uint32_t dirIno, const uint8_t* blk) const {
    if (!hasMetadataCsum_) return 0;
    std::vector<uint8_t> raw;
    readInodeRaw(dirIno, raw);
    uint32_t gen;
    std::memcpy(&gen, raw.data() + 0x64, 4);
    uint32_t n = dirIno;
    uint32_t crc = crc32c(csumSeed_, &n, 4);
    crc = crc32c(crc, &gen, 4);
    const uint8_t* tail = blk + blockSize_ - 12;
    crc = crc32c(crc, tail, 8);
    return crc;
}

uint8_t* Ext4Fs::getBlockBitmap(uint32_t grp) {
    uint64_t blk = bgBlockBitmap(grp);
    return cacheGet(blk);
}

uint8_t* Ext4Fs::getInodeBitmap(uint32_t grp) {
    uint64_t blk = bgInodeBitmap(grp);
    return cacheGet(blk);
}

uint8_t* Ext4Fs::cacheGet(uint64_t blk) {
    Cache& c = *cache_;
    for (auto& e : c.v)
        if (e.blk == blk) { e.stamp = ++c.seq; return e.data.data(); }
    if (c.v.size() == c.cap) {
        size_t best = 0;
        for (size_t i = 1; i < c.v.size(); ++i)
            if (c.v[i].stamp < c.v[best].stamp) best = i;
        if (c.v[best].dirty)
            dev.writeAt(c.v[best].blk * blockSize_, c.v[best].data.data(), blockSize_);
        c.v.erase(c.v.begin() + best);
    }
    Cache::E e;
    e.blk = blk;
    e.data.assign(blockSize_, 0);
    e.dirty = false;
    e.stamp = ++c.seq;
    dev.readAt(blk * blockSize_, e.data.data(), blockSize_);
    c.v.push_back(std::move(e));
    return c.v.back().data.data();
}

void Ext4Fs::cacheDirty(uint64_t blk) {
    Cache& c = *cache_;
    for (auto& e : c.v)
        if (e.blk == blk) e.dirty = true;
}

void Ext4Fs::cacheFlush() {
    Cache& c = *cache_;
    for (auto& e : c.v)
        if (e.dirty) {
            dev.writeAt(e.blk * blockSize_, e.data.data(), blockSize_);
            e.dirty = false;
        }
}

void Ext4Fs::writeGdt() {
    if (!dirtyGdt_) return;
    dev.writeAt(gdOffset(0), gdt_.data(), gdt_.size());
    dirtyGdt_ = false;
}

void Ext4Fs::readInodeRaw(uint32_t ino, std::vector<uint8_t>& out) const {
    if (ino == 0 || ino > inodesCount_) throw Error("inode вне диапазона");
    uint32_t grp = (ino - 1) / inodesPerGroup_;
    uint32_t idx = (ino - 1) % inodesPerGroup_;
    if (grp >= groupCount_) throw Error("inode вне диапазона");
    out.resize(inodeSize_);
    uint64_t off = (uint64_t)bgInodeTable(grp) * blockSize_ + (uint64_t)idx * inodeSize_;
    dev.readAt(off, out.data(), out.size());
}

void Ext4Fs::writeInodeRaw(uint32_t ino, const std::vector<uint8_t>& raw) {
    uint32_t grp = (ino - 1) / inodesPerGroup_;
    uint32_t idx = (ino - 1) % inodesPerGroup_;
    uint64_t off = (uint64_t)bgInodeTable(grp) * blockSize_ + (uint64_t)idx * inodeSize_;
    dev.writeAt(off, raw.data(), raw.size());
}

int Ext4Fs::loadInode(uint32_t ino, FileInfo& fi, std::vector<uint8_t>* rawOut) {
    std::vector<uint8_t> raw;
    readInodeRaw(ino, raw);
    const Inode* in = reinterpret_cast<const Inode*>(raw.data());
    fi = FileInfo{};
    fi.ino = ino;
    fi.mode = in->i_mode;
    fi.size = inodeSizeOf(in);
    uint32_t blocksHi = 0;
    uint32_t uidHi = 0, gidHi = 0;
    if (inodeSize_ > 128) {
        blocksHi = (uint32_t)(raw[0x74] | (raw[0x75] << 8));
        uidHi = (uint32_t)(raw[0x78] | (raw[0x79] << 8));
        gidHi = (uint32_t)(raw[0x7A] | (raw[0x7B] << 8));
    }
    fi.blocks = in->i_blocks_lo | ((uint64_t)blocksHi << 32);
    fi.uid = in->i_uid | (uidHi << 16);
    fi.gid = in->i_gid | (gidHi << 16);
    fi.links = in->i_links_count;
    fi.ctime = in->i_ctime;
    fi.mtime = in->i_mtime;
    fi.atime = in->i_atime;
    if (fi.isSymlink() && fi.size < blockSize_ && !(in->i_flags & ino::EXTENTS_FL))
        fi.symlink.assign(reinterpret_cast<const char*>(in->i_block), (size_t)fi.size);
    if (rawOut) *rawOut = std::move(raw);
    return 0;
}

int Ext4Fs::inodeInfo(uint32_t ino, FileInfo& out) {
    return loadInode(ino, out, nullptr);
}

int Ext4Fs::collectLeafBlocks(uint32_t ino,
                              const std::vector<uint8_t>& raw,
                              std::vector<int64_t>& leafs,
                              std::vector<uint64_t>& meta) const {
    (void)ino;
    const Inode* in = reinterpret_cast<const Inode*>(raw.data());
    uint64_t size = inodeSizeOf(in);
    uint64_t nblocks = (size + blockSize_ - 1) / blockSize_;
    if (nblocks > (uint64_t)64ll * 1024 * 1024) throw Error("файл слишком велик для обработки");
    leafs.assign((size_t)nblocks, 0);

    if (hasExtents_ && (in->i_flags & ino::EXTENTS_FL)) {
        const uint8_t* node = in->i_block;
        const ExtentHeader* eh = reinterpret_cast<const ExtentHeader*>(node);
        if (eh->eh_magic != EXTENT_MAGIC) throw Error("битое extent-дерево");

        std::function<void(const uint8_t*)> walk = [&](const uint8_t* nd) {
            const ExtentHeader* h = reinterpret_cast<const ExtentHeader*>(nd);
            if (h->eh_magic != EXTENT_MAGIC) throw Error("битое extent-дерево");
            if (h->eh_depth == 0) {
                for (uint16_t i = 0; i < h->eh_entries; ++i) {
                    const Extent* e = reinterpret_cast<const Extent*>(nd + 12 + i * 12);
                    uint32_t start = e->ee_block;
                    uint16_t rawLen = e->ee_len;
                    bool uninit = rawLen > EXTENT_MAX_LEN;
                    uint32_t n = uninit ? (uint32_t)(rawLen - EXTENT_MAX_LEN) : rawLen;
                    if (n == 0) continue;
                    uint64_t phys = e->ee_start_lo | ((uint64_t)e->ee_start_hi << 32);
                    for (uint32_t k = 0; k < n; ++k) {
                        uint64_t idx = (uint64_t)start + k;
                        if (idx < leafs.size())
                            leafs[(size_t)idx] = uninit ? (-((int64_t)phys + 1)) : (int64_t)phys;
                    }
                }
            } else {
                for (uint16_t i = 0; i < h->eh_entries; ++i) {
                    const ExtentIdx* ix = reinterpret_cast<const ExtentIdx*>(nd + 12 + i * 12);
                    uint64_t child = ix->ei_leaf_lo | ((uint64_t)ix->ei_leaf_hi << 32);
                    meta.push_back(child);
                    std::vector<uint8_t> buf(blockSize_);
                    dev.readAt(child * blockSize_, buf.data(), buf.size());
                    walk(buf.data());
                }
            }
        };
        walk(node);
        return 0;
    }

    uint32_t per = blockSize_ / 4;
    uint32_t b12 = rd32(in->i_block + 12 * 4);
    uint32_t b13 = rd32(in->i_block + 13 * 4);
    uint32_t b14 = rd32(in->i_block + 14 * 4);
    for (int i = 0; i < 12; ++i) {
        uint32_t b = rd32(in->i_block + i * 4);
        if (b && i < (int)leafs.size()) leafs[i] = b;
    }
    std::function<void(uint64_t, int, uint64_t)> readInd = [&](uint64_t blk, int level, uint64_t baseIdx) {
        std::vector<uint8_t> buf(blockSize_);
        dev.readAt(blk * blockSize_, buf.data(), buf.size());
        for (uint32_t i = 0; i < per; ++i) {
            uint32_t ptr = rd32(buf.data() + i * 4);
            if (!ptr) continue;
            if (level == 1) {
                uint64_t idx = baseIdx + i;
                if (idx < leafs.size()) leafs[(size_t)idx] = ptr;
            } else {
                meta.push_back(ptr);
                uint64_t span = 1;
                for (int lv = 0; lv < level - 1; ++lv) span *= per;
                readInd(ptr, level - 1, baseIdx + (uint64_t)i * span);
            }
        }
    };
    if (b12) { meta.push_back(b12); readInd(b12, 1, 12); }
    if (b13) { meta.push_back(b13); readInd(b13, 2, 12 + per); }
    if (b14) { meta.push_back(b14); readInd(b14, 3, 12 + per + (uint64_t)per * per); }
    return 0;
}

int Ext4Fs::readBytes(uint32_t ino, uint64_t off, size_t len, std::vector<uint8_t>& out) {
    std::vector<uint8_t> raw;
    readInodeRaw(ino, raw);
    const Inode* in = reinterpret_cast<const Inode*>(raw.data());
    if (in->i_flags & ino::INLINE_DATA_FL) throw Error("inline_data не поддерживается");
    uint64_t size = inodeSizeOf(in);
    if (off >= size) { out.clear(); return 0; }
    uint64_t maxLen = std::min<uint64_t>(len, size - off);
    out.resize((size_t)maxLen);
    std::vector<int64_t> leafs;
    std::vector<uint64_t> meta;
    collectLeafBlocks(ino, raw, leafs, meta);
    uint64_t done = 0;
    while (done < maxLen) {
        uint64_t pos = off + done;
        uint64_t lblk = pos / blockSize_;
        uint32_t inblk = (uint32_t)(pos % blockSize_);
        uint32_t take = (uint32_t)std::min<uint64_t>(maxLen - done, blockSize_ - inblk);
        int64_t v = lblk < leafs.size() ? leafs[(size_t)lblk] : 0;
        if (v > 0)
            dev.readAt((uint64_t)v * blockSize_ + inblk, out.data() + done, take);
        else
            std::memset(out.data() + done, 0, take);
        done += take;
    }
    return 0;
}

std::vector<Entry> Ext4Fs::readDir(uint32_t ino) {
    std::vector<Entry> out;
    std::vector<uint8_t> raw;
    readInodeRaw(ino, raw);
    const Inode* in = reinterpret_cast<const Inode*>(raw.data());
    if ((in->i_mode & mode::IFMT) != mode::IFDIR) throw Error("не каталог");
    if (in->i_flags & ino::INLINE_DATA_FL) throw Error("inline_data не поддерживается");
    if ((in->i_flags & ino::ENCRYPT_FL) || (in->i_flags & ino::EA_INODE_FL))
        throw Error("зашифрованный/специальный объект не поддерживается");

    uint64_t size = inodeSizeOf(in);
    uint64_t nblocks = (size + blockSize_ - 1) / blockSize_;
    if (nblocks > (uint64_t)64ll * 1024 * 1024) throw Error("каталог слишком велик");
    std::vector<int64_t> leafs;
    std::vector<uint64_t> meta;
    collectLeafBlocks(ino, raw, leafs, meta);

    int tailLen = hasMetadataCsum_ ? 12 : 0;
    for (size_t i = 0; i < leafs.size(); ++i) {
        int64_t v = leafs[i];
        if (v <= 0) continue;
        std::vector<uint8_t> buf(blockSize_);
        dev.readAt((uint64_t)v * blockSize_, buf.data(), buf.size());
        uint32_t off = 0;
        while (off + 8 <= blockSize_ && off + 8 <= blockSize_ - (uint32_t)tailLen) {
            const DirEntry* de = reinterpret_cast<const DirEntry*>(buf.data() + off);
            uint16_t r = de->rec_len;
            if (r < 8 || (uint32_t)r > blockSize_ - off) break;
            if (de->inode == 0 && de->file_type == DIR_TAIL_TYPE && de->name_len == 0 && r == 12) break;
            if (de->inode != 0 && de->name_len > 0 && de->name_len <= (uint16_t)(r - 8)) {
                std::string nm(reinterpret_cast<const char*>(buf.data() + off + 8), de->name_len);
                Entry e;
                e.name = std::move(nm);
                e.ino = de->inode;
                e.fileType = de->file_type;
                out.push_back(std::move(e));
            }
            off += r;
        }
    }
    return out;
}

int Ext4Fs::findInDir(uint32_t dirIno, const std::string& name, Entry& out) {
    auto entries = readDir(dirIno);
    for (const auto& e : entries)
        if (e.name == name) { out = e; return 0; }
    return -1;
}

int Ext4Fs::resolve(const std::string& path, FileInfo& out) {    uint32_t ino = ROOT_INO;
    std::vector<std::string> comps = splitPath(path);
    if (comps.empty()) {
        return loadInode(ino, out, nullptr);
    }
    for (size_t i = 0; i < comps.size(); ++i) {
        Entry e;
        if (findInDir(ino, comps[i], e) != 0) throw Error("нет такого пути или файла: /" + path);
        ino = e.ino;
        if (i + 1 == comps.size())
            return loadInode(ino, out, nullptr);
        FileInfo tmp;
        loadInode(ino, tmp, nullptr);
        if (!tmp.isDir()) throw Error("компонент пути — не каталог");
    }
    return -1;
}

void Ext4Fs::freeBlock(uint64_t blk) {
    if (blk == 0) return;
    if (blk < firstDataBlock_ || blk >= blocksCount_)
        throw Error("попытка освободить блок вне ФС: " + std::to_string(blk));
    uint32_t grp = blockGroupOf(blk);
    uint32_t bit = (uint32_t)((blk - firstDataBlock_) % blocksPerGroup_);
    if (grp >= groupCount_) return;
    uint8_t* bm = getBlockBitmap(grp);
    if (testBit(bm, bit)) {
        clearBit(bm, bit);
        cacheDirty(bgBlockBitmap(grp));
        dirtyGroups_.insert(grp);
        setBgFreeBlocks(grp, bgFreeBlocks(grp) + 1);
        bumpFreeBlocks(1);
    }
}

void Ext4Fs::freeInodeBlocks(uint32_t ino, const std::vector<uint8_t>& raw) {
    std::vector<int64_t> leafs;
    std::vector<uint64_t> meta;
    collectLeafBlocks(ino, raw, leafs, meta);
    for (int64_t v : leafs) {
        if (v == 0) continue;
        uint64_t phys = v > 0 ? (uint64_t)v : (uint64_t)(-(v + 1));
        freeBlock(phys);
    }
    for (uint64_t m : meta)
        freeBlock(m);
}

void Ext4Fs::freeInode(uint32_t ino, bool isDir) {
    if (ino <= ROOT_INO) throw Error("отказ удалять системный inode");
    uint32_t grp = (ino - 1) / inodesPerGroup_;
    uint32_t idx = (ino - 1) % inodesPerGroup_;
    uint8_t* ibm = getInodeBitmap(grp);
    if (testBit(ibm, idx)) {
        clearBit(ibm, idx);
        cacheDirty(bgInodeBitmap(grp));
        dirtyGroups_.insert(grp);
        setBgFreeInodes(grp, bgFreeInodes(grp) + 1);
        if (isDir) setBgUsedDirs(grp, bgUsedDirs(grp) - 1);
        bumpFreeInodes(1);
    }
    std::vector<uint8_t> raw(inodeSize_, 0);
    uint32_t t = now32();
    raw[0x14] = (uint8_t)t; raw[0x15] = (uint8_t)(t >> 8);
    raw[0x16] = (uint8_t)(t >> 16); raw[0x17] = (uint8_t)(t >> 24);
    writeInodeRaw(ino, raw);
}

int Ext4Fs::removePath(uint32_t ino, uint32_t parentIno, const std::string& name, bool recursive) {
    if (!rw) throw Error("образ открыт только на чтение — удаление невозможно");
    FileInfo fi;
    std::vector<uint8_t> raw;
    if (loadInode(ino, fi, &raw) != 0) return -1;

    if (fi.isDir()) {
        auto kids = readDir(ino);
        size_t live = 0;
        for (const auto& k : kids)
            if (k.name != "." && k.name != ".." && k.ino != 0) ++live;
        if (live) {
            if (!recursive) throw Error("каталог не пуст — нужен флаг -r");
            for (const auto& k : kids) {
                if (k.name == "." || k.name == ".." || k.ino == 0) continue;
                removePath(k.ino, ino, k.name, true);
            }
        }
    }

    std::vector<uint8_t> praw;
    readInodeRaw(parentIno, praw);
    uint64_t psize = inodeSizeOf(reinterpret_cast<const Inode*>(praw.data()));
    (void)psize;
    std::vector<int64_t> leafs;
    std::vector<uint64_t> meta;
    collectLeafBlocks(parentIno, praw, leafs, meta);

    bool removed = false;
    for (size_t li = 0; li < leafs.size() && !removed; ++li) {
        int64_t v = leafs[li];
        if (v <= 0) continue;
        uint64_t phys = (uint64_t)v;
        uint8_t* block = cacheGet(phys);
        int tailLen = hasMetadataCsum_ ? 12 : 0;
        int prevOff = -1;
        uint32_t off = 0;
        while (off + 8 <= blockSize_ && off + 8 <= blockSize_ - (uint32_t)tailLen) {
            DirEntry* de = reinterpret_cast<DirEntry*>(block + off);
            uint16_t r = de->rec_len;
            if (r < 8 || (uint32_t)r > blockSize_ - off) break;
            if (de->inode == 0 && de->file_type == DIR_TAIL_TYPE && de->name_len == 0 && r == 12) break;
            if (de->inode != 0 && de->name_len == name.size() &&
                std::memcmp(block + off + 8, name.data(), de->name_len) == 0) {
                if (prevOff >= 0) {
                    DirEntry* p = reinterpret_cast<DirEntry*>(block + prevOff);
                    p->rec_len = (uint16_t)(p->rec_len + r);
                } else {
                    de->inode = 0;
                }
                if (hasMetadataCsum_) {
                    DirEntryTail* t = reinterpret_cast<DirEntryTail*>(block + blockSize_ - 12);
                    t->det_checksum = dirTailChecksum(parentIno, block);
                }
                cacheDirty(phys);
                removed = true;
                break;
            }
            prevOff = (int)off;
            off += r;
        }
    }
    if (!removed) throw Error("запись не найдена в каталоге");

    uint32_t t = now32();
    praw[0x0C] = (uint8_t)t; praw[0x0D] = (uint8_t)(t >> 8);
    praw[0x0E] = (uint8_t)(t >> 16); praw[0x0F] = (uint8_t)(t >> 24);
    praw[0x10] = (uint8_t)t; praw[0x11] = (uint8_t)(t >> 8);
    praw[0x12] = (uint8_t)(t >> 16); praw[0x13] = (uint8_t)(t >> 24);
    if (fi.isDir()) {
        uint16_t links = (uint16_t)(praw[0x1A] | (praw[0x1B] << 8));
        if (links > 0) {
            --links;
            praw[0x1A] = (uint8_t)(links & 0xFF);
            praw[0x1B] = (uint8_t)(links >> 8);
        }
    }
    setInodeChecksum(parentIno, praw.data());
    writeInodeRaw(parentIno, praw);

    freeInodeBlocks(ino, raw);
    freeInode(ino, fi.isDir());
    return 0;
}

int Ext4Fs::extractOne(uint32_t ino, const std::wstring& destPath) {
    std::vector<uint8_t> raw;
    readInodeRaw(ino, raw);
    const Inode* in = reinterpret_cast<const Inode*>(raw.data());
    std::vector<uint8_t> content;
    if ((in->i_mode & mode::IFMT) == mode::IFLNK && inodeSizeOf(in) < blockSize_ && !(in->i_flags & ino::EXTENTS_FL)) {
        content.assign(in->i_block, in->i_block + (size_t)inodeSizeOf(in));
    } else {
        readBytes(ino, 0, (size_t)inodeSizeOf(in), content);
    }
    HANDLE f = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        throw Error("не удалось создать файл: " + std::to_string(GetLastError()));
    size_t done = 0;
    while (done < content.size()) {
        DWORD w = 0;
        if (!WriteFile(f, content.data() + done, (DWORD)std::min<size_t>(1u << 20, content.size() - done), &w, nullptr) || w == 0)
            throw Error("ошибка записи файла");
        done += w;
    }
    CloseHandle(f);
    return 0;
}

int Ext4Fs::extractDir(uint32_t ino, const std::wstring& destDir) {
    if (!CreateDirectoryW(destDir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        throw Error("не удалось создать каталог: " + std::to_string(GetLastError()));
    auto kids = readDir(ino);
    for (const auto& k : kids) {
        if (k.name == "." || k.name == ".." || k.ino == 0) continue;
        std::wstring sub = destDir + L"\\" + utf16(k.name);
        if (k.fileType == 2) {
            extractDir(k.ino, sub);
        } else {
            extractOne(k.ino, sub);
        }
    }
    return 0;
}

void Ext4Fs::check(std::vector<std::string>& errors, std::vector<std::string>& warnings) {
    if (sb.s_magic != SUPER_MAGIC) errors.push_back("неверная сигнатура суперблока");
    if (hasMetadataCsum_) {
        if (sb.s_checksum != sbChecksum())
            errors.push_back("неверная контрольная сумма суперблока");
    }
    uint64_t totalFreeBlocks = 0, totalFreeInodes = 0;
    for (uint32_t g = 0; g < groupCount_; ++g) {
        const GroupDesc* grp = gd(g);
        if (hasMetadataCsum_ || hasGdtCsum_) {
            if (grp->bg_checksum != (uint16_t)gdChecksum(g))
                errors.push_back("группа " + std::to_string(g) + ": неверная контрольная сумма дескриптора");
        }
        uint32_t nblk = groupBlocks(g);
        uint8_t* bm = getBlockBitmap(g);
        if (hasMetadataCsum_) {
            uint32_t c = blockBitmapChecksum(g, bm);
            if ((c & 0xFFFF) != grp->bg_block_bitmap_csum_lo)
                errors.push_back("группа " + std::to_string(g) + ": неверная кс блока-битмапа");
        }
        uint32_t used = popcount(bm, nblk);
        uint32_t freeExpected = nblk - used;
        if (freeExpected != bgFreeBlocks(g))
            errors.push_back("группа " + std::to_string(g) + ": свободных блоков " + std::to_string(freeExpected) +
                             " против " + std::to_string(bgFreeBlocks(g)) + " в дескрипторе");
        totalFreeBlocks += bgFreeBlocks(g);

        uint8_t* ib = getInodeBitmap(g);
        if (hasMetadataCsum_) {
            uint32_t c = inodeBitmapChecksum(g, ib);
            if ((c & 0xFFFF) != grp->bg_inode_bitmap_csum_lo)
                errors.push_back("группа " + std::to_string(g) + ": неверная кс inode-битмапа");
        }
        uint32_t inused = popcount(ib, inodesPerGroup_);
        uint32_t infreeExpected = inodesPerGroup_ - inused;
        if (infreeExpected != bgFreeInodes(g))
            errors.push_back("группа " + std::to_string(g) + ": свободных inode " + std::to_string(infreeExpected) +
                             " против " + std::to_string(bgFreeInodes(g)));
        totalFreeInodes += bgFreeInodes(g);
    }
    uint64_t sbFree = (uint64_t)sb.s_free_blocks_count_lo | ((uint64_t)sb.s_free_blocks_count_hi << 32);
    if (totalFreeBlocks != sbFree)
        errors.push_back("свободные блоки по группам (" + std::to_string(totalFreeBlocks) +
                         ") != значения суперблока (" + std::to_string(sbFree) + ")");
    if (totalFreeInodes != (uint64_t)sb.s_free_inodes_count)
        errors.push_back("свободные inode по группам (" + std::to_string(totalFreeInodes) +
                         ") != значения суперблока (" + std::to_string(sb.s_free_inodes_count) + ")");
    if ((sb.s_state & STATE_VALID_FS) == 0)
        warnings.push_back("ФС не была чисто размонтирована");
}

void Ext4Fs::flush() {
    if (!rw) {
        cacheFlush();
        return;
    }
    for (uint32_t grp : dirtyGroups_) {
        uint8_t* bm = getBlockBitmap(grp);
        uint32_t c = blockBitmapChecksum(grp, bm);
        GroupDesc* g = gd(grp);
        g->bg_block_bitmap_csum_lo = (uint16_t)(c & 0xFFFF);
        if (descSize_ >= 64) g->bg_block_bitmap_csum_hi = (uint16_t)(c >> 16);
        uint8_t* ib = getInodeBitmap(grp);
        c = inodeBitmapChecksum(grp, ib);
        g->bg_inode_bitmap_csum_lo = (uint16_t)(c & 0xFFFF);
        if (descSize_ >= 64) g->bg_inode_bitmap_csum_hi = (uint16_t)(c >> 16);
        updateGdChecksum(grp);
        dirtyGdt_ = true;
    }
    dirtyGroups_.clear();
    cacheFlush();
    writeGdt();
    if (dirtySb_) {
        updateSbChecksum();
        dev.writeAt(1024, &sb, sizeof(sb));
        dirtySb_ = false;
    }
    dev.flush();
}

std::string Ext4Fs::volumeName() const {
    char v[16];
    std::memcpy(v, sb.s_volume_name, 16);
    size_t l = 0;
    while (l < 16 && v[l]) ++l;
    return std::string(v, l);
}

uint64_t Ext4Fs::freeBlocks() const {
    return (uint64_t)sb.s_free_blocks_count_lo | ((uint64_t)sb.s_free_blocks_count_hi << 32);
}

uint64_t Ext4Fs::freeInodes() const {
    return sb.s_free_inodes_count;
}

std::vector<std::string> Ext4Fs::featureNotes() const {
    std::vector<std::string> v;
    v.push_back("блок " + std::to_string(blockSize_) + "B, inode " + std::to_string(inodeSize_) + "B");
    v.push_back("объём " + std::to_string(fsBytes() / (1024 * 1024)) + " MiB, групп " + std::to_string(groupCount_));
    v.push_back("свободно блоков " + std::to_string(freeBlocks()) + ", inode " + std::to_string(freeInodes()));
    if (hasMetadataCsum_) v.push_back("metadata_csum");
    if (has64bit_) v.push_back("64bit");
    if (hasExtents_) v.push_back("extents");
    if (hasFlexBg_) v.push_back("flex_bg");
    if (hasDirIndex_) v.push_back("dir_index");
    if ((sb.s_state & STATE_VALID_FS) == 0) v.push_back("(не размонтирована чисто)");
    return v;
}

std::vector<std::string> detectPartitionsText(BlockDevice& dev) {
    std::vector<std::string> out;
    auto parts = detectPartitions(dev);
    char buf[160];
    for (const auto& p : parts) {
        std::snprintf(buf, sizeof(buf), "  [%d] %-12s %14llu B  %s",
                      p.index, p.kind.c_str(), (unsigned long long)p.sizeByte, p.name.c_str());
        out.push_back(buf);
        out.push_back("      type=" + p.type + "  start=" + std::to_string(p.startByte));
    }
    return out;
}

}