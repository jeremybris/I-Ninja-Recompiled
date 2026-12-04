// Saves of the game's other console versions, read into the Xbox save.
//
// All three versions keep the same thing: three slots of 0x1EC8 bytes, each a "used" word and 0x1EC4 bytes of the
// game's progress, 0x5C58 bytes in all. The Xbox file (save.dat) follows them with an HMAC-SHA1 of those bytes
// under a key of 16 zero bytes, which is what the kernel's signature key is here. The PlayStation 2 file
// (BASLUS-20705cardx) has the same bytes; the GameCube file has them big endian, behind 0x3044 bytes of banner,
// icons and comment. Only the first eight bytes of a slot's progress differ: the options, which the Xbox version
// packs as vibration, one more flag, then the three volumes, and the others as four flags, then the volumes.
//
// A file put in the Import folder beside the console's hard drive folders (Save Data\Import after the installer,
// hdd\Import otherwise) is read at the next start: each used slot in it goes into a free slot of the Xbox save, and
// the file is renamed to <name>.imported. Read: GameCube .gcs, .gci and .sav, PlayStation 2 .max (Action Replay
// Max) and the bare BASLUS-20705cardx file.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/log.h"
#include "kernel/crypto.h"

#include "game/port.h"

namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

constexpr size_t kSlot = 0x1EC8, kSlots = 3, kBody = kSlot * kSlots, kSignature = 20;
constexpr size_t kGameCubeBody = 0x3044;  // in a GameCube save's data, after its banner, icons and comment
constexpr char kSaveFolder[] = "E/UDATA/4e4d000f/80482ECC5634";  // as the game's XCreateSaveGame names "Save Game"

bool ReadFile(const fs::path& path, Bytes& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}

bool WriteFile(const fs::path& path, const void* data, size_t size) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), std::streamsize(size));
    return bool(f);
}

uint32_t Le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

// ---- LZARI, after Haruhiko Okumura's LZARI.C (1989): how an Action Replay Max save is packed -------------------

class Lzari {
public:
    Lzari(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    Bytes Decode(size_t length) {
        for (int sym = kChars; sym >= 1; sym--) {
            int ch = sym - 1;
            char_to_sym_[ch] = sym;
            sym_to_char_[sym] = ch;
            sym_freq_[sym] = 1;
            sym_cum_[sym - 1] = sym_cum_[sym] + sym_freq_[sym];
        }
        for (int i = kWindow; i >= 1; i--) position_cum_[i - 1] = position_cum_[i] + 10000 / (i + 200);
        for (int i = 0; i < 17; i++) value_ = 2 * value_ + Bit();

        std::vector<uint8_t> text(kWindow, ' ');
        int r = kWindow - kLookAhead;
        Bytes out;
        out.reserve(length);
        while (out.size() < length && !(at_ > size_ + 8)) {
            int c = Char();
            if (c < 256) {
                out.push_back(uint8_t(c));
                text[r] = uint8_t(c);
                r = (r + 1) & (kWindow - 1);
            } else {
                int from = (r - Position() - 1) & (kWindow - 1), count = c - 255 + kThreshold;
                for (int k = 0; k < count; k++) {
                    uint8_t b = text[(from + k) & (kWindow - 1)];
                    out.push_back(b);
                    text[r] = b;
                    r = (r + 1) & (kWindow - 1);
                }
            }
        }
        out.resize(length);
        return out;
    }

private:
    static constexpr int kWindow = 4096, kLookAhead = 60, kThreshold = 2, kChars = 256 - kThreshold + kLookAhead;
    static constexpr uint32_t kQ1 = 1u << 15, kQ2 = 2 * kQ1, kQ3 = 3 * kQ1, kQ4 = 4 * kQ1, kMaxCum = kQ1 - 1;

    int Bit() {
        mask_ >>= 1;
        if (!mask_) {
            byte_ = at_ < size_ ? data_[at_] : 0;
            at_++;
            mask_ = 128;
        }
        return (byte_ & mask_) ? 1 : 0;
    }

    void Narrow() {
        for (;;) {
            if (low_ >= kQ2) {
                value_ -= kQ2, low_ -= kQ2, high_ -= kQ2;
            } else if (low_ >= kQ1 && high_ <= kQ3) {
                value_ -= kQ1, low_ -= kQ1, high_ -= kQ1;
            } else if (high_ > kQ2) {
                break;
            }
            low_ += low_, high_ += high_;
            value_ = 2 * value_ + Bit();
        }
    }

    // the first entry of a falling cumulative table that is not above x
    template <size_t N>
    static int Search(const uint32_t (&cum)[N], int last, uint32_t x) {
        int i = 1, j = last;
        while (i < j) {
            int k = (i + j) / 2;
            if (cum[k] > x) i = k + 1;
            else j = k;
        }
        return i;
    }

    int Char() {
        uint32_t range = high_ - low_;
        int sym = Search(sym_cum_, kChars, uint32_t((uint64_t(value_ - low_ + 1) * sym_cum_[0] - 1) / range));
        high_ = low_ + uint32_t(uint64_t(range) * sym_cum_[sym - 1] / sym_cum_[0]);
        low_ += uint32_t(uint64_t(range) * sym_cum_[sym] / sym_cum_[0]);
        Narrow();
        int ch = sym_to_char_[sym];
        if (sym_cum_[0] >= kMaxCum) {
            uint32_t c = 0;
            for (int i = kChars; i > 0; i--) {
                sym_cum_[i] = c;
                c += sym_freq_[i] = (sym_freq_[i] + 1) >> 1;
            }
            sym_cum_[0] = c;
        }
        int i = sym;
        while (sym_freq_[i] == sym_freq_[i - 1]) i--;
        if (i < sym) {
            int ch_i = sym_to_char_[i], ch_sym = sym_to_char_[sym];
            sym_to_char_[i] = ch_sym, sym_to_char_[sym] = ch_i;
            char_to_sym_[ch_i] = sym, char_to_sym_[ch_sym] = i;
        }
        sym_freq_[i]++;
        while (--i >= 0) sym_cum_[i]++;
        return ch;
    }

    int Position() {
        uint32_t range = high_ - low_;
        int position =
            Search(position_cum_, kWindow, uint32_t((uint64_t(value_ - low_ + 1) * position_cum_[0] - 1) / range)) - 1;
        high_ = low_ + uint32_t(uint64_t(range) * position_cum_[position] / position_cum_[0]);
        low_ += uint32_t(uint64_t(range) * position_cum_[position + 1] / position_cum_[0]);
        Narrow();
        return position;
    }

    const uint8_t* data_;
    size_t size_, at_ = 0;
    int byte_ = 0, mask_ = 0;
    uint32_t low_ = 0, high_ = kQ4, value_ = 0;
    int char_to_sym_[kChars] = {}, sym_to_char_[kChars + 1] = {};
    uint32_t sym_freq_[kChars + 1] = {}, sym_cum_[kChars + 1] = {}, position_cum_[kWindow + 1] = {};
};

// the game's file out of an Action Replay Max save: a header, then its files packed as one LZARI stream
bool FromMax(const Bytes& file, Bytes& body) {
    if (file.size() < 0x60 || std::memcmp(file.data(), "Ps2PowerSave", 12)) return false;
    uint32_t count = Le32(&file[0x54]), length = Le32(&file[0x58]);
    if (length > (64u << 20)) return false;
    Bytes files = Lzari(&file[0x5C], file.size() - 0x5C).Decode(length);
    size_t at = 0;
    for (uint32_t i = 0; i < count && at + 36 <= files.size(); i++) {
        uint32_t size = Le32(&files[at]);
        std::string name(reinterpret_cast<const char*>(&files[at + 4]), 32);
        name = name.c_str();
        at += 36;
        if (at + size > files.size()) return false;
        if (name.rfind("BASLUS-20705", 0) == 0 && size >= kBody) {
            body.assign(files.begin() + at, files.begin() + at + kBody);
            return true;
        }
        at = ((at + size + 23) / 16 * 16) - 8;
    }
    return false;
}

void Swap(uint8_t* p, size_t width) { std::reverse(p, p + width); }

// a GameCube slot to little endian, by what each part of it holds
void SlotFromBigEndian(uint8_t* s) {
    auto words = [&](size_t from, size_t to, size_t width) {
        for (size_t at = from; at < to; at += width) Swap(s + at, width);
    };
    words(0x0, 0x4, 4);        // used
    //    0x4 .. 0xC             the options, bytes
    words(0xC, 0x20, 4);       // options, a count, two floats
    //    0x20 .. 0x38           three level names
    words(0x38, 0x1038, 4);    // counters, times and scores
    //    0x1038 .. 0x1438       what has been collected, bit by bit
    for (size_t at = 0x1438; at < 0x1A38; at += 12) words(at + 8, at + 12, 2);  // a level's name and two numbers
    words(0x1A38, 0x1A40, 2);
    //    0x1A40 .. 0x1EC0       the same bits again, as of the last checkpoint
    words(0x1EC0, 0x1EC8, 2);
}

// the Xbox version's options in place of the other versions' (see the top of the file)
void OptionsToXbox(uint8_t* s) {
    uint8_t volumes[3] = {s[8], s[9], s[10]};
    s[4] = 1, s[5] = 1;
    std::memcpy(s + 6, volumes, 3);
    std::memset(s + 9, 0, 3);
    // The place in the level to start from. With the 3 that both a PlayStation 2 and a GameCube save had, this
    // version starts the ninja out at sea, falling; 0 is the beach.
    std::memset(s + 0x100, 0, 4);
}

bool LooksLikeSlots(const uint8_t* body, bool big_endian) {
    for (size_t i = 0; i < kSlots; i++) {
        const uint8_t* s = body + i * kSlot;
        uint32_t used = big_endian ? uint32_t(s[0]) << 24 | s[1] << 16 | s[2] << 8 | s[3] : Le32(s);
        if (used > 1) return false;
        if (used && (s[0x22] != '-' && s[0x2A] != '-' && s[0x32] != '-')) return false;  // a level name, as 10-00
    }
    return true;
}

// the three slots of a save of another version, in the Xbox version's layout; what is empty when it is not one
Bytes ReadForeign(const fs::path& path, std::string& what) {
    Bytes file, body;
    if (!ReadFile(path, file)) return {};
    std::wstring ext = path.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    bool big_endian = false;
    if (FromMax(file, body)) {
        what = "PlayStation 2 (Action Replay Max)";
    } else if (file.size() >= kBody && file.size() <= kBody + 64 && LooksLikeSlots(file.data(), false)) {
        body.assign(file.begin(), file.begin() + kBody);
        what = "PlayStation 2";
    } else {
        // GameCube: the card's 0x40 byte entry for the file, then its data; .gcs and .sav put a header before that
        size_t header = ext == L".gcs" ? 0x110 : ext == L".sav" ? 0x80 : 0;
        if (file.size() < header + 0x40 + kGameCubeBody + kBody || std::memcmp(&file[header], "GNJ", 3)) return {};
        const uint8_t* data = &file[header + 0x40 + kGameCubeBody];
        if (!LooksLikeSlots(data, true)) return {};
        body.assign(data, data + kBody);
        big_endian = true;
        what = "GameCube";
    }
    for (size_t i = 0; i < kSlots; i++) {
        uint8_t* s = body.data() + i * kSlot;
        if (big_endian) SlotFromBigEndian(s);
        if (Le32(s)) OptionsToXbox(s);
    }
    return body;
}

void Sign(Bytes& save) {
    const uint8_t key[16] = {};
    save.resize(kBody + kSignature);
    crypto::Hmac(key, sizeof key, save.data(), kBody, nullptr, 0, save.data() + kBody);
}

// the save's own files, as the game leaves them, when there is no save yet
void WriteMeta(const fs::path& folder) {
    auto text = [](const fs::path& path, const std::wstring& lines) {
        std::error_code ec;
        if (fs::exists(path, ec)) return;
        std::string bytes = "\xFF\xFE";
        bytes.append(reinterpret_cast<const char*>(lines.data()), lines.size() * 2);
        WriteFile(path, bytes.data(), bytes.size());
    };
    text(folder / "SaveMeta.xbx", L"Name=Save Game\r\nNoCopy=1\r\n");
    text(folder.parent_path() / "TitleMeta.xbx", L"TitleName=I-Ninja\r\n");
}

}  // namespace

void ImportSaves(const wchar_t* hdd) {
    fs::path root = hdd, inbox = root / "Import", folder = root / kSaveFolder, target = folder / "save.dat";
    std::error_code ec;
    fs::create_directories(inbox, ec);
    if (fs::path note = inbox / "Put saves here.txt"; !fs::exists(note, ec)) {
        const char text[] =
            "Saves of I-Ninja for the GameCube (.gcs, .gci, .sav) or PlayStation 2 (.max, or the BASLUS-20705cardx file)\r\n"
            "put in this folder are read at the next start of the game, each into a free save slot.\r\n"
            "A file that has been read is renamed to end in .imported.\r\n";
        WriteFile(note, text, sizeof text - 1);
    }
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(inbox, ec)) {
        std::wstring ext = e.path().extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
        if (e.is_regular_file(ec) && ext != L".imported" && ext != L".txt") files.push_back(e.path());
    }
    if (files.empty()) return;
    std::sort(files.begin(), files.end());

    Bytes save;
    if (!ReadFile(target, save) || save.size() != kBody + kSignature) save.assign(kBody + kSignature, 0);
    bool changed = false;
    for (const fs::path& path : files) {
        std::string what, name = path.filename().string();
        Bytes theirs = ReadForeign(path, what);
        if (theirs.empty()) {
            LOGR("Save import: %s is not a save of I-Ninja for the GameCube or PlayStation 2 that can be read",
                 name.c_str());
            continue;
        }
        bool all = true;
        int placed = 0;
        for (size_t i = 0; i < kSlots; i++) {
            const uint8_t* from = theirs.data() + i * kSlot;
            if (!Le32(from)) continue;
            size_t to = 0;
            while (to < kSlots && Le32(save.data() + to * kSlot)) to++;
            if (to == kSlots) {
                all = false;
                break;
            }
            std::memcpy(save.data() + to * kSlot, from, kSlot);
            placed++;
            LOGR("Save import: %s, a %s save, slot %zu into slot %zu", name.c_str(), what.c_str(), i + 1, to + 1);
        }
        changed |= placed > 0;
        if (!all) {
            LOGR("Save import: no free slot for %s; delete a save in the game, then start it again", name.c_str());
            continue;
        }
        fs::path done = path;
        done += L".imported";
        fs::rename(path, done, ec);
    }
    if (!changed) return;

    fs::create_directories(folder, ec);
    // the save as it was, once, in case the import is not wanted
    if (fs::exists(target, ec) && !fs::exists(folder / "save.before-import.dat", ec))
        fs::copy_file(target, folder / "save.before-import.dat", ec);
    Sign(save);
    if (WriteFile(target, save.data(), save.size())) WriteMeta(folder);
    else LOGE("Save import: %s could not be written", target.string().c_str());
}
