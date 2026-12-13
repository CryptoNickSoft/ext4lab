#include "blockdev.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace e4t {

namespace {

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::string winErr(DWORD code) {
    char buf[512] = {};
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code, 0, buf, sizeof(buf), nullptr);
    while (n && (buf[n - 1] == '\r' || buf[n - 1] == '\n')) buf[--n] = '\0';
    return std::string(buf);
}

uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

}

FileDevice::FileDevice(const std::wstring& path, bool readWrite) {
    DWORD access = readWrite ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
    HANDLE h = CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        throw Error("не удалось открыть '" + utf8(path) + "': " + winErr(GetLastError()));
    h_ = (void*)h;
    rw_ = readWrite;
    name_ = utf8(path);
    device_ = (path.size() >= 4 && path.compare(0, 4, L"\\\\.\\") == 0);
    if (device_) {
        size_ = getDeviceLength(h);
        sector_ = 512;
    } else {
        LARGE_INTEGER li;
        if (!GetFileSizeEx(h, &li))
            throw Error("не удалось получить размер: " + winErr(GetLastError()));
        size_ = (uint64_t)li.QuadPart;
    }
}

FileDevice::~FileDevice() {
    if (h_) CloseHandle((HANDLE)h_);
}

uint64_t FileDevice::getDeviceLength(void* h) {
    PARTITION_INFORMATION_EX pie;
    DWORD ret = 0;
    if (DeviceIoControl((HANDLE)h, IOCTL_DISK_GET_PARTITION_INFO_EX, nullptr, 0,
                        &pie, sizeof(pie), &ret, nullptr))
        return (uint64_t)pie.PartitionLength.QuadPart;
    GET_LENGTH_INFORMATION gli;
    if (DeviceIoControl((HANDLE)h, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0,
                        &gli, sizeof(gli), &ret, nullptr))
        return (uint64_t)gli.Length.QuadPart;
    DISK_GEOMETRY_EX geo;
    if (DeviceIoControl((HANDLE)h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0,
                        &geo, sizeof(geo), &ret, nullptr))
        return (uint64_t)geo.DiskSize.QuadPart;
    throw Error("устройство '" + std::string("") + "': не удалось определить размер");
}

void FileDevice::rawRead(uint64_t off, void* buf, size_t len) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    size_t done = 0;
    while (done < len) {
        size_t want = len - done;
        if (want > (64u << 20)) want = (64u << 20);
        DWORD got = 0;
        OVERLAPPED ov = {};
        ov.Offset = (DWORD)(off & 0xFFFFFFFFu);
        ov.OffsetHigh = (DWORD)((off >> 32) & 0xFFFFFFFFu);
        if (!ReadFile((HANDLE)h_, p + done, (DWORD)want, &got, &ov))
            throw Error("ошибка чтения в " + name_ + ": " + winErr(GetLastError()));
        if (got == 0) throw Error("неожиданный конец " + name_);
        done += got;
        off += got;
    }
}

void FileDevice::rawWrite(uint64_t off, const void* buf, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    size_t done = 0;
    while (done < len) {
        size_t want = len - done;
        if (want > (64u << 20)) want = (64u << 20);
        DWORD written = 0;
        OVERLAPPED ov = {};
        ov.Offset = (DWORD)(off & 0xFFFFFFFFu);
        ov.OffsetHigh = (DWORD)((off >> 32) & 0xFFFFFFFFu);
        if (!WriteFile((HANDLE)h_, p + done, (DWORD)want, &written, &ov))
            throw Error("ошибка записи в " + name_ + ": " + winErr(GetLastError()));
        if (written == 0) throw Error("не удалось записать в " + name_);
        done += written;
        off += written;
    }
}

void FileDevice::readDevice(uint64_t off, void* buf, size_t len) {
    if (off + len > size_) throw Error("чтение за границей устройства " + name_);
    uint32_t s = sector_;
    uint64_t a0 = off - (off % s);
    uint64_t end = off + len;
    uint64_t a1 = end + ((s - (end % s)) % s);
    std::vector<uint8_t> tmp((size_t)(a1 - a0));
    if (!tmp.empty()) rawRead(a0, tmp.data(), tmp.size());
    std::memcpy(buf, tmp.data() + (off - a0), len);
}

void FileDevice::writeDevice(uint64_t off, const void* buf, size_t len) {
    if (off + len > size_) throw Error("запись за границей устройства " + name_);
    uint32_t s = sector_;
    uint64_t a0 = off - (off % s);
    uint64_t end = off + len;
    uint64_t a1 = end + ((s - (end % s)) % s);
    std::vector<uint8_t> tmp((size_t)(a1 - a0));
    if (tmp.empty()) return;
    rawRead(a0, tmp.data(), tmp.size());
    std::memcpy(tmp.data() + (off - a0), buf, len);
    rawWrite(a0, tmp.data(), tmp.size());
}

void FileDevice::readAt(uint64_t off, void* buf, size_t len) {
    if (device_)
        readDevice(off, buf, len);
    else
        rawRead(off, buf, len);
}

void FileDevice::writeAt(uint64_t off, const void* buf, size_t len) {
    if (!rw_) throw Error("устройство открыто только на чтение: " + name_);
    if (device_)
        writeDevice(off, buf, len);
    else
        rawWrite(off, buf, len);
}

void FileDevice::flush() {
    if (h_ && !device_)
        FlushFileBuffers((HANDLE)h_);
}

bool SparseDevice::isSparse(BlockDevice& dev) {
    uint8_t hdr[8] = {};
    if (dev.size() < 28) return false;
    dev.readAt(0, hdr, 8);
    return rd32(hdr) == 0xED26FF3Au;
}

SparseDevice::SparseDevice(std::unique_ptr<BlockDevice> inner) : inner_(std::move(inner)) {
    uint8_t hdr[28] = {};
    inner_->readAt(0, hdr, 28);
    if (rd32(hdr) != 0xED26FF3Au)
        throw Error("не sparse-образ: " + inner_->name());
    uint32_t fileHdrSz = rd16(hdr + 8);
    uint32_t chunkHdrSz = rd16(hdr + 10);
    blkSize_ = rd32(hdr + 12);
    uint32_t totalBlks = rd32(hdr + 16);
    uint32_t totalChunks = rd32(hdr + 20);
    if (blkSize_ == 0 || totalBlks == 0) throw Error("пустой sparse-образ " + inner_->name());
    size_ = (uint64_t)totalBlks * blkSize_;
    if (fileHdrSz < 28 || chunkHdrSz < 12) throw Error("битый sparse-заголовок");

    uint64_t pos = fileHdrSz;
    uint64_t startBlk = 0;
    chunks_.reserve(totalChunks);
    std::vector<uint8_t> ch(chunkHdrSz > 12 ? chunkHdrSz : 12);
    for (uint32_t i = 0; i < totalChunks; ++i) {
        inner_->readAt(pos, ch.data(), ch.size() > 12 ? ch.size() : 12);
        uint16_t type = rd16(ch.data());
        uint32_t cs = rd32(ch.data() + 4);
        uint32_t ts = rd32(ch.data() + 8);
        if (ts < chunkHdrSz) throw Error("битый sparse-chunk в " + inner_->name());
        uint64_t dataPos = pos + chunkHdrSz;
        uint64_t cBytes = ts - chunkHdrSz;
        Chunk c{};
        c.type = type;
        c.startBlk = startBlk;
        c.nblk = cs;
        c.dataOff = dataPos;
        if (type == 0xCAC2u) {
            uint8_t f[4] = {};
            inner_->readAt(dataPos, f, 4);
            c.fill = rd32(f);
        } else if (type != 0xCAC1u && type != 0xCAC3u && type != 0xCAC4u) {
            throw Error("неизвестный sparse-chunk 0x" + std::to_string(type) + " в " + inner_->name());
        }
        chunks_.push_back(c);
        pos = dataPos + cBytes;
        startBlk += cs;
    }
}

int SparseDevice::findChunk(uint64_t blk) const {
    int lo = 0, hi = (int)chunks_.size() - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (chunks_[mid].startBlk <= blk) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

void SparseDevice::readAt(uint64_t off, void* buf, size_t len) {
    if (off + len > size_) throw Error("чтение за границей sparse-образа");
    uint8_t* p = static_cast<uint8_t*>(buf);
    uint64_t remain = len;
    uint64_t pos = off;
    while (remain) {
        uint64_t blk = pos / blkSize_;
        int ci = findChunk(blk);
        const Chunk& c = chunks_[ci];
        uint64_t inChunk = (blk - c.startBlk) * blkSize_ + (pos % blkSize_);
        uint64_t avail = (uint64_t)c.nblk * blkSize_ - inChunk;
        if (avail == 0) { ++blk; pos = blk * blkSize_; continue; }
        uint64_t take = (uint64_t)remain < avail ? remain : avail;
        if (c.type == 0xCAC1u) {
            if (take) inner_->readAt(c.dataOff + inChunk, p, take);
        } else if (c.type == 0xCAC2u) {
            uint32_t v = c.fill;
            size_t k = 0;
            while (take >= 4 && k + 4 <= take) {
                p[k + 0] = (uint8_t)v;
                p[k + 1] = (uint8_t)(v >> 8);
                p[k + 2] = (uint8_t)(v >> 16);
                p[k + 3] = (uint8_t)(v >> 24);
                k += 4;
            }
            while (k < take) { p[k] = (uint8_t)(v >> (8 * (k % 4))); ++k; }
        } else {
            std::memset(p, 0, take);
        }
        p += take;
        pos += take;
        remain -= take;
    }
}

void SparseDevice::writeAt(uint64_t off, const void* buf, size_t len) {
    (void)off; (void)buf; (void)len;
    throw Error("sparse-образ доступен только для чтения");
}

namespace {

}

std::vector<PartitionInfo> detectPartitions(BlockDevice& dev) {
    std::vector<PartitionInfo> out;
    if (dev.size() < 1024) return out;
    uint8_t mbr[512] = {};
    dev.readAt(0, mbr, 512);
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) return out;

    uint8_t gpt[512] = {};
    bool isGpt = false;
    if (dev.size() >= 1024) {
        dev.readAt(512, gpt, 512);
        if (std::memcmp(gpt, "EFI PART", 8) == 0) isGpt = true;
    }

    if (isGpt) {
        uint64_t partLba = rd32(gpt + 72) | ((uint64_t)rd32(gpt + 76) << 32);
        uint32_t n = rd32(gpt + 80);
        uint32_t esz = rd32(gpt + 84);
        if (esz < 128) esz = 128;
        std::vector<uint8_t> ent((size_t)n * esz);
        for (uint32_t first = 0; first < n;) {
            uint32_t chunk = n - first;
            dev.readAt(partLba * 512 + (uint64_t)first * esz, ent.data() + (size_t)first * esz, (size_t)chunk * esz);
            break;
        }
        for (uint32_t i = 0; i < n; ++i) {
            const uint8_t* e = ent.data() + (size_t)i * esz;
            bool empty = true;
            for (int b = 0; b < 16; ++b) if (e[b]) { empty = false; break; }
            if (empty) continue;
            uint64_t fl = rd32(e + 32) | ((uint64_t)rd32(e + 36) << 32);
            uint64_t ll = rd32(e + 40) | ((uint64_t)rd32(e + 44) << 32);
            uint16_t name16[36] = {};
            for (int b = 0; b < 36; ++b) name16[b] = (uint16_t)(e[56 + b * 2] | (e[57 + b * 2] << 8));
            std::string nm;
            for (int b = 0; b < 36 && name16[b]; ++b) nm += (char)(name16[b] < 128 ? (char)name16[b] : '?');
            PartitionInfo pi;
            pi.index = (int)out.size();
            pi.startByte = fl * 512;
            pi.sizeByte = (ll - fl + 1) * 512;
            pi.kind = "gpt";
            pi.name = nm;
            char t[40];
            std::snprintf(t, sizeof(t), "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",
                          e[3], e[2], e[1], e[0], e[5], e[4], e[7], e[6], e[8], e[9], e[10], e[11], e[12], e[13], e[14], e[15]);
            pi.type = t;
            out.push_back(pi);
        }
        return out;
    }

    for (int p = 0; p < 4; ++p) {
        const uint8_t* pe = mbr + 446 + p * 16;
        if (pe[4] == 0) continue;
        uint32_t fl = rd32(pe + 8);
        uint32_t cnt = rd32(pe + 12);
        PartitionInfo pi;
        pi.index = (int)out.size();
        pi.startByte = (uint64_t)fl * 512;
        pi.sizeByte = (uint64_t)cnt * 512;
        pi.kind = "mbr";
        pi.type = std::to_string(pe[4]);
        pi.name = "Partition";
        out.push_back(pi);
    }
    return out;
}

void unpackSparse(BlockDevice& in, BlockDevice& out) {
    uint64_t total = in.size();
    std::vector<uint8_t> buf(1u << 20);
    uint64_t off = 0;
    while (off < total) {
        size_t take = (size_t)std::min<uint64_t>(buf.size(), total - off);
        in.readAt(off, buf.data(), take);
        out.writeAt(off, buf.data(), take);
        off += take;
    }
    out.flush();
}

}