#pragma once
#include <cstdint>
#include <cstddef>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ext4.h"

namespace e4t {

class BlockDevice;

struct Entry {
    std::string name;
    uint32_t ino = 0;
    uint8_t  fileType = 0;
};

struct FileInfo {
    uint32_t ino = 0;
    uint16_t mode = 0;
    uint64_t size = 0;
    uint64_t blocks = 0;
    uint64_t uid = 0, gid = 0;
    uint32_t links = 0;
    uint32_t ctime = 0, mtime = 0, atime = 0;
    std::string symlink;
    bool isDir() const;
    bool isReg() const;
    bool isSymlink() const;
    char typeChar() const;
};

class Ext4Fs {
public:
    enum class Mode { RO, RW };

    Ext4Fs(BlockDevice& dev, Mode m);
    ~Ext4Fs();
    void load();
    void flush();

    std::string volumeName() const;
    uint64_t fsBytes() const { return (uint64_t)blockSize_ * blocksCount_; }
    uint32_t blockSize() const { return blockSize_; }
    uint32_t inodeSize() const { return inodeSize_; }
    uint32_t groupCount() const { return groupCount_; }
    uint64_t freeBlocks() const;
    uint64_t freeInodes() const;
    std::vector<std::string> featureNotes() const;

    int resolve(const std::string& path, FileInfo& out);
    int inodeInfo(uint32_t ino, FileInfo& out);
    std::vector<Entry> readDir(uint32_t ino);
    int readBytes(uint32_t ino, uint64_t off, size_t len, std::vector<uint8_t>& out);
    int extractDir(uint32_t ino, const std::wstring& destDir);
    int extractOne(uint32_t ino, const std::wstring& destPath);
    int removePath(uint32_t ino, uint32_t parentIno, const std::string& name, bool recursive);
    void check(std::vector<std::string>& errors, std::vector<std::string>& warnings);

private:
    struct Cache;

    void loadGdt();
    GroupDesc* gd(uint32_t grp);
    const GroupDesc* gd(uint32_t grp) const;
    uint64_t gdOffset(uint32_t grp) const;
    uint32_t gdChecksum(uint32_t grp) const;
    uint32_t groupBlocks(uint32_t grp) const;
    uint32_t blockGroupOf(uint64_t blk) const;

    uint32_t bgBlockBitmap(uint32_t grp) const;
    uint32_t bgInodeBitmap(uint32_t grp) const;
    uint32_t bgInodeTable(uint32_t grp) const;
    uint32_t bgFreeBlocks(uint32_t grp) const;
    uint32_t bgFreeInodes(uint32_t grp) const;
    uint32_t bgUsedDirs(uint32_t grp) const;
    void setBgFreeBlocks(uint32_t grp, uint32_t v);
    void setBgFreeInodes(uint32_t grp, uint32_t v);
    void setBgUsedDirs(uint32_t grp, uint32_t v);
    void bumpFreeBlocks(int delta);
    void bumpFreeInodes(int delta);

    uint32_t sbChecksum() const;
    void updateSbChecksum();
    void updateGdChecksum(uint32_t grp);
    uint32_t blockBitmapChecksum(uint32_t grp, const uint8_t* bm);
    uint32_t inodeBitmapChecksum(uint32_t grp, const uint8_t* bm);
    uint32_t inodeChecksum(uint32_t ino, const uint8_t* raw) const;
    void setInodeChecksum(uint32_t ino, uint8_t* raw) const;
    uint32_t dirTailChecksum(uint32_t dirIno, const uint8_t* blk) const;

    uint8_t* getBlockBitmap(uint32_t grp);
    uint8_t* getInodeBitmap(uint32_t grp);
    uint8_t* cacheGet(uint64_t blk);
    void cacheDirty(uint64_t blk);
    void cacheFlush();
    void writeGdt();

    void readInodeRaw(uint32_t ino, std::vector<uint8_t>& out) const;
    void writeInodeRaw(uint32_t ino, const std::vector<uint8_t>& raw);
    int  loadInode(uint32_t ino, FileInfo& fi, std::vector<uint8_t>* rawOut);
    int  findInDir(uint32_t dirIno, const std::string& name, Entry& out);
    int  collectLeafBlocks(uint32_t ino, const std::vector<uint8_t>& raw,
                           std::vector<int64_t>& leafs, std::vector<uint64_t>& meta) const;
    void freeInodeBlocks(uint32_t ino, const std::vector<uint8_t>& raw);
    void freeBlock(uint64_t blk);
    void freeInode(uint32_t ino, bool isDir);

    BlockDevice& dev;
    Mode mode;
    bool rw;
    SuperBlock sb;
    uint32_t blockSize_;
    uint32_t firstDataBlock_;
    uint32_t blocksPerGroup_;
    uint32_t inodesPerGroup_;
    uint32_t inodeSize_;
    uint32_t descSize_;
    uint32_t groupCount_;
    uint64_t blocksCount_;
    uint64_t inodesCount_;
    uint32_t csumSeed_;
    bool hasExtents_, has64bit_, hasFlexBg_, hasDirIndex_, hasFiletype_, hasMetadataCsum_;
    bool hasGdtCsum_, hasCsumSeed_, hasInlineData_, hasEncrypt_, hasBigalloc_, hasMetaBg_, hasCasefold_;
    bool dirtyGdt_;
    bool dirtySb_;
    std::vector<uint8_t> gdt_;
    std::set<uint32_t> dirtyGroups_;
    std::unique_ptr<Cache> cache_;
};

std::vector<std::string> detectPartitionsText(BlockDevice& dev);

}
