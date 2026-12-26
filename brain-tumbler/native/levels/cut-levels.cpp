/*
 * cut-levels: converts leftover levels from the player's own Psychonauts disc image for the PC game.
 *
 * All three launchers run it. It only reads the disc image, and only adds files to the game folder
 * that it can take away again. docs/cut-content.md describes the formats and the output.
 */
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::string;

namespace {

struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/* --- What can be converted ------------------------------------------------ */

/* One script that a level needs from another PC level. */
struct Borrowed { const char *pack, *script; };

struct Level {
    const char *code;   /* the name it gets in the PC game */
    const char *title, *about;
    const char *path;   /* on the disc */
    const char *base;   /* the PC level whose scripts and sounds it uses */
    std::vector<Borrowed> scripts;
    std::vector<float> start; /* for a level that has no starting point */
};

/* A release that leftover levels can come from. To add one, describe its disc and levels here. */
struct Source {
    const char *serial, *name;
    std::vector<Level> levels;
};

const std::vector<Source> &sources() {
    static const std::vector<Source> list = {
        {"SLUS_211.20", "PS2, US", {
            {"ACTIONLAND", "ActionLand", "A gym for testing Raz's moves. The teleport pads use a new script.",
             "levels/actionland", "ASUP", {}, {-1624, 266, -482}},
            {"ACTIONLAND_NIGHT", "ActionLand at Night", "The same gym with night lighting.",
             "levels/actionland_night", "ASUP", {}, {-1624, 266, -482}},
            {"CMBT", "Combat Test", "Several fighting areas. The teleport pads use a new script.",
             "levels/cmbt", "CABU", {{"ASUP", "global.props.ScriptSpawner"}}, {}},
            {"ASLC", "Early Asylum Room", "A small room. Its marker text doesn't show.",
             "levels/aslc", "CABU", {}, {}},
            {"LOAR", "Early Lungfishopolis Arena", "Scenery only. May crash shortly after loading.",
             "levels/loar", "LOMA", {{"ASCO", "gen_proploader"}}, {123, 255, 996}},
            {"NILA", "Early Nightmares", "The largest one. Scenery only, because most of its scripts are gone.",
             "levels/ni_nightmares/nila", "NIMP", {}, {10776, -248, -15851}},
            {"DEDM", "Bottle Arena", "An empty round arena.", "levels/dedm", "CABU", {}, {0, 300, 0}},
            {"DETE", "Fire Cave", "An empty cave with fire outside.", "levels/dete", "CABU", {}, {0, 1500, 0}},
            {"TEST_CUBEGRAVITY", "Gravity Cube", "A cube with gravity on every side.",
             "levels/test_cubegravity", "CABU", {{"BBA2", "gen_GravityVolume"}}, {}},
            {"TEST_BEVELEDCUBE", "Rounded Gravity Cube", "The same with rounded edges.",
             "levels/test_beveledcube", "CABU", {{"BBA2", "gen_GravityVolume"}}, {}},
            {"MMTEST", "Collision Test", "Has no lights, so it's black.", "levels/mmtest", "CABU", {}, {0, 3600, 0}},
        }},
    };
    return list;
}

/* The game reads scripts as text too, so these need no compiler. */
const char LEVEL_SCRIPT[] = R"lua(function @LEVEL@(Ob)
  if not Ob then
    Ob = CreateObject("LevelScript")
  end
  return Ob
end
)lua";

/* A pad that sends Raz to another pad when they step on it. The levels place these, but their
 * script isn't in the PC game. */
const char TELEPAD_SCRIPT[] = R"lua(function gen_telepad(Ob)
  if not Ob then
    Ob = CreateObject("ScriptBase")
    Ob.targetPad = nil
    Ob.bWaitForExit = 0
  end

  Ob.onBeginLevel = function(self)
    %Ob.Parent.onBeginLevel(self)
    if self.targetPad then
      self:createTimer(100, "TELEPAD")
    end
  end

  Ob.isOnPad = function(self)
    local x, y, z = self:getPosition()
    local px, py, pz = Global.player:getPosition()
    local dx, dy, dz = px - x, py - y, pz - z
    return dx * dx + dz * dz < 150 * 150 and dy > -100 and dy < 300
  end

  Ob.onTimer = function(self, id)
    if id ~= "TELEPAD" then
      %Ob.Parent.onTimer(self, id)
      return
    end
    if not self:isOnPad() then
      self.bWaitForExit = 0
    elseif self.bWaitForExit ~= 1 then
      local target = FindScriptObject(self.targetPad, 1)
      if target then
        -- Do not send Raz straight on from the pad they land on.
        target.bWaitForExit = 1
        Global.player:setPosition(target:getPosition())
      end
    end
  end
  return Ob
end
)lua";

/* --- Small helpers -------------------------------------------------------- */

std::string lower(std::string s) {
    for (char &c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return s;
}


std::string replaced(std::string s, char from, char to) {
    std::replace(s.begin(), s.end(), from, to);
    return s;
}

bool ends_with(const std::string &s, const std::string &end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

/* A stored name without its end mark, in lower case. */
std::string plain(const Bytes &name) { return lower(name.substr(0, name.find('\0'))); }

/* Turns runs of either slash into one '/'. */
std::string slashes(const std::string &path) {
    std::string out;
    for (char c : path) {
        if (c == '\\') c = '/';
        if (c != '/' || out.empty() || out.back() != '/') out += c;
    }
    return out;
}

std::string after_last(const std::string &s, const std::string &mark) {
    size_t at = s.rfind(mark);
    return at == std::string::npos ? s : s.substr(at + mark.size());
}

/* Every system that the game runs on is little-endian, and so are its files. */
template <class T> T get(const char *p) {
    T v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

template <class T> void put(Bytes &out, T v) { out.append(reinterpret_cast<const char *>(&v), sizeof(v)); }

void put32(Bytes &out, uint64_t v) { put<uint32_t>(out, (uint32_t)v); }
void put16(Bytes &out, uint64_t v) { put<uint16_t>(out, (uint16_t)v); }

std::string hex(uint64_t v) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", (unsigned long long)v);
    return text;
}

/* Rounds a half to the even number, whatever the compiler does with std::round. */
long whole(double v) { return std::lrint(v); }

/* --- Disc image ----------------------------------------------------------- */

const uint64_t SECTOR = 2048;

/* The hash that the disc uses in place of a file name. */
uint32_t name_hash(const std::string &path) {
    std::string name = lower(slashes(path));
    uint32_t h = 0;
    for (size_t i = !name.empty() && name[0] == '/'; i < name.size(); i++) {
        h += (uint32_t)(int32_t)(signed char)name[i];
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}

/* Read-only access to the files inside a disc image's RESOURCE.PAK. */
class Disc {
public:
    explicit Disc(const fs::path &path) : file_(path, std::ios::binary) {
        if (!file_) throw Error("the disc image can't be opened");
        file_.seekg(0, std::ios::end);
        size_ = (uint64_t)file_.tellg();
        std::map<std::string, std::pair<uint64_t, uint64_t>> files = root();
        for (const Source &s : sources()) if (files.count(s.serial)) source_ = &s;
        if (!source_) throw Error("this isn't a supported disc. Only the US release of Psychonauts for PS2 (SLUS-21120) works");
        if (!files.count("RESOURCE.PAK")) throw Error("RESOURCE.PAK is missing from the disc image");
        base_ = files["RESOURCE.PAK"].first;
        length_ = files["RESOURCE.PAK"].second;
        Bytes head = at(base_, 12);
        uint32_t count = get<uint32_t>(&head[4]);
        if (get<uint32_t>(&head[0]) != 0xFEFE0003u || count > 1000000) throw Error("RESOURCE.PAK has an unknown layout");
        Bytes table = at(base_ + 12, 12ull * count);
        for (uint32_t i = 0; i < count; i++) {
            const char *p = &table[12ull * i];
            entries_[get<uint32_t>(p)] = {4ull * get<uint32_t>(p + 4), get<uint32_t>(p + 8)};
        }
    }

    const Source &source() const { return *source_; }

    bool has(const std::string &name) const { return entries_.count(name_hash("workps2/" + name)) != 0; }

    Bytes read(const std::string &name) {
        auto found = entries_.find(name_hash("workps2/" + name));
        if (found == entries_.end()) throw Error(name + " is not on the disc");
        if (found->second.first + found->second.second > length_) throw Error(name + " runs past the end of RESOURCE.PAK");
        return at(base_ + found->second.first, found->second.second);
    }

private:
    Bytes at(uint64_t offset, uint64_t size) {
        if (offset > size_ || size > size_ - offset) throw Error("the disc image is cut short");
        Bytes b((size_t)size, '\0');
        file_.clear();
        file_.seekg((std::streamoff)offset);
        if (size && !file_.read(&b[0], (std::streamsize)size)) throw Error("the disc image can't be read");
        return b;
    }

    std::map<std::string, std::pair<uint64_t, uint64_t>> root() {
        if (size_ < 17 * SECTOR) throw Error("this isn't a disc image");
        Bytes volume = at(16 * SECTOR, SECTOR);
        if (volume.compare(1, 5, "CD001") != 0) throw Error("this isn't a disc image. It has to be an .iso file");
        uint32_t size = get<uint32_t>(&volume[166]);
        if (size > (1u << 24)) throw Error("the disc image has an unknown layout");
        Bytes d = at(SECTOR * get<uint32_t>(&volume[158]), size);
        std::map<std::string, std::pair<uint64_t, uint64_t>> files;
        for (size_t o = 0; o + 33 < d.size() && d[o];) {
            size_t length = (uint8_t)d[o + 32];
            if (o + 33 + length > d.size()) break;
            std::string name = d.substr(o + 33, length);
            files[name.substr(0, name.find(';'))] = {SECTOR * get<uint32_t>(&d[o + 2]), get<uint32_t>(&d[o + 10])};
            o += (uint8_t)d[o];
        }
        return files;
    }

    std::ifstream file_;
    uint64_t size_ = 0, base_ = 0, length_ = 0;
    const Source *source_ = nullptr;
    std::unordered_map<uint32_t, std::pair<uint64_t, uint64_t>> entries_;
};

/* --- Models --------------------------------------------------------------- */

/* Reads a PS2 model and writes the PC one, copying whatever is the same in both. */
class Copier {
public:
    explicit Copier(const Bytes &data) : data_(data) {}

    size_t pos = 0;

    const char *skip(uint64_t n) {
        if (n > data_.size() - pos) throw Error("cut short at " + hex(pos));
        const char *p = data_.data() + pos;
        pos += (size_t)n;
        return p;
    }
    Bytes take(uint64_t n) {
        const char *p = skip(n);
        return Bytes(p, (size_t)n);
    }
    template <class T> T one() { return get<T>(skip(sizeof(T))); }
    uint32_t u32() { return one<uint32_t>(); }
    std::string text() {
        Bytes b = take(u32());
        return b.substr(0, b.find('\0'));
    }
    void expect(const char *tag) {
        if (std::memcmp(skip(4), tag, 4) != 0) throw Error(std::string("expected ") + tag + " at " + hex(pos - 4));
    }
    /* Writes everything up to start unchanged, then data in place of start to here. */
    void replace(size_t start, const Bytes &data) {
        out_.append(data_, mark_, start - mark_);
        out_ += data;
        mark_ = pos;
    }
    Bytes finish() {
        pos = data_.size();
        replace(pos, Bytes());
        return std::move(out_);
    }
    Bytes rest() const { return data_.substr(pos); }

private:
    const Bytes &data_;
    Bytes out_;
    size_t mark_ = 0;
};

const uint32_t STRIP = 0x1000000;  /* part flag: one triangle strip */
const uint32_t COLOURED = 0x40;    /* part flag: has a colour for each point */
const uint32_t SKINNED = 0x4;      /* part flag: bends with a skeleton */
const uint32_t SHINY = 0x960000;   /* any of these needs tangents, and so does a reflection */

/* One slot of a graphics batch: a row for every point, or a single row that they all use. */
struct Slot {
    bool filled = false;
    int width = 0;
    std::vector<float> v;
};

using Batch = std::map<uint32_t, Slot>;

float bits(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

/* Decodes one part's graphics packets into batches of positions, normals, colours and UVs. */
std::vector<Batch> packets(const Bytes &data) {
    std::vector<Batch> batches;
    size_t o = 0;
    uint32_t row[4] = {0, 0, 0, 0}, mode = 0, cl = 1, wl = 1;
    while (o + 4 <= data.size()) {
        uint32_t word = get<uint32_t>(&data[o]);
        size_t at = o;
        o += 4;
        uint32_t op = word >> 24 & 0x7F, num = word >> 16 & 0xFF, imm = word & 0xFFFF;
        if ((op & 0x60) == 0x60) {
            uint32_t width = (op >> 2 & 3) + 1, slot = imm & 0x3FF, count = num ? num : 256;
            if (wl > cl) {
                if (cl || !(op & 0x10) || batches.empty()) throw Error("unknown fill packet at " + hex(at));
                Slot s;
                s.filled = true;
                s.width = 4;
                for (uint32_t r : row) s.v.push_back(bits(r));
                batches.back()[slot] = s;
                continue;
            }
            if ((op & 3) == 3) throw Error("unknown packet at " + hex(at));
            size_t size = 4u >> (op & 3), n = (size_t)count * width;
            if (n * size > data.size() - o) throw Error("graphics packet cut short");
            if (slot == 0) {
                batches.emplace_back();
            } else if (batches.empty()) {
                throw Error("graphics data before its header");
            } else {
                Slot s;
                s.width = (int)width;
                s.v.reserve(n);
                bool positive = (imm & 0x4000) != 0;
                for (size_t i = 0; i < n; i++) {
                    const char *p = &data[o + i * size];
                    uint32_t v = size == 4 ? get<uint32_t>(p)
                        : size == 2 ? (positive ? get<uint16_t>(p) : (uint32_t)(int32_t)get<int16_t>(p))
                        : positive ? (uint8_t)*p : (uint32_t)(int32_t)(signed char)*p;
                    uint32_t k = (uint32_t)(i % width);
                    if (mode) v += row[k];
                    if (mode == 2) row[k] = v;
                    s.v.push_back(bits(v)); /* the sums are the bits of floats */
                }
                batches.back()[slot] = std::move(s);
            }
            o += (n * size + 3) / 4 * 4;
        } else if (op == 0x01) {
            cl = imm & 0xFF;
            wl = imm >> 8;
        } else if (op == 0x05) {
            mode = imm & 3;
        } else if (op == 0x30) {
            if (data.size() - o < 16) throw Error("graphics packet cut short");
            for (int k = 0; k < 4; k++) row[k] = get<uint32_t>(&data[o + 4 * k]);
            o += 16;
        } else if (op == 0x20) {
            o += 4;
        } else if (!(op == 0 || op == 2 || op == 3 || op == 4 || op == 6 || op == 7 || op == 0x10 || op == 0x11 ||
                     op == 0x13 || op == 0x14 || op == 0x15 || op == 0x17)) {
            throw Error("unknown packet at " + hex(at));
        }
    }
    return batches;
}

using Vec = std::array<double, 3>;

Vec unit(const Vec &v) {
    double size = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return size != 0 ? Vec{v[0] / size, v[1] / size, v[2] / size} : Vec{0, 0, 0};
}

/* Packs a direction the way the PC game stores it: 11, 11 and 10 bits. */
uint32_t direction(const Vec &v) {
    auto step = [](double a, int scale) { return (uint32_t)(int32_t)whole(std::max(-1.0, std::min(1.0, a)) * scale); };
    return (step(v[0], 1023) & 0x7FF) | (step(v[1], 1023) & 0x7FF) << 11 | (step(v[2], 511) & 0x3FF) << 22;
}

struct Point {
    Vec at, normal;
    std::vector<int> colour;
    std::vector<double> uv;
    bool operator<(const Point &o) const {
        return std::tie(at, normal, colour, uv) < std::tie(o.at, o.normal, o.colour, o.uv);
    }
};

/* The directions in which the first texture's two coordinates grow at each point. */
std::vector<std::pair<Vec, Vec>> tangents(const std::vector<Point> &points, const std::vector<uint32_t> &index, bool strip) {
    std::vector<std::pair<Vec, Vec>> sums(points.size(), {Vec{0, 0, 0}, Vec{0, 0, 0}});
    for (size_t i = 0; i + 2 < index.size(); i += strip ? 1 : 3) {
        uint32_t k[3] = {index[i], index[i + 1], index[i + 2]};
        const Point &a = points[k[0]], &b = points[k[1]], &c = points[k[2]];
        double u1 = b.uv[0] - a.uv[0], v1 = b.uv[1] - a.uv[1], u2 = c.uv[0] - a.uv[0], v2 = c.uv[1] - a.uv[1];
        double area = u1 * v2 - u2 * v1;
        if (k[0] == k[1] || k[1] == k[2] || k[0] == k[2] || area == 0) continue;
        Vec along, across;
        for (int x = 0; x < 3; x++) {
            double e = b.at[x] - a.at[x], f = c.at[x] - a.at[x];
            along[x] = (e * v2 - f * v1) / area;
            across[x] = (f * u1 - e * u2) / area;
        }
        along = unit(along);
        across = unit(across);
        for (uint32_t p : k) {
            for (int x = 0; x < 3; x++) {
                sums[p].first[x] += along[x];
                sums[p].second[x] += across[x];
            }
        }
    }
    for (auto &s : sums) s = {unit(s.first), unit(s.second)};
    return sums;
}

/* One drawn part. Only the vertex data differs between the two versions. */
void part(Copier &r) {
    r.skip(24);
    uint32_t model_flags = r.u32(), flags = r.u32();
    r.skip(5);
    uint8_t blend = r.one<uint8_t>();
    r.skip(16);
    uint32_t textures = r.u32();
    if (textures > 3) throw Error("a part has too many textures");
    r.skip(4 * textures);
    if (flags & 0x20) {
        r.skip(4);
        if (r.u32() != 0xFFFFFFFFu) r.text();
    }
    if (flags & 8) r.skip(4);
    r.skip(4);
    if (flags & 0x20000) r.skip(16);
    bool shiny = r.u32() != 0xFFFFFFFFu;
    shiny = shiny || (flags & SHINY);
    r.skip(12);
    if (flags & 0x40000000) r.skip(12);
    r.skip(16);
    size_t start = r.pos;
    if (flags & SKINNED || blend & 1 || model_flags & 1) throw Error("parts that bend are not supported");
    r.skip(12);
    uint32_t polygons = r.u32(), degenerate = r.u32();
    r.skip(16);
    double origin = r.one<float>();
    std::vector<Batch> batches = packets(r.take(r.u32()));
    bool strip = (flags & STRIP) != 0;
    uint32_t sets = std::max(1u, textures);

    Slot no_colour;
    no_colour.width = 4;
    no_colour.filled = true;
    no_colour.v.assign(4, 32768);
    std::map<Point, uint32_t> known;
    std::vector<Point> points;
    std::vector<uint32_t> index;
    for (const Batch &b : batches) {
        auto found = b.find(2);
        if (found == b.end() || found->second.filled || found->second.width != 3) throw Error("a part has no positions");
        const Slot &position = found->second;
        size_t n = position.v.size() / 3;
        /* Slots 5, 6 and 7 hold one set of texture coordinates each. The PC game wants a set for every
         * texture, and one even for a part with no texture. */
        std::vector<const Slot *> slots;
        for (uint32_t s = 3; s < 5 + sets; s++) {
            auto at = b.find(s > 5 && !b.count(s) ? 5 : s);
            if (s == 4 && at == b.end() && !(flags & COLOURED)) {
                slots.push_back(&no_colour);
                continue;
            }
            if (at == b.end() || at->second.width < (s == 3 ? 3 : s == 4 ? 4 : 2) ||
                (!at->second.filled && at->second.v.size() / at->second.width < n)) {
                throw Error("a part is missing vertex data");
            }
            slots.push_back(&at->second);
        }
        auto value = [&](size_t slot, size_t point, int k) -> double {
            const Slot &s = *slots[slot];
            return s.filled ? s.v[k] : s.v[point * s.width + k];
        };
        /* Batches of a strip repeat the last two points of the batch before. */
        for (size_t i = strip && !index.empty() ? 2 : 0; i < n; i++) {
            Point p;
            for (int k = 0; k < 3; k++) {
                p.at[k] = (double)position.v[3 * i + k] - origin;
                /* 65536 is the packed zero for bytes and each step is 1/128. */
                p.normal[k] = value(0, i, k) - 65537.0;
            }
            for (int k = 0; k < 4; k++) {
                double c = (value(1, i, k) - 32768.0) * 256;
                p.colour.push_back(c > 0 ? (int)whole(std::min(c, 255.0)) : 0);
            }
            for (uint32_t s = 0; s < sets; s++) for (int k = 0; k < 2; k++) p.uv.push_back(value(2 + s, i, k) - 2056.0);
            /* Share points that are the same, as the PC files do. */
            auto added = known.emplace(p, (uint32_t)points.size());
            if (added.second) points.push_back(p);
            index.push_back(added.first->second);
        }
    }
    if (index.size() != (strip ? (uint64_t)polygons + 2 : (uint64_t)polygons * 3)) throw Error("a part has the wrong number of points");
    if (points.size() > 65535) throw Error("a part has too many points");

    Bytes out;
    put32(out, points.size());
    for (const Point &p : points) {
        for (double v : p.at) put<float>(out, (float)v);
        put32(out, direction(p.normal));
    }
    /* The PC game reads colours exactly when this flag is set. */
    put32(out, flags & COLOURED ? 1 : 0);
    if (flags & COLOURED) {
        for (const Point &p : points) for (int k : {2, 1, 0, 3}) out += (char)p.colour[k];
    }
    double scale = 1.0;
    for (const Point &p : points) for (double v : p.uv) scale = std::max(scale, std::fabs(v));
    put32(out, sets);
    put<float>(out, (float)scale);
    for (const Point &p : points) for (double v : p.uv) put<int16_t>(out, (int16_t)whole(v / scale * 32767));
    put32(out, shiny ? 1 : 0);
    if (shiny) {
        std::vector<std::pair<Vec, Vec>> sides = tangents(points, index, strip);
        for (size_t i = 0; i < points.size(); i++) {
            put32(out, direction(sides[i].first));
            put32(out, direction(sides[i].second));
            put32(out, direction(points[i].normal));
        }
    }
    put32(out, polygons);
    put32(out, degenerate);
    for (uint32_t i : index) put16(out, i);
    r.replace(start, out);
}

void light(Copier &r) {
    uint32_t kind = r.u32(), flags = r.u32();
    r.text();
    r.skip(36);
    if (kind == 3) {
        r.skip(12);
    } else if (kind == 4) {
        r.skip(20);
    } else if (kind == 5) {
        r.text();
        r.skip(48);
    }
    if (flags & 0x200) {
        int n = kind == 3 ? 1 : 6;
        std::vector<uint32_t> a, b;
        for (int i = 0; i < n; i++) a.push_back(r.one<uint16_t>());
        for (int i = 0; i < n; i++) b.push_back(r.one<uint16_t>());
        if (kind == 3) r.skip(0x58);
        for (int i = 0; i < n; i++) {
            r.skip(a[i] * (b[i] <= 256 ? 1 : 2));
            r.skip(b[i] * (kind == 3 ? 16 : 6));
        }
    }
}

void check_depth(int depth) {
    if (depth > 128) throw Error("too many nested parts");
}

void joint(Copier &r, int depth = 0) {
    check_depth(depth);
    r.skip(2);
    r.text();
    r.skip(26);
    for (uint32_t n = r.u32(); n; n--) joint(r, depth + 1);
}

void collision(Copier &r) {
    uint32_t count = r.u32();
    r.skip(20ull * count);
    r.skip(12ull * r.u32());
    if (count) {
        r.skip(24);
        r.skip(24ull * r.u32());
        r.skip(4ull * r.u32());
        uint32_t n = r.u32();
        size_t start = r.pos;
        /* Triangle numbers are 3 bytes on the disc and 4 in the PC game. */
        const char *packed = r.skip(3ull * n);
        Bytes out;
        for (uint32_t i = 0; i < n; i++) {
            out.append(packed + 3ull * i, 3);
            out += '\0';
        }
        r.replace(start, out);
    }
    r.skip(24);
}

void mesh(Copier &r, int depth = 0) {
    check_depth(depth);
    r.text();
    r.skip(60);
    for (uint32_t n = r.u32(); n; n--) {
        if (r.text() == "PLANE") {
            r.skip(12);
            r.text();
        }
        r.skip(72);
    }
    uint32_t flags = r.u32();
    if (flags & 1) {
        r.text();
        r.text();
    }
    if (flags & 2) {
        uint8_t n = r.one<uint8_t>();
        if (!n) throw Error("unknown mesh data");
        r.skip(4 * (n - 1));
    }
    for (uint32_t n = r.u32(); n; n--) light(r);
    for (uint32_t n = r.u32(); n; n--) {
        r.text();
        r.skip(4);
        joint(r);
    }
    for (uint32_t n = r.u32(); n; n--) part(r);
    for (uint32_t n = r.u32(); n; n--) {
        if (r.u32()) throw Error("unknown mesh effect");
        r.skip(28);
    }
    if (r.u32()) collision(r);
    for (uint32_t n = r.u32(); n; n--) mesh(r, depth + 1);
}

Bytes script_text(const std::string &value) {
    Bytes out;
    put32(out, value.size() + 1);
    out += value;
    out += '\0';
    return out;
}

struct Model {
    Bytes data;
    std::vector<std::string> textures;
    std::vector<std::pair<std::string, std::string>> objects; /* class and settings */
};

void domain(Copier &r, Model &model, const std::set<std::string> *known, const std::vector<float> &start, int depth = 0) {
    check_depth(depth);
    r.text();
    r.skip(24);
    r.expect("HSEM");
    for (uint32_t n = r.u32(); n; n--) mesh(r);
    r.expect("TADE");
    for (uint32_t n = r.u32(); n; n--) {
        r.skip(4);
        r.skip(r.u32());
    }
    r.expect("PRCS");
    size_t at = r.pos;
    uint32_t count = r.u32();
    if (!start.empty() && !depth) {
        Bytes out;
        put32(out, (uint64_t)count + 1);
        out += script_text("start") + script_text("GEN_dartstart");
        put32(out, 0);
        for (float v : start) put<float>(out, v);
        for (float v : {0.f, 0.f, 0.f, 1.f, 1.f, 1.f}) put<float>(out, v);
        put32(out, 0);
        put32(out, 0xFFFFFFFFu);
        put32(out, 0xFFFFFFFFu);
        r.replace(at, out);
    }
    for (uint32_t n = count; n; n--) {
        r.text();
        at = r.pos;
        std::string kind = r.text();
        /* An object whose script is gone becomes an empty one. */
        if (known && !known->count(lower(kind))) r.replace(at, script_text("dummy"));
        std::string settings = r.u32() ? r.text() : "";
        r.skip(48);
        model.objects.emplace_back(kind, settings);
    }
    r.expect("FRTR");
    for (uint32_t n = r.u32(); n; n--) r.text();
    for (uint32_t n = r.u32(); n; n--) domain(r, model, known, {}, depth + 1);
}

Model convert_model(const Bytes &data, const std::set<std::string> *known = nullptr, const std::vector<float> &start = {}) {
    Copier r(data);
    Model model;
    r.expect("CYSP");
    if (r.u32() != 0x13F) throw Error("unknown model version");
    r.skip(4);
    for (uint32_t n = r.u32(); n; n--) {
        model.textures.push_back(r.text());
        r.skip(2);
    }
    domain(r, model, known, start);
    model.data = r.finish();
    return model;
}

/* --- Textures ------------------------------------------------------------- */

/* Undoes the layout that 8-bit textures have when they are stored as 32-bit graphics memory. */
Bytes unswizzle(const char *pixels, uint32_t w, uint32_t h) {
    size_t size = (size_t)w * h;
    Bytes out(size, '\0');
    for (uint32_t y = 0; y < h; y++) {
        size_t block = (size_t)(y & ~15u) * w, column = (((y & ~3u) >> 1) + (y & 1)) & 7;
        uint32_t swap = ((y + 2) >> 2 & 1) * 4, odd = y >> 1 & 1;
        for (uint32_t x = 0; x < w; x++) {
            size_t from = block + (x & ~15u) * 2 + column * w * 2 + ((x + swap) & 7) * 4 + odd + (x >> 2 & 2);
            if (from >= size) throw Error("a texture has an unknown layout");
            out[(size_t)y * w + x] = pixels[from];
        }
    }
    return out;
}

/* Turns an 8-bit PS2 texture into the uncompressed record that a PC level pack holds. */
Bytes texture_record(const std::string &name, const Bytes &data) {
    if (data.size() < 16 || data.compare(0, 3, "PS2") != 0) throw Error("unknown texture type");
    uint8_t type = (uint8_t)data[3];
    if ((type & 0x7F) != 3 && (type & 0x7F) != 4 && (type & 0x7F) != 0x13 && (type & 0x7F) != 0x14) throw Error("unknown texture type");
    uint32_t w = get<uint32_t>(&data[4]), h = get<uint32_t>(&data[8]), palette = get<uint32_t>(&data[12]);
    if (!w || w > 1024 || !h || h > 1024 || 16ull + (uint64_t)w * h > data.size() || (uint64_t)palette + 1024 > data.size()) {
        throw Error("a texture is cut short");
    }
    char colours[256][4];
    for (uint32_t i = 0; i < 256; i++) {
        /* The palette is stored with two bits of the index swapped, and alpha runs from 0 to 128. */
        const char *c = &data[palette + 4 * ((i & ~0x18u) | (i & 8) << 1 | (i & 16) >> 1)];
        colours[i][0] = c[2];
        colours[i][1] = c[1];
        colours[i][2] = c[0];
        colours[i][3] = (char)std::min(255, (uint8_t)c[3] * 255 / 128);
    }
    Bytes swizzled;
    const char *pixels = &data[16];
    if (type & 0x80) {
        swizzled = unswizzle(pixels, w, h);
        pixels = swizzled.data();
    }
    Bytes picture;
    picture.reserve(4ull * w * h);
    for (size_t i = 0; i < (size_t)w * h; i++) picture.append(colours[(uint8_t)pixels[i]], 4);

    /* Every smaller copy, down to one pixel. */
    Bytes all = picture;
    uint32_t sizes = 1;
    for (uint32_t cw = w, ch = h; cw > 1 || ch > 1; sizes++) {
        uint32_t nw = std::max(1u, cw / 2), nh = std::max(1u, ch / 2);
        size_t right = cw > 1 ? 4 : 0, down = ch > 1 ? 4ull * cw : 0;
        Bytes half(4ull * nw * nh, '\0');
        for (uint32_t y = 0; y < nh; y++) {
            for (uint32_t x = 0; x < nw; x++) {
                size_t a = (size_t)y * (ch / nh) * cw * 4 + (size_t)x * (cw / nw) * 4;
                for (size_t c = 0; c < 4; c++) {
                    auto px = [&](size_t at) { return (uint32_t)(uint8_t)picture[at + c]; };
                    half[4 * ((size_t)y * nw + x) + c] = (char)((px(a) + px(a + right) + px(a + down) + px(a + right + down) + 2) >> 2);
                }
            }
        }
        picture = std::move(half);
        all += picture;
        cw = nw;
        ch = nh;
    }

    Bytes out;
    for (uint32_t v : {0u, 0u, 0u, 1u, 0u}) put32(out, v);
    put<float>(out, -1.0f);
    for (uint32_t v : {0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0x00020000u}) put32(out, v);
    put16(out, name.size() + 1);
    out += name;
    out += '\0';
    for (uint32_t v : {0u, 0u, 0u, 0x20000u, w, h, sizes, 0u, 0u, 0u, 0u}) put32(out, v);
    return out + all;
}

/* --- PC level packs ------------------------------------------------------- */

/* A PC level pack (.ppf), split into its parts. */
struct Pack {
    struct Entry { Bytes name; uint16_t kind; Bytes data; };

    Bytes head, scene;
    std::vector<std::pair<uint16_t, Bytes>> languages;
    std::vector<Bytes> textures;
    std::vector<Entry> models, scripts, files;

    explicit Pack(const Bytes &data) {
        Copier r(data);
        r.expect("PPAK");
        head = r.take(4);
        uint16_t count = r.one<uint16_t>();
        while (count == 0xFFFF) {
            uint16_t language = r.one<uint16_t>();
            languages.emplace_back(language, r.take(r.u32()));
            count = r.one<uint16_t>();
        }
        for (; count; count--) {
            r.expect(" XT1");
            textures.push_back(r.take(r.u32()));
        }
        r.expect("MPAK");
        for (uint16_t n = r.one<uint16_t>(); n; n--) {
            Entry e;
            e.name = r.take(r.one<uint16_t>());
            e.kind = r.one<uint16_t>();
            e.data = r.take(r.u32());
            models.push_back(std::move(e));
        }
        if (r.u32() != 0x0001FCFCu) throw Error("a level pack in the game has an unknown layout");
        for (std::vector<Entry> *group : {&scripts, &files}) {
            for (uint16_t n = r.one<uint16_t>(); n; n--) {
                Entry e;
                e.name = r.take(r.one<uint16_t>());
                e.kind = 0;
                e.data = r.take(r.u32());
                group->push_back(std::move(e));
            }
        }
        scene = r.rest();
    }

    static std::string texture_name(const Bytes &t) {
        if (t.size() < 0x2A) throw Error("a level pack in the game has an unknown texture");
        return plain(t.substr(0x2A, get<uint16_t>(&t[0x28])));
    }

    Bytes write() const {
        if (textures.size() >= 0xFFFF || models.size() > 0xFFFF || scripts.size() > 0xFFFF) throw Error("the level is too large");
        Bytes out = "PPAK" + head;
        for (const auto &l : languages) {
            put16(out, 0xFFFF);
            put16(out, l.first);
            put32(out, l.second.size());
            out += l.second;
        }
        put16(out, textures.size());
        for (const Bytes &t : textures) {
            out += " XT1";
            put32(out, t.size());
            out += t;
        }
        out += "MPAK";
        put16(out, models.size());
        for (const Entry &e : models) {
            put16(out, e.name.size());
            out += e.name;
            put16(out, e.kind);
            put32(out, e.data.size());
            out += e.data;
        }
        put32(out, 0x0001FCFCu);
        for (const std::vector<Entry> *group : {&scripts, &files}) {
            put16(out, group->size());
            for (const Entry &e : *group) {
                put16(out, e.name.size());
                out += e.name;
                put32(out, e.data.size());
                out += e.data;
            }
        }
        return out + scene;
    }
};

using Loader = std::function<const Pack &(const std::string &)>;
using Report = std::function<void(const std::string &)>;

/* The models that an object's settings name, such as "Levels/CA_Campgrounds/Props/sign.plb". */
std::vector<std::string> named_models(const std::string &settings) {
    std::vector<std::string> found;
    auto in_path = [](unsigned char c) { return std::isalnum(c) || (c && std::strchr("_\\/ .-", c)); };
    for (size_t i = 0; i < settings.size();) {
        if (!in_path((unsigned char)settings[i])) {
            i++;
            continue;
        }
        size_t end = i;
        while (end < settings.size() && in_path((unsigned char)settings[end])) end++;
        std::string run = lower(settings.substr(i, end - i));
        size_t last = run.rfind(".plb");
        if (last != std::string::npos && last > 0) {
            run = run.substr(0, last + 4);
            run = run.substr(run.find_first_not_of(' '));
            found.push_back(after_last(slashes(run), "workresource/"));
        }
        i = end;
    }
    return found;
}

Bytes build(Disc &disc, const Level &level, const Loader &load, const Report &report) {
    Pack pack = load(level.base);
    std::string own = "." + lower(level.base);
    pack.scripts.erase(std::remove_if(pack.scripts.begin(), pack.scripts.end(),
                                      [&](const Pack::Entry &e) { return ends_with(plain(e.name), own); }),
                       pack.scripts.end());
    std::set<std::string> have;
    for (const Pack::Entry &e : pack.scripts) have.insert(plain(e.name));
    auto add_script = [&](const std::string &name, const Bytes &data) {
        if (have.insert(lower(name)).second) pack.scripts.push_back({name + '\0', 0, data});
    };
    for (const Borrowed &b : level.scripts) {
        const Pack &from = load(b.pack);
        auto e = std::find_if(from.scripts.begin(), from.scripts.end(),
                              [&](const Pack::Entry &s) { return plain(s.name) == lower(b.script); });
        if (e == from.scripts.end()) throw Error(std::string(b.script) + " is missing from the game");
        add_script(b.script, e->data);
    }
    std::string script = LEVEL_SCRIPT;
    script.replace(script.find("@LEVEL@"), 7, level.code);
    add_script(lower(std::string(level.code, 2)) + "." + level.code, script);
    add_script("gen_telepad", TELEPAD_SCRIPT);
    const Pack &common = load("common");
    for (const Pack::Entry &e : common.scripts) have.insert(plain(e.name));

    Model scene = convert_model(disc.read(std::string(level.path) + ".pl2"), &have, level.start);
    pack.scene = scene.data;
    std::set<std::string> gone;
    for (const auto &o : scene.objects) if (!have.count(lower(o.first))) gone.insert(o.first);
    for (const std::string &kind : gone) report("nothing runs for " + kind + ", its script is not in the PC game");

    std::set<std::string> models;
    for (const Pack::Entry &e : pack.models) models.insert(plain(e.name));
    for (const Pack::Entry &e : common.models) models.insert(plain(e.name));
    for (const auto &o : scene.objects) {
        for (const std::string &name : named_models(o.second)) {
            std::string stored = replaced(name, '/', '\\');
            if (!models.insert(stored).second) continue;
            std::string source = name.substr(0, name.size() - 4) + ".pl2";
            if (!disc.has(source)) {
                report(name + " is not on the disc");
                continue;
            }
            try {
                Model m = convert_model(disc.read(source));
                scene.textures.insert(scene.textures.end(), m.textures.begin(), m.textures.end());
                pack.models.push_back({stored + '\0', 3, m.data});
            } catch (const Error &e) {
                report("skipped " + name + ", " + e.what());
            }
        }
    }

    std::set<std::string> textures;
    for (const Bytes &t : pack.textures) textures.insert(Pack::texture_name(t));
    for (const std::string &t : scene.textures) {
        std::string name = after_last(lower(replaced(t, '\\', '/')), "workresource/");
        name = name.substr(0, name.rfind('.'));
        std::string stored = replaced(name, '/', '\\') + ".dds";
        if (!textures.insert(stored).second) continue;
        if (disc.has(name + ".ps2")) pack.textures.push_back(texture_record(stored, disc.read(name + ".ps2")));
        else report(name + ".ps2 is not on the disc");
    }
    return pack.write();
}

/* --- The game folder ------------------------------------------------------ */

const char LIST_NAME[] = "brain-tumbler-cut-content.txt";

Bytes read_file(const fs::path &path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    if (!f || !s) throw Error("can't read " + path.filename().u8string());
    return s.str();
}

/* A private staging folder keeps unrelated .part files out of cleanup. */
void write_file(const fs::path &path, const Bytes &data) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(data.data(), (std::streamsize)data.size());
    f.close();
    if (!f) throw Error("can't write to the game folder. Check the free space and folder permissions");
}

/* A file's real path, whatever case its name has. */
fs::path find_file(const fs::path &folder, const std::string &name) {
    std::error_code e;
    if (fs::exists(folder / name, e)) return folder / name;
    for (const fs::directory_entry &f : fs::directory_iterator(folder, e)) {
        if (lower(f.path().filename().u8string()) == lower(name)) return f.path();
    }
    return {};
}

/* The game's folder of level packs. It's in a different place on each system. The Mac game reads its files
 * from Contents, and from Contents/Resources if they aren't there. */
fs::path pack_folder(const fs::path &game) {
    for (const char *place : {"WorkResource", "game/WorkResource", "Contents/WorkResource", "Contents/Resources/WorkResource",
                              "Contents/Resources/game/WorkResource", "Contents/MacOS/WorkResource"}) {
        for (const char *name : {"PCLevelPackFiles", "MacLevelPackFiles", "LevelPackFiles"}) {
            fs::path folder = game / place / name;
            if (!find_file(folder, "common.ppf").empty()) return folder;
        }
    }
    throw Error("the game's level files weren't found");
}

/* Check both name and contents before replacing or removing a pack. This detects accidental edits
 * and replacement mods, not malicious changes to both a pack and its local manifest. */
const char LIST_HEADER[] = "Brain Tumbler cut content v1";
std::string record(const std::string &name, const Bytes &data) {
    uint64_t checksum = 14695981039346656037ULL;
    for (unsigned char c : data) checksum = (checksum ^ c) * 1099511628211ULL;
    return name + "\t" + std::to_string(data.size()) + "\t" + hex(checksum);
}

std::vector<std::string> added_files(const fs::path &folder, Bytes *verified = nullptr) {
    std::vector<std::string> names;
    std::ifstream f(folder / LIST_NAME, std::ios::binary);
    std::string line;
    if (!std::getline(f, line) || line != LIST_HEADER) return names;
    std::vector<std::string> records;
    while (std::getline(f, line)) records.push_back(line);
    for (const Source &s : sources()) {
        for (const Level &l : s.levels) {
            for (const char *end : {".ppf", ".apf"}) {
                std::string name = std::string(l.code) + end;
                fs::path path = folder / name;
                if (!fs::is_regular_file(fs::symlink_status(path))) continue;
                const auto prefix = name + "\t" + std::to_string(fs::file_size(path)) + "\t";
                if (std::none_of(records.begin(), records.end(), [&](const std::string &r) { return r.find(prefix) == 0; })) continue;
                std::string expected = record(name, read_file(path));
                if (std::find(records.begin(), records.end(), expected) != records.end()) {
                    names.push_back(name);
                    if (verified) *verified += expected + "\n";
                }
            }
        }
    }
    return names;
}

const char STAGE_NAME[] = "brain-tumbler-cut-content.tmp";

void remove_added(const fs::path &folder) {
    if (fs::exists(folder / STAGE_NAME)) throw Error("Check brain-tumbler-cut-content.tmp before removing levels. A conversion may still be running.");
    for (const std::string &name : added_files(folder)) fs::remove(folder / name);
    fs::remove(folder / LIST_NAME);
}

bool installed(const fs::path &folder, const Level &level, const std::vector<std::string> &names) {
    for (const char *end : {".ppf", ".apf"}) {
        std::string name = std::string(level.code) + end;
        if (std::find(names.begin(), names.end(), name) == names.end() || !fs::exists(folder / name)) return false;
    }
    return true;
}

/* --- Commands. Each line of output is split by tabs, for the launchers to read. ------------ */

void say(std::initializer_list<std::string> words) {
    const char *gap = "";
    for (const std::string &w : words) {
        std::cout << gap << w;
        gap = "\t";
    }
    std::cout << std::endl;
}

void check(const fs::path &image) {
    Disc disc(image);
    for (const Level &l : disc.source().levels) disc.read(std::string(l.path) + ".pl2");
    say({"disc", disc.source().serial, disc.source().name, std::to_string(disc.source().levels.size())});
}

void add(const fs::path &image, const fs::path &game) {
    Disc disc(image);
    fs::path folder = pack_folder(game);
    std::map<std::string, Pack> packs;
    Loader load = [&](const std::string &name) -> const Pack & {
        auto found = packs.find(name);
        if (found == packs.end()) {
            fs::path path = find_file(folder, name + ".ppf");
            if (path.empty()) throw Error(name + ".ppf is missing from the game");
            found = packs.emplace(name, Pack(read_file(path))).first;
        }
        return found->second;
    };

    const std::vector<Level> &levels = disc.source().levels;
    const std::vector<std::string> before = added_files(folder);
    std::vector<std::string> names = before;
    for (const Level &l : levels) {
        for (const char *end : {".ppf", ".apf"}) {
            std::string name = std::string(l.code) + end;
            if (std::find(names.begin(), names.end(), name) != names.end()) continue;
            if (!find_file(folder, name).empty()) throw Error(name + " is already in the game folder, and Brain Tumbler didn't put it there");
            names.push_back(name);
        }
    }
    fs::path stage = folder / STAGE_NAME;
    if (!fs::create_directory(stage)) throw Error("A conversion is running or an earlier one was interrupted. Check brain-tumbler-cut-content.tmp in the level folder.");
    Bytes manifest = std::string(LIST_HEADER) + "\n";
    auto prepare = [&](const std::string &name, const Bytes &data) {
        write_file(stage / name, data);
        manifest += record(name, data) + "\n";
    };
    auto cleanup = [&] {
        std::error_code ignored;
        for (const auto &name : names) fs::remove(stage / name, ignored);
        fs::remove(stage / LIST_NAME, ignored);
        fs::remove(stage, ignored);
    };
    try {
        for (size_t i = 0; i < levels.size(); i++) {
            const Level &l = levels[i];
            say({"converting", std::to_string(i + 1), std::to_string(levels.size()), l.title});
            Bytes pack;
            try {
                pack = build(disc, l, load, [&](const std::string &note) { say({"note", l.code, note}); });
            } catch (const Error &e) {
                throw Error(std::string(l.title) + " couldn't be converted: " + e.what());
            }
            prepare(std::string(l.code) + ".ppf", pack);
            fs::path sounds = find_file(folder, std::string(l.base) + ".apf");
            if (sounds.empty()) throw Error(std::string(l.base) + ".apf is missing from the game");
            prepare(std::string(l.code) + ".apf", read_file(sounds));
        }
        // Keep both records until all renames succeed, so interrupted replacements remain removable.
        Bytes pending = manifest;
        if (added_files(folder, &pending) != before) throw Error("The installed levels changed during conversion. Try again.");
        for (const auto &name : names) {
            if (std::find(before.begin(), before.end(), name) == before.end() && !find_file(folder, name).empty())
                throw Error(name + " appeared during conversion");
        }
        auto publish = [&](const Bytes &text) {
            write_file(stage / LIST_NAME, text);
            fs::rename(stage / LIST_NAME, folder / LIST_NAME);
        };
        publish(pending);
        for (const auto &name : names) fs::rename(stage / name, folder / name);
        if (!before.empty()) publish(manifest);
    } catch (...) {
        cleanup();
        throw;
    }
    cleanup();
    say({"done", std::to_string(levels.size())});
}

/* Which levels are ready to play: tweak name, title and description. */
void list(const fs::path &game) {
    fs::path folder = pack_folder(game);
    const auto names = added_files(folder);
    for (const Source &s : sources()) {
        for (const Level &l : s.levels) {
            if (installed(folder, l, names)) say({"level", lower(l.code), l.title, l.about});
        }
    }
}

int run(const std::vector<fs::path> &args) {
    std::string command = args.empty() ? "" : args[0].u8string();
    try {
        if (command == "check" && args.size() == 2) check(args[1]);
        else if (command == "add" && args.size() == 3) add(args[1], args[2]);
        else if (command == "list" && args.size() == 2) list(args[1]);
        else if (command == "remove" && args.size() == 2) remove_added(pack_folder(args[1]));
        else {
            std::cerr << "Usage: cut-levels check IMAGE\n"
                         "       cut-levels add IMAGE GAME\n"
                         "       cut-levels list GAME\n"
                         "       cut-levels remove GAME\n";
            return 2;
        }
        return 0;
    } catch (const fs::filesystem_error &) {
        say({"error", "The game folder can't be changed. Close Psychonauts, and check that you can change files there."});
    } catch (const std::bad_alloc &) {
        say({"error", "The disc image is damaged, or there isn't enough memory."});
    } catch (const std::exception &e) {
        std::string text = e.what();
        if (text[0] >= 'a' && text[0] <= 'z') text[0] = (char)(text[0] - 32);
        say({"error", text + "."});
    }
    return 1;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    return run(std::vector<fs::path>(argv + 1, argv + argc));
}
