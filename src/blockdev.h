#pragma once
#include <cstdint>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace e4t {

class Error : public std::exception {
public:
    explicit Error(std::string m) : msg_(std::move(m)) {}
    const char* what() const noexcept override { return msg_.c_str(); }
private:
    std::string msg_;
};

class BlockDevice {
public:
    virtual ~BlockDevice() = default;
    virtual uint64_t size() const = 0;
    virtual bool writable() const = 0;
    virtual std::string name() const = 0;
    virtual void readAt(uint64_t off, void* buf, size_t len) = 0;
    virtual void writeAt(uint64_t off, const void* buf, size_t len) = 0;
    virtual void flush() = 0;
};

class FileDevice : public BlockDevice {
public:
    FileDevice(const std::wstring& path, bool readWrite);
    ~FileDevice() override;
    uint64_t size() const override { return size_; }
    bool writable() const override { return rw_; }
    std::string name() const override { return name_; }
    void readAt(uint64_t off, void* buf, size_t len) override;
    void writeAt(uint64_t off, const void* buf, size_t len) override;
    void flush() override;

private:
    void rawRead(uint64_t off, void* buf, size_t len);
    void rawWrite(uint64_t off, const void* buf, size_t len);
    void readDevice(uint64_t off, void* buf, size_t len);
    void writeDevice(uint64_t off, const void* buf, size_t len);
    static uint64_t getDeviceLength(void* h);

    void* h_ = nullptr;
    uint64_t size_ = 0;
    bool rw_ = false;
    bool device_ = false;
    uint32_t sector_ = 512;
    std::string name_;
};

class SparseDevice : public BlockDevice {
public:
    SparseDevice(std::unique_ptr<BlockDevice> inner);
    uint64_t size() const override { return size_; }
    bool writable() const override { return false; }
    std::string name() const override { return inner_->name() + " (sparse)"; }
    void readAt(uint64_t off, void* buf, size_t len) override;
    void writeAt(uint64_t off, const void* buf, size_t len) override;
    void flush() override { inner_->flush(); }
    static bool isSparse(BlockDevice& dev);

private:
    struct Chunk {
        uint16_t type;
        uint64_t startBlk;
        uint32_t nblk;
        uint64_t dataOff;
        uint32_t fill;
    };
    int findChunk(uint64_t blk) const;
    std::unique_ptr<BlockDevice> inner_;
    uint64_t size_ = 0;
    uint32_t blkSize_ = 0;
    std::vector<Chunk> chunks_;
};

class OffsetDevice : public BlockDevice {
public:
    OffsetDevice(std::unique_ptr<BlockDevice> inner, uint64_t base, uint64_t len)
        : inner_(std::move(inner)), base_(base), len_(len) {}
    uint64_t size() const override { return len_; }
    bool writable() const override { return inner_->writable(); }
    std::string name() const override { return inner_->name() + "@" + std::to_string(base_); }
    void readAt(uint64_t off, void* buf, size_t len) override { inner_->readAt(off + base_, buf, len); }
    void writeAt(uint64_t off, const void* buf, size_t len) override { inner_->writeAt(off + base_, buf, len); }
    void flush() override { inner_->flush(); }
private:
    std::unique_ptr<BlockDevice> inner_;
    uint64_t base_;
    uint64_t len_;
};

struct PartitionInfo {
    int index;
    uint64_t startByte;
    uint64_t sizeByte;
    std::string kind;      // "gpt"/"mbr"
    std::string name;
    std::string type;
    uint8_t  fsHint;
};

std::vector<PartitionInfo> detectPartitions(BlockDevice& dev);

void unpackSparse(BlockDevice& in, BlockDevice& out);

}