#include "blockdev.h"
#include "ext4fs.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace e4t;

namespace {

std::string u8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

void usage() {
    std::printf(
        "ext4lab - разбор и правка ext4 без монтирования\n"
        "пути в образе задаются в стиле Linux (/, разделитель /)\n"
        "\n"
        "  parts    <образ>\n"
        "  info     <образ> [--part N] [--offset байт]\n"
        "  ls       <образ> <путь> [-l] [--part N]\n"
        "  tree     <образ> [путь] [-d глубина] [--part N]\n"
        "  cat      <образ> <путь> [-o файл] [--part N]\n"
        "  get      <образ> <путь> <назначение> [-r] [--part N]\n"
        "  rm       <образ> <путь> [-r] [-y] [--part N]\n"
        "  check    <образ> [--part N]\n"
        "  unsparse <in.img> <out.raw>\n"
        "  sparsify <in.raw> <out.img> [--block 4096]\n"
        "\n"
        "Sparse распознаётся автоматически при чтении. Перед удалением из sparse-\n"
        "образа распакуйте его:  ext4lab unsparse in.img raw.raw\n");
}

struct Opts {
    int part = -1;
    uint64_t offset = 0;
    bool hasOffset = false;
    bool recursive = false;
    bool longFmt = false;
    bool yes = false;
    int depth = 1 << 30;
    std::wstring outFile;
    uint32_t block = 4096;
    std::vector<std::string> pos;
    std::vector<std::wstring> posW;
};

Opts parse(int argc, wchar_t** argv) {
    Opts o;
    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        auto needL = [&](const wchar_t* nm) -> std::wstring {
            if (i + 1 >= argc) throw Error(std::string("не хватает значения для ") + u8(nm));
            return argv[++i];
        };
        if (a == L"-r" || a == L"--recursive") o.recursive = true;
        else if (a == L"-l") o.longFmt = true;
        else if (a == L"-y" || a == L"--yes") o.yes = true;
        else if (a == L"-d" || a == L"--depth") o.depth = _wtoi(needL(L"-d").c_str());
        else if (a == L"-o" || a == L"--out") o.outFile = needL(L"-o");
        else if (a == L"--part") o.part = _wtoi(needL(L"--part").c_str());
        else if (a == L"--offset") { o.offset = _wcstoui64(needL(L"--offset").c_str(), nullptr, 0); o.hasOffset = true; }
        else if (a == L"--block") o.block = (uint32_t)_wtoi(needL(L"--block").c_str());
        else if (!a.empty() && a[0] == L'-' && a != L"-") throw Error("неизвестный параметр: " + u8(a));
        else { o.posW.push_back(a); o.pos.push_back(u8(a)); }
    }
    return o;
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

std::unique_ptr<BlockDevice> openImage(const std::wstring& path, bool rw, const Opts& o) {
    auto base = std::make_unique<FileDevice>(path, rw);
    if (o.part >= 0) {
        auto parts = detectPartitions(*base);
        if (o.part >= (int)parts.size()) throw Error("нет раздела с номером " + std::to_string(o.part));
        uint64_t start = parts[o.part].startByte;
        uint64_t len = parts[o.part].sizeByte;
        if (start + len > base->size()) len = base->size() - start;
        return std::make_unique<OffsetDevice>(std::move(base), start, len);
    }
    if (o.hasOffset) {
        if (o.offset >= base->size()) throw Error("смещение за концом файла");
        return std::make_unique<OffsetDevice>(std::move(base), o.offset, base->size() - o.offset);
    }
    if (SparseDevice::isSparse(*base)) {
        if (rw)
            throw Error("sparse-образ только для чтения: сначала распакуйте: ext4lab unsparse in.img raw.raw");
        return std::make_unique<SparseDevice>(std::move(base));
    }
    return base;
}

std::string modeString(uint16_t mode) {
    char s[11];
    uint16_t t = mode & 0xF000u;
    s[0] = t == 0x4000 ? 'd' : t == 0xA000 ? 'l' : t == 0x2000 ? 'c' : t == 0x6000 ? 'b'
         : t == 0x1000 ? 'p' : t == 0xC000 ? 's' : '-';
    static const char* rwx = "rwxrwxrwx";
    for (int i = 0; i < 9; ++i) s[1 + i] = (mode & (1u << (8 - i))) ? rwx[i] : '-';
    s[10] = 0;
    return s;
}

void lsDir(Ext4Fs& fs, uint32_t ino, bool longFmt) {
    auto es = fs.readDir(ino);
    for (const auto& e : es) {
        if (!longFmt) { std::printf("%s\n", e.name.c_str()); continue; }
        FileInfo fi{};
        bool ok = false;
        try { ok = fs.inodeInfo(e.ino, fi) == 0; } catch (...) {}
        std::printf("%s %9llu %8u %s\n",
                    ok ? modeString(fi.mode).c_str() : "?---------",
                    (unsigned long long)(ok ? fi.size : 0), e.ino, e.name.c_str());
    }
}

void treeDir(Ext4Fs& fs, uint32_t ino, int depth, const std::string& prefix) {
    auto es = fs.readDir(ino);
    for (const auto& e : es) {
        if (e.name == "." || e.name == ".." || e.ino == 0) continue;
        FileInfo fi{};
        bool ok = false;
        try { ok = fs.inodeInfo(e.ino, fi) == 0; } catch (...) {}
        bool isdir = ok && fi.isDir();
        if (isdir)
            std::printf("%s+-- %s/\n", prefix.c_str(), e.name.c_str());
        else
            std::printf("%s+-- %s (%llu)\n", prefix.c_str(), e.name.c_str(),
                        (unsigned long long)(ok ? fi.size : 0));
        if (isdir && depth > 0)
            treeDir(fs, e.ino, depth - 1, prefix + "|   ");
    }
}

void writeSparse(FILE* out, BlockDevice& in, uint32_t bs) {
    uint64_t rawSize = in.size();
    uint64_t totalBlks = (rawSize + bs - 1) / bs;

    struct Run { bool uniform; uint32_t value; uint64_t nblk; };
    std::vector<Run> runs;
    uint32_t curValue = 0;
    bool curUniform = false;
    uint64_t runStart = 0;
    bool started = false;

    auto classify = [&](uint64_t bi, bool& uni) -> uint32_t {
        std::vector<uint8_t> b(bs);
        uint64_t avail = rawSize - bi * bs;
        size_t want = (size_t)std::min<uint64_t>(bs, avail);
        if (want) in.readAt(bi * bs, b.data(), want);
        if (want < bs) std::memset(b.data() + want, 0, bs - want);
        uint32_t v = (uint32_t)(b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24));
        uni = true;
        for (size_t i = 0; i < bs; ++i)
            if (b[i] != (uint8_t)(v >> (8 * (i & 3)))) { uni = false; break; }
        return v;
    };

    for (uint64_t i = 0; i < totalBlks; ++i) {
        bool uni = false;
        uint32_t v = classify(i, uni);
        if (!started) { started = true; curUniform = uni; curValue = v; runStart = i; }
        else if (uni != curUniform || (uni && v != curValue)) {
            runs.push_back(Run{curUniform, curValue, i - runStart});
            runStart = i; curUniform = uni; curValue = v;
        }
    }
    if (started && runStart < totalBlks)
        runs.push_back(Run{curUniform, curValue, totalBlks - runStart});

    uint8_t hdr[28] = {};
    auto put16 = [](uint8_t* p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); };
    auto put32 = [](uint8_t* p, uint32_t v) { for (int k=0;k<4;++k) p[k]=(uint8_t)(v>>(8*k)); };
    put32(hdr + 0, 0xED26FF3Au);
    put16(hdr + 4, 1);
    put16(hdr + 6, 0);
    put16(hdr + 8, 28);
    put16(hdr + 10, 12);
    put32(hdr + 12, bs);
    put32(hdr + 16, (uint32_t)totalBlks);
    put32(hdr + 20, (uint32_t)runs.size());
    put32(hdr + 24, 0);
    fwrite(hdr, 1, 28, out);

    uint64_t cursor = 0;
    for (const auto& r : runs) {
        if (r.uniform) {
            uint8_t ch[16] = {};
            put16(ch + 0, 0xCAC2u);
            put16(ch + 2, 0);
            put32(ch + 4, (uint32_t)r.nblk);
            put32(ch + 8, 16);
            put32(ch + 12, r.value);
            fwrite(ch, 1, 16, out);
        } else {
            uint64_t nbytes = r.nblk * bs;
            uint8_t ch[12] = {};
            put16(ch + 0, 0xCAC1u);
            put16(ch + 2, 0);
            put32(ch + 4, (uint32_t)r.nblk);
            put32(ch + 8, (uint32_t)(12 + nbytes));
            fwrite(ch, 1, 12, out);
            std::vector<uint8_t> buf(1u << 20);
            uint64_t done = 0;
            while (done < nbytes) {
                size_t take = (size_t)std::min<uint64_t>(buf.size(), nbytes - done);
                in.readAt(cursor + done, buf.data(), take);
                fwrite(buf.data(), 1, take, out);
                done += take;
            }
        }
        cursor += r.nblk * bs;
    }
}

int run(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2) { usage(); return 2; }
    std::string cmd = u8(argv[1]);
    Opts o = parse(argc, argv);

    if (cmd == "help" || cmd == "-h" || cmd == "--help") { usage(); return 0; }

    if (cmd == "parts") {
        if (o.posW.empty()) throw Error("нужен образ");
        FileDevice f(o.posW[0], false);
        auto lines = detectPartitionsText(f);
        if (lines.empty()) std::printf("таблица разделов не найдена\n");
        for (auto& l : lines) std::printf("%s\n", l.c_str());
        return 0;
    }

    if (cmd == "unsparse") {
        if (o.posW.size() < 2) throw Error("нужны входной и выходной файлы");
        std::unique_ptr<BlockDevice> src;
        {
            auto probe = std::make_unique<FileDevice>(o.posW[0], false);
            bool sp = SparseDevice::isSparse(*probe);
            if (sp) src = std::make_unique<SparseDevice>(std::move(probe));
            else src = std::move(probe);
        }
        FILE* out = _wfopen(o.posW[1].c_str(), L"wb");
        if (!out) throw Error("не удалось создать выходной файл");
        std::vector<uint8_t> buf(4u << 20);
        uint64_t off = 0, total = src->size();
        while (off < total) {
            size_t take = (size_t)std::min<uint64_t>(buf.size(), total - off);
            src->readAt(off, buf.data(), take);
            if (fwrite(buf.data(), 1, take, out) != take) { fclose(out); throw Error("ошибка записи"); }
            off += take;
        }
        fclose(out);
        std::printf("готово: %llu байт\n", (unsigned long long)total);
        return 0;
    }

    if (cmd == "sparsify") {
        if (o.posW.size() < 2) throw Error("нужны вход и выход");
        std::unique_ptr<BlockDevice> in;
        {
            auto f = std::make_unique<FileDevice>(o.posW[0], false);
            if (SparseDevice::isSparse(*f)) in = std::make_unique<SparseDevice>(std::move(f));
            else in = std::move(f);
        }
        FILE* out = _wfopen(o.posW[1].c_str(), L"wb");
        if (!out) throw Error("не удалось создать выходной файл");
        writeSparse(out, *in, o.block);
        fclose(out);
        std::printf("готово: %llu байт -> sparse\n", (unsigned long long)in->size());
        return 0;
    }

    if (cmd == "info") {
        if (o.posW.empty()) throw Error("нужен образ");
        auto d = openImage(o.posW[0], false, o);
        Ext4Fs fs(*d, Ext4Fs::Mode::RO);
        fs.load();
        std::printf("образ: %s\n", d->name().c_str());
        std::printf("том: %.16s\n", fs.volumeName().c_str());
        for (auto& n : fs.featureNotes()) std::printf("  %s\n", n.c_str());
        return 0;
    }

    if (cmd == "ls") {
        if (o.posW.size() < 2) throw Error("нужны образ и путь");
        auto d = openImage(o.posW[0], false, o);
        Ext4Fs fs(*d, Ext4Fs::Mode::RO);
        fs.load();
        FileInfo fi;
        fs.resolve(o.pos[1], fi);
        if (fi.isDir()) lsDir(fs, fi.ino, o.longFmt);
        else std::printf("%s\n", o.pos[1].c_str());
        return 0;
    }

    if (cmd == "tree") {
        if (o.posW.empty()) throw Error("нужен образ");
        auto d = openImage(o.posW[0], false, o);
        Ext4Fs fs(*d, Ext4Fs::Mode::RO);
        fs.load();
        std::string path = o.pos.size() >= 2 ? o.pos[1] : "/";
        FileInfo fi;
        fs.resolve(path, fi);
        if (!fi.isDir()) { std::printf("%s\n", path.c_str()); return 0; }
        std::printf("%s%s\n", path.c_str(), path.back() == '/' ? "" : "/");
        treeDir(fs, fi.ino, o.depth, "");
        return 0;
    }

    if (cmd == "cat") {
        if (o.posW.size() < 2) throw Error("нужны образ и путь");
        auto d = openImage(o.posW[0], false, o);
        Ext4Fs fs(*d, Ext4Fs::Mode::RO);
        fs.load();
        FileInfo fi;
        fs.resolve(o.pos[1], fi);
        if (fi.isDir()) throw Error("это каталог");
        if (o.outFile.empty()) _setmode(_fileno(stdout), _O_BINARY);
        FILE* f = o.outFile.empty() ? stdout : _wfopen(o.outFile.c_str(), L"wb");
        if (!f) throw Error("не удалось создать файл");
        uint64_t off = 0;
        for (;;) {
            std::vector<uint8_t> chunk;
            fs.readBytes(fi.ino, off, 1u << 20, chunk);
            if (chunk.empty()) break;
            fwrite(chunk.data(), 1, chunk.size(), f);
            off += chunk.size();
            if ((uint64_t)chunk.size() < (1u << 20)) break;
        }
        if (f != stdout) fclose(f);
        return 0;
    }

    if (cmd == "get") {
        if (o.posW.size() < 3) throw Error("нужны образ, путь и назначение");
        auto d = openImage(o.posW[0], false, o);
        Ext4Fs fs(*d, Ext4Fs::Mode::RO);
        fs.load();
        FileInfo fi;
        fs.resolve(o.pos[1], fi);
        if (fi.isDir()) {
            if (!o.recursive) throw Error("это каталог — используйте -r");
            fs.extractDir(fi.ino, o.posW[2]);
        } else {
            fs.extractOne(fi.ino, o.posW[2]);
        }
        std::printf("готово\n");
        return 0;
    }

    if (cmd == "rm") {
        if (o.posW.size() < 2) throw Error("нужны образ и путь");
        if (o.posW[0].rfind(L"\\\\.\\", 0) == 0 && !o.yes)
            throw Error("это физическое устройство — подтвердите флагом -y");
        auto d = openImage(o.posW[0], true, o);
        Ext4Fs fs(*d, Ext4Fs::Mode::RW);
        fs.load();
        std::string path = o.pos[1];
        if (path == "/") throw Error("нельзя удалять корень");
        auto comps = splitPath(path);
        if (comps.empty()) throw Error("пустой путь");
        uint32_t parentIno = ROOT_INO;
        if (comps.size() > 1) {
            std::string parentPath;
            for (size_t i = 0; i + 1 < comps.size(); ++i) {
                parentPath += "/";
                parentPath += comps[i];
            }
            FileInfo pf;
            fs.resolve(parentPath, pf);
            parentIno = pf.ino;
        }
        FileInfo fi;
        fs.resolve(path, fi);
        fs.removePath(fi.ino, parentIno, comps.back(), o.recursive);
        fs.flush();
        std::printf("удалено: %s\n", path.c_str());
        return 0;
    }

    if (cmd == "check") {
        if (o.posW.empty()) throw Error("нужен образ");
        auto d = openImage(o.posW[0], false, o);
        Ext4Fs fs(*d, Ext4Fs::Mode::RO);
        fs.load();
        std::vector<std::string> errs, warns;
        fs.check(errs, warns);
        for (auto& w : warns) std::printf("предупреждение: %s\n", w.c_str());
        if (errs.empty()) std::printf("структура согласована, ошибок нет\n");
        else for (auto& e : errs) std::printf("ОШИБКА: %s\n", e.c_str());
        return errs.empty() ? 0 : 1;
    }

    throw Error("неизвестная команда: " + cmd);
}

}

int main() {
    UINT oldCP = GetConsoleOutputCP();
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!w) return 1;
    int rc = 2;
    try {
        rc = run(n, w);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ошибка: %s\n", e.what());
        rc = 1;
    }
    if (oldCP) SetConsoleOutputCP(oldCP);
    LocalFree(w);
    return rc;
}