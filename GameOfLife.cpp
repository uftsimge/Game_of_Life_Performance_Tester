#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <Psapi.h>
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#else
#include <cstdio>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

inline constexpr int kPanelWidth = 540;
inline constexpr int kMinCanvasWidth = 140;
inline constexpr int kMinCanvasHeight = 120;
inline constexpr int kMinPerfBoxHeight = 130;
[[nodiscard]] inline const std::array<std::string_view, 9>& builtinPatternNames() noexcept {
    static constexpr std::array<std::string_view, 9> kNames = {
        "glider", "gosper", "eater1", "gun_eater", "rpentomino", "lwss", "blinker", "block", "beacon"
    };
    return kNames;
}

[[nodiscard]] constexpr int maxInt(int a, int b) noexcept {
    return (a > b) ? a : b;
}

[[nodiscard]] constexpr int minInt(int a, int b) noexcept {
    return (a < b) ? a : b;
}

[[nodiscard]] constexpr float maxFloat(float a, float b) noexcept {
    return (a > b) ? a : b;
}

[[nodiscard]] constexpr float minFloat(float a, float b) noexcept {
    return (a < b) ? a : b;
}

[[nodiscard]] constexpr int clampInt(int v, int lo, int hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

[[nodiscard]] constexpr float clampFloat(float v, float lo, float hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// ============================================================
// OZEL ISTISNA SINIFI
// ============================================================
class GameOfLifeException : public std::runtime_error {
public:
    explicit GameOfLifeException(const std::string& message)
        : std::runtime_error(message) {}
};

// ============================================================
// SEFFAFLIK KURALI (Transparent Hash & Equal)
// ============================================================
struct TransparentStringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view sv) const noexcept {
        return std::hash<std::string_view>{}(sv);
    }
    std::size_t operator()(const std::string& s) const noexcept {
        return std::hash<std::string>{}(s);
    }
    std::size_t operator()(const char* s) const noexcept {
        return std::hash<std::string_view>{}(s);
    }
};

// ============================================================
// 1. KURALLAR (Soyut Sinif + Kalitim + Cok Bicimlilik)
// ============================================================
class Rule {
private:
    std::string ruleName_;

protected:
    void setRuleName(std::string name) noexcept { ruleName_ = std::move(name); }

public:
    explicit Rule(std::string name = "rule") : ruleName_(std::move(name)) {}
    virtual ~Rule() = default;

    virtual bool nextState(bool alive, int neighbors) const = 0;

    const std::string& name() const noexcept { return ruleName_; }

    std::array<uint8_t, 18> transitionTable() const {
        std::array<uint8_t, 18> table{};
        for (int alive = 0; alive <= 1; ++alive) {
            for (int n = 0; n <= 8; ++n) {
                const auto idx = static_cast<std::size_t>(alive * 9 + n);
                table[idx] = nextState(alive == 1, n) ? 1 : 0;
            }
        }
        return table;
    }
};

class LifeLikeRule : public Rule {
private:
    std::unordered_set<int> birth_;
    std::unordered_set<int> survive_;

    static std::string buildDefaultName(const std::unordered_set<int>& b,
        const std::unordered_set<int>& s) {
        std::vector<int> bv(b.begin(), b.end());
        std::vector<int> sv(s.begin(), s.end());
        std::ranges::sort(bv);
        std::ranges::sort(sv);
        std::string bStr;
        for (const int x : bv) bStr += std::to_string(x);
        std::string sStr;
        for (const int x : sv) sStr += std::to_string(x);
        return std::format("B{}/S{}", bStr, sStr);
    }

public:
    LifeLikeRule(std::unordered_set<int> birthSet,
        std::unordered_set<int> surviveSet,
        std::string customName = "")
        : Rule(customName.empty() ? buildDefaultName(birthSet, surviveSet) : std::move(customName)),
        birth_(std::move(birthSet)),
        survive_(std::move(surviveSet)) {}

    bool nextState(bool alive, int neighbors) const override {
        const auto& targetSet = alive ? survive_ : birth_;
        return targetSet.contains(neighbors);
    }
};

class ConwayRule : public LifeLikeRule {
public:
    ConwayRule() : LifeLikeRule({ 3 }, { 2, 3 }, "Conway (B3/S23)") {}
};

class HighLifeRule : public LifeLikeRule {
public:
    HighLifeRule() : LifeLikeRule({ 3, 6 }, { 2, 3 }, "HighLife (B36/S23)") {}
};

// ============================================================
// 2. RASTGELE SAYI URETECI (Python LcgRandom ile birebir ayni)
// ============================================================
class LcgRandom {
private:
    static constexpr uint64_t A = 1103515245ULL;
    static constexpr uint64_t C = 12345ULL;
    static constexpr uint64_t MASK = 0x7FFFFFFFULL;
    uint32_t state_;

public:
    explicit LcgRandom(uint32_t seed = 42)
        : state_(static_cast<uint32_t>(seed& MASK)) {}

    uint32_t next() noexcept {
        state_ = static_cast<uint32_t>((static_cast<uint64_t>(state_) * A + C) & MASK);
        return state_ >> 16;
    }
};

// ============================================================
// 3. IZGARA (Kapsulleme: 1 bayt/hucre tek boyutlu dizi + FNV-1a)
// ============================================================
class Grid {
private:
    int width_;
    int height_;
    bool wrap_;
    std::vector<uint8_t> cells_;

    std::size_t indexAt(int row, int col) const noexcept {
        return static_cast<std::size_t>(row) * static_cast<std::size_t>(width_) +
            static_cast<std::size_t>(col);
    }

public:
    Grid(int width, int height, bool wrap = false)
        : width_(width), height_(height), wrap_(wrap),
        cells_(static_cast<std::size_t>(width)* static_cast<std::size_t>(height), 0) {
        if (width <= 0 || height <= 0) {
            throw GameOfLifeException("Genislik ve yukseklik pozitif olmali.");
        }
    }

    int width() const noexcept { return width_; }
    int height() const noexcept { return height_; }
    bool wrap() const noexcept { return wrap_; }
    void setWrap(bool enabled) noexcept { wrap_ = enabled; }

    std::vector<uint8_t>& rawCells() noexcept { return cells_; }
    const std::vector<uint8_t>& rawCells() const noexcept { return cells_; }

    std::size_t bufferBytes() const noexcept {
        return cells_.capacity() * sizeof(uint8_t);
    }

    bool get(int row, int col) const noexcept {
        if (wrap_) {
            const auto r = ((row % height_) + height_) % height_;
            const auto c = ((col % width_) + width_) % width_;
            return cells_[indexAt(r, c)] == 1;
        }
        if (row < 0 || row >= height_ || col < 0 || col >= width_) {
            return false;
        }
        return cells_[indexAt(row, col)] == 1;
    }

    void set(int row, int col, bool alive = true) noexcept {
        if (wrap_) {
            const auto r = ((row % height_) + height_) % height_;
            const auto c = ((col % width_) + width_) % width_;
            cells_[indexAt(r, c)] = alive ? 1 : 0;
            return;
        }
        if (row < 0 || row >= height_ || col < 0 || col >= width_) {
            return;
        }
        cells_[indexAt(row, col)] = alive ? 1 : 0;
    }

    void clear() noexcept {
        std::ranges::fill(cells_, 0);
    }

    void fillRandom(LcgRandom& rng, int densityPercent = 30) noexcept {
        for (uint8_t& cell : cells_) {
            cell = (static_cast<int>(rng.next() % 100U) < densityPercent) ? 1 : 0;
        }
    }

    std::size_t population() const noexcept {
        std::size_t count = 0;
        for (const uint8_t v : cells_) {
            count += v;
        }
        return count;
    }

    std::string boardHashHex() const {
        uint64_t h = 0xcbf29ce484222325ULL;
        for (const uint8_t b : cells_) {
            h ^= static_cast<uint64_t>(b);
            h *= 0x100000001b3ULL;
        }
        return std::format("{:016x}", h);
    }
};

// ============================================================
// 4. OYUN MOTORU (Bilesim: Grid + Rule, GUI'den tamamen izole)
// ============================================================
class GameOfLife {
private:
    Grid grid_;
    std::unique_ptr<Rule> rule_;
    std::array<uint8_t, 18> table_;
    std::vector<uint8_t> nextBuffer_;
    long long generation_{ 0 };

    void evalBoundedCell(int r, int c, const uint8_t* src, uint8_t* dst, const uint8_t* lut) const noexcept {
        const auto w = grid_.width();
        const auto h = grid_.height();
        int n = 0;
        const auto r0 = maxInt(0, r - 1);
        const auto r1 = minInt(h - 1, r + 1);
        const auto c0 = maxInt(0, c - 1);
        const auto c1 = minInt(w - 1, c + 1);
        for (int rr = r0; rr <= r1; ++rr) {
            const auto base = static_cast<std::size_t>(rr) * static_cast<std::size_t>(w);
            for (int cc = c0; cc <= c1; ++cc) {
                n += src[base + static_cast<std::size_t>(cc)];
            }
        }
        const auto idx = static_cast<std::size_t>(r) * static_cast<std::size_t>(w) +
            static_cast<std::size_t>(c);
        const uint8_t alive = src[idx];
        n -= alive;
        dst[idx] = lut[static_cast<std::size_t>(alive) * 9U + static_cast<std::size_t>(n)];
    }

    void stepBounded(const uint8_t* src, uint8_t* dst, const uint8_t* lut) const noexcept {
        const auto w = grid_.width();
        const auto h = grid_.height();
        if (h == 1 || w == 1) {
            for (int r = 0; r < h; ++r) {
                for (int c = 0; c < w; ++c) {
                    evalBoundedCell(r, c, src, dst, lut);
                }
            }
            return;
        }
        for (int c = 0; c < w; ++c) {
            evalBoundedCell(0, c, src, dst, lut);
            evalBoundedCell(h - 1, c, src, dst, lut);
        }
        for (int r = 1; r < h - 1; ++r) {
            const auto uw = static_cast<std::size_t>(w);
            const auto up = static_cast<std::size_t>(r - 1) * uw;
            const auto cur = static_cast<std::size_t>(r) * uw;
            const auto down = static_cast<std::size_t>(r + 1) * uw;

            evalBoundedCell(r, 0, src, dst, lut);
            for (int c = 1; c < w - 1; ++c) {
                const auto uc = static_cast<std::size_t>(c);
                const int n = src[up + uc - 1] + src[up + uc] + src[up + uc + 1]
                    + src[cur + uc - 1] + src[cur + uc + 1]
                    + src[down + uc - 1] + src[down + uc] + src[down + uc + 1];
                dst[cur + uc] = lut[static_cast<std::size_t>(src[cur + uc]) * 9U + static_cast<std::size_t>(n)];
            }
            evalBoundedCell(r, w - 1, src, dst, lut);
        }
    }

    void stepToroidal(const uint8_t* src, uint8_t* dst, const uint8_t* lut) const noexcept {
        const auto w = grid_.width();
        const auto h = grid_.height();
        const auto uw = static_cast<std::size_t>(w);
        for (int r = 0; r < h; ++r) {
            const auto up = static_cast<std::size_t>((r == 0) ? (h - 1) : (r - 1)) * uw;
            const auto cur = static_cast<std::size_t>(r) * uw;
            const auto down = static_cast<std::size_t>((r + 1 == h) ? 0 : (r + 1)) * uw;

            for (int c = 0; c < w; ++c) {
                const auto cl = static_cast<std::size_t>((c == 0) ? (w - 1) : (c - 1));
                const auto uc = static_cast<std::size_t>(c);
                const auto cr = static_cast<std::size_t>((c + 1 == w) ? 0 : (c + 1));
                const int n = src[up + cl] + src[up + uc] + src[up + cr]
                    + src[cur + cl] + src[cur + cr]
                    + src[down + cl] + src[down + uc] + src[down + cr];
                dst[cur + uc] = lut[static_cast<std::size_t>(src[cur + uc]) * 9U + static_cast<std::size_t>(n)];
            }
        }
    }

public:
    explicit GameOfLife(Grid grid, std::unique_ptr<Rule> rule = std::make_unique<ConwayRule>())
        : grid_(std::move(grid)),
        rule_(std::move(rule)),
        table_(rule_->transitionTable()),
        nextBuffer_(grid_.rawCells().size(), 0) {}

    Grid& grid() noexcept { return grid_; }
    const Grid& grid() const noexcept { return grid_; }
    const Rule& rule() const noexcept { return *rule_; }
    long long generation() const noexcept { return generation_; }
    void resetGeneration() noexcept { generation_ = 0; }
    std::size_t population() const noexcept { return grid_.population(); }

    void resizeGrid(int newW, int newH) {
        const auto oldWrap = grid_.wrap();
        grid_ = Grid(newW, newH, oldWrap);
        nextBuffer_.assign(grid_.rawCells().size(), 0);
        generation_ = 0;
    }

    void setRule(std::unique_ptr<Rule> newRule) {
        rule_ = std::move(newRule);
        table_ = rule_->transitionTable();
    }

    void step() noexcept {
        const uint8_t* src = grid_.rawCells().data();
        uint8_t* dst = nextBuffer_.data();
        const uint8_t* lut = table_.data();

        if (!grid_.wrap()) {
            stepBounded(src, dst, lut);
        }
        else {
            stepToroidal(src, dst, lut);
        }

        std::swap(grid_.rawCells(), nextBuffer_);
        ++generation_;
    }

    void run(int generations) noexcept {
        for (int i = 0; i < generations; ++i) {
            step();
        }
    }
};

// ============================================================
// 5. DESEN KUTUPHANESI (Hazir + patterns/ klasoru .cells/.rle)
// ============================================================
struct SavedPatternInfo {
    bool ok = false;
    std::string fullPath;
    std::size_t liveCells = 0;
    std::uintmax_t byteSize = 0;
};

class PatternLibrary {
public:
    using Coord = std::pair<int, int>;
    using PatternMap = std::unordered_map<std::string, std::vector<Coord>, TransparentStringHash, std::equal_to<>>;

    static const PatternMap& patterns() {
        static const PatternMap db = {
            { "blinker",{ { 0,0 },{ 0,1 },{ 0,2 } } },
            { "block",{ { 0,0 },{ 0,1 },{ 1,0 },{ 1,1 } } },
            { "beehive",{ { 0,1 },{ 0,2 },{ 1,0 },{ 1,3 },{ 2,1 },{ 2,2 } } },
            { "toad",{ { 0,1 },{ 0,2 },{ 0,3 },{ 1,0 },{ 1,1 },{ 1,2 } } },
            { "beacon",{ { 0,0 },{ 0,1 },{ 1,0 },{ 2,3 },{ 3,2 },{ 3,3 } } },
            { "glider",{ { 0,1 },{ 1,2 },{ 2,0 },{ 2,1 },{ 2,2 } } },
            { "lwss",{ { 0,1 },{ 0,4 },{ 1,0 },{ 2,0 },{ 2,4 },{ 3,0 },{ 3,1 },{ 3,2 },{ 3,3 } } },
            { "rpentomino",{ { 0,1 },{ 0,2 },{ 1,0 },{ 1,1 },{ 2,1 } } },
            { "eater1",{ { 0,0 },{ 0,1 },{ 1,0 },{ 1,2 },{ 2,2 },{ 3,2 },{ 3,3 } } },
            { "gosper",{
                { 5,1 },{ 5,2 },{ 6,1 },{ 6,2 },
                { 5,11 },{ 6,11 },{ 7,11 },{ 4,12 },{ 8,12 },{ 3,13 },{ 9,13 },{ 3,14 },{ 9,14 },
                { 6,15 },{ 4,16 },{ 8,16 },{ 5,17 },{ 6,17 },{ 7,17 },{ 6,18 },
                { 3,21 },{ 4,21 },{ 5,21 },{ 3,22 },{ 4,22 },{ 5,22 },{ 2,23 },{ 6,23 },
                { 1,25 },{ 2,25 },{ 6,25 },{ 7,25 },
                { 3,35 },{ 4,35 },{ 3,36 },{ 4,36 }
            } },
            { "gun_eater",{
                { 5,1 },{ 5,2 },{ 6,1 },{ 6,2 },
                { 5,11 },{ 6,11 },{ 7,11 },{ 4,12 },{ 8,12 },{ 3,13 },{ 9,13 },{ 3,14 },{ 9,14 },
                { 6,15 },{ 4,16 },{ 8,16 },{ 5,17 },{ 6,17 },{ 7,17 },{ 6,18 },
                { 3,21 },{ 4,21 },{ 5,21 },{ 3,22 },{ 4,22 },{ 5,22 },{ 2,23 },{ 6,23 },
                { 1,25 },{ 2,25 },{ 6,25 },{ 7,25 },
                { 3,35 },{ 4,35 },{ 3,36 },{ 4,36 },
                { 18,32 },{ 18,33 },{ 19,32 },{ 19,34 },{ 20,34 },{ 21,34 },{ 21,35 }
            } }
        };
        return db;
    }

    static void stampCoords(Grid& grid, const std::vector<Coord>& coords, int top, int left) {
        for (const auto& [r, c] : coords) {
            grid.set(top + r, left + c, true);
        }
    }

    static SavedPatternInfo saveCellsFileVerified(const Grid& grid, std::string_view filepath,
        std::string_view displayName = "Custom") {
        SavedPatternInfo info{};
        auto minR = grid.height();
        int maxR = -1;
        auto minC = grid.width();
        int maxC = -1;
        std::size_t liveCount = 0;
        for (int r = 0; r < grid.height(); ++r) {
            for (int c = 0; c < grid.width(); ++c) {
                if (grid.get(r, c)) {
                    ++liveCount;
                    minR = minInt(minR, r);
                    maxR = maxInt(maxR, r);
                    minC = minInt(minC, c);
                    maxC = maxInt(maxC, c);
                }
            }
        }
        if (maxR < minR || liveCount == 0U) return info;

        const fs::path p(filepath);
        if (p.has_parent_path()) fs::create_directories(p.parent_path());

        {
            std::ofstream out(p, std::ios::out | std::ios::trunc);
            if (!out.is_open()) return info;
            out << std::format("!Name: {}\n!Saved from GameOfLife C++ GUI\n", displayName);
            for (int r = minR; r <= maxR; ++r) {
                for (int c = minC; c <= maxC; ++c) {
                    out << (grid.get(r, c) ? 'O' : '.');
                }
                out << '\n';
            }
            out.flush();
            if (!out.good()) return info;
        }

        std::error_code ec;
        if (!fs::exists(p, ec) || ec) return info;
        const auto sz = fs::file_size(p, ec);
        if (ec || sz == 0U) return info;

        info.ok = true;
        info.fullPath = fs::absolute(p, ec).string();
        info.liveCells = liveCount;
        info.byteSize = sz;
        return info;
    }

    static bool saveCellsFile(const Grid& grid, std::string_view filepath, std::string_view displayName = "Custom") {
        return saveCellsFileVerified(grid, filepath, displayName).ok;
    }

    static std::string extractRleBody(std::string_view content) {
        std::string body;
        std::string line;
        std::istringstream iss{ std::string(content) };
        while (std::getline(iss, line)) {
            const auto first = line.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) continue;
            if (line[first] == '#' || line[first] == 'x' || line[first] == 'X') continue;
            body += line.substr(first);
        }
        return body;
    }

    static std::vector<Coord> parseRleContent(std::string_view content) {
        std::vector<Coord> coords;
        const std::string body = extractRleBody(content);
        int r = 0;
        int c = 0;
        int runCount = 0;
        for (const char ch : body) {
            if (ch == '!') break;
            if (std::isdigit(static_cast<unsigned char>(ch))) {
                runCount = runCount * 10 + (ch - '0');
                continue;
            }
            const auto count = (runCount == 0) ? 1 : runCount;
            runCount = 0;
            if (ch == 'b') {
                c += count;
            }
            else if (ch == 'o') {
                for (int i = 0; i < count; ++i, ++c) coords.emplace_back(r, c);
            }
            else if (ch == '$') {
                r += count;
                c = 0;
            }
        }
        return coords;
    }

    static std::vector<Coord> parseCellsContent(std::string_view content) {
        std::vector<Coord> coords;
        std::istringstream iss{ std::string(content) };
        std::string line;
        int r = 0;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] == '!') continue;
            for (int c = 0; c < static_cast<int>(line.size()); ++c) {
                if (line[c] == 'O' || line[c] == 'o' || line[c] == '#') {
                    coords.emplace_back(r, c);
                }
            }
            ++r;
        }
        return coords;
    }

    static std::vector<Coord> parsePatternFile(std::string_view filepath) {
        const fs::path p(filepath);
        std::ifstream file(p);
        if (!file.is_open()) {
            throw GameOfLifeException(std::format("Desen dosyasi acilamadi: {}", p.string()));
        }
        std::stringstream buffer;
        buffer << file.rdbuf();
        const std::string content = buffer.str();

        std::string ext = p.extension().string();
        std::ranges::transform(ext, ext.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (ext == ".rle") return parseRleContent(content);
        return parseCellsContent(content);
    }

    static bool loadPatternFile(Grid& grid, std::string_view filepath, int offsetRow = -1, int offsetCol = -1) {
        std::vector<Coord> coords;
        try {
            coords = parsePatternFile(filepath);
        }
        catch (...) {
            return false;
        }
        if (coords.empty()) return true;

        int maxR = 0;
        int maxC = 0;
        for (const auto& [r, c] : coords) {
            maxR = maxInt(maxR, r);
            maxC = maxInt(maxC, c);
        }
        const auto ph = maxR + 1;
        const auto pw = maxC + 1;
        const auto startR = (offsetRow < 0) ? maxInt(0, (grid.height() - ph) / 2) : offsetRow;
        const auto startC = (offsetCol < 0) ? maxInt(0, (grid.width() - pw) / 2) : offsetCol;
        stampCoords(grid, coords, startR, startC);
        return true;
    }
};

// ============================================================
// 6. OS SEVIYESI BELLEK, CPU VE IZOLE ALT SUREC WORKER'LARI
// ============================================================
struct WorkerSimInput {
    double initS = 0.0;
    double simS = 0.0;
    double cpuS = 0.0;
    double baseMem = 0.0;
    int width = 0;
    int height = 0;
    int generations = 0;
};

double peakMemoryMB() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
    }
    return 0.0;
#else
    struct rusage usage {};
    getrusage(RUSAGE_SELF, &usage);
    return static_cast<double>(usage.ru_maxrss) / 1024.0;
#endif
}

double processCpuSeconds() {
#ifdef _WIN32
    FILETIME createTime{};
    FILETIME exitTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    if (GetProcessTimes(GetCurrentProcess(), &createTime, &exitTime, &kernelTime, &userTime)) {
        auto toUint64 = [](const FILETIME& ft) -> uint64_t {
            return (static_cast<uint64_t>(ft.dwHighDateTime) << 32U) | ft.dwLowDateTime;
            };
        return static_cast<double>(toUint64(kernelTime) + toUint64(userTime)) * 1e-7;
    }
    return 0.0;
#else
    struct rusage usage {};
    getrusage(RUSAGE_SELF, &usage);
    return (static_cast<double>(usage.ru_utime.tv_sec) + static_cast<double>(usage.ru_utime.tv_usec) * 1e-6) +
        (static_cast<double>(usage.ru_stime.tv_sec) + static_cast<double>(usage.ru_stime.tv_usec) * 1e-6);
#endif
}

void runSelfTests() {
    auto require = [](bool cond, std::string_view msg) {
        if (!cond) throw GameOfLifeException(std::format("TEST HATASI: {}", msg));
        };
    LcgRandom rng(42);
    constexpr std::array<uint32_t, 5> expectedLcg = { 19081U, 17033U, 15269U, 25461U, 13856U };
    for (const uint32_t expVal : expectedLcg) {
        require(rng.next() == expVal, "LcgRandom(42) dizisi uyusmuyor!");
    }
    Grid checkGrid(100, 100, false);
    LcgRandom checkRng(42);
    checkGrid.fillRandom(checkRng, 30);
    GameOfLife checkGame(std::move(checkGrid));
    checkGame.run(100);
    require(checkGame.population() == 764U,
        std::format("100x100 dogrulama sonucu 764 olmali, bulunan: {}", checkGame.population()));
    require(checkGame.grid().boardHashHex() == "9d6068000796f43f",
        std::format("100x100 tahta hash uyusmuyor: {}", checkGame.grid().boardHashHex()));
    std::cout << "[OK] Dogrulama gecti (LCG + pop=764 + hash=9d6068000796f43f).\n";
}

void printWorkerCsvLine(const WorkerSimInput& in, const GameOfLife& game) {
    const double cpuPct = (in.simS > 0.0) ? (100.0 * in.cpuS / in.simS) : 0.0;
    const double totalCellSteps = static_cast<double>(in.width) *
        static_cast<double>(in.height) *
        static_cast<double>(in.generations);
    const double nsPerCell = (totalCellSteps > 0.0) ? (in.simS / totalCellSteps * 1e9) : 0.0;
    const double gridKb = static_cast<double>(game.grid().bufferBytes()) / 1024.0;

    std::cout << std::format("{:.9f},{:.9f},{:.9f},{:.9f},{:.9f},{:.9f},{:.9f},{:.9f},{},{}\n",
        in.initS, in.simS, in.cpuS, cpuPct, nsPerCell,
        in.baseMem, peakMemoryMB(), gridKb,
        game.population(), game.grid().boardHashHex());
}

int runWorkerRandom(int size, int generations, uint32_t seed, int density) {
    const double baseMem = peakMemoryMB();
    const auto t0 = std::chrono::steady_clock::now();
    Grid grid(size, size, false);
    LcgRandom rng(seed);
    grid.fillRandom(rng, density);
    GameOfLife game(std::move(grid), std::make_unique<ConwayRule>());
    const double initS = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    const auto w0 = std::chrono::steady_clock::now();
    const double c0 = processCpuSeconds();
    game.run(generations);
    const double simS = std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count();
    const double cpuS = processCpuSeconds() - c0;

    printWorkerCsvLine({ initS, simS, cpuS, baseMem, size, size, generations }, game);
    return 0;
}

int runWorkerPattern(std::string_view filepath, int width, int height, int generations, bool wrap) {
    const double baseMem = peakMemoryMB();
    const auto t0 = std::chrono::steady_clock::now();
    Grid grid(width, height, wrap);
    if (!PatternLibrary::loadPatternFile(grid, filepath, -1, -1)) {
        std::cerr << std::format("Desen dosyasi yuklenemedi: {}\n", filepath);
        return 2;
    }
    GameOfLife game(std::move(grid), std::make_unique<ConwayRule>());
    const double initS = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    const auto w0 = std::chrono::steady_clock::now();
    const double c0 = processCpuSeconds();
    game.run(generations);
    const double simS = std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count();
    const double cpuS = processCpuSeconds() - c0;

    printWorkerCsvLine({ initS, simS, cpuS, baseMem, width, height, generations }, game);
    return 0;
}

#ifdef _WIN32
std::wstring toWide(std::string_view s) {
    if (s.empty()) return {};
    const auto sz = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring res(static_cast<std::size_t>(sz), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), res.data(), sz);
    return res;
}

std::string toUtf8(std::wstring_view ws) {
    if (ws.empty()) return {};
    const auto sz = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    std::string res(static_cast<std::size_t>(sz), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), res.data(), sz, nullptr, nullptr);
    return res;
}


struct CurrentBoardBenchConfig {
    int width = 100;
    int height = 80;
    int generations = 50;
    bool wrap = false;
    int runs = 3;
};

struct WorkerSample {
    double simS = 0.0;
    double nsPerCell = 0.0;
    double peakMemMb = 0.0;
    std::size_t population = 0;
    std::string hashHex;
};

double extractJsonNumber(std::string_view jsonStr, std::string_view key) {
    const std::string needle = std::format("\"{}\":", key);
    const auto pos = jsonStr.find(needle);
    if (pos == std::string_view::npos) return 0.0;
    auto start = pos + needle.size();
    while (start < jsonStr.size() && (jsonStr[start] == ' ' || jsonStr[start] == '\t')) ++start;
    std::size_t end = start;
    while (end < jsonStr.size() &&
        (std::isdigit(static_cast<unsigned char>(jsonStr[end])) ||
            jsonStr[end] == '.' || jsonStr[end] == '-' || jsonStr[end] == '+' ||
            jsonStr[end] == 'e' || jsonStr[end] == 'E')) {
        ++end;
    }
    if (end == start) return 0.0;
    return std::stod(std::string(jsonStr.substr(start, end - start)));
}

std::string extractJsonString(std::string_view jsonStr, std::string_view key) {
    const std::string needle = std::format("\"{}\":", key);
    const auto pos = jsonStr.find(needle);
    if (pos == std::string_view::npos) return {};
    const auto q1 = jsonStr.find('"', pos + needle.size());
    if (q1 == std::string_view::npos) return {};
    const auto q2 = jsonStr.find('"', q1 + 1);
    if (q2 == std::string_view::npos) return {};
    return std::string(jsonStr.substr(q1 + 1, q2 - q1 - 1));
}

WorkerSample parseWorkerLine(std::string_view line) {
    WorkerSample s{};
    try {
        if (!line.empty() && line.front() == '{') {
            s.simS = extractJsonNumber(line, "sim_s");
            s.nsPerCell = extractJsonNumber(line, "ns_per_cell");
            s.peakMemMb = extractJsonNumber(line, "peak_mem_mb");
            s.population = static_cast<std::size_t>(extractJsonNumber(line, "population"));
            s.hashHex = extractJsonString(line, "board_hash");
            return s;
        }
        std::string tok;
        std::istringstream iss{ std::string(line) };
        std::vector<std::string> cols;
        while (std::getline(iss, tok, ',')) cols.emplace_back(tok);
        if (cols.size() >= 10) {
            s.simS = std::stod(cols[1]);
            s.nsPerCell = std::stod(cols[4]);
            s.peakMemMb = std::stod(cols[6]);
            s.population = static_cast<std::size_t>(std::stoull(cols[8]));
            s.hashHex = cols[9];
        }
    }
    catch (...) {
        return WorkerSample{};
    }
    return s;
}


template <typename OnChunk>
bool runProcessStreaming(const std::wstring& commandLine, OnChunk onChunk) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return false;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    std::wstring mutableCmd = commandLine;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;

    PROCESS_INFORMATION pi{};
    const auto ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        return false;
    }

    std::string chunk(512, '\0');
    DWORD bytesRead = 0;
    while (ReadFile(hRead, chunk.data(), static_cast<DWORD>(chunk.size() - 1), &bytesRead, nullptr) && bytesRead > 0) {
        onChunk(chunk.substr(0, bytesRead));
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRead);
    return true;
}

std::string runHeadlessCommandOnce(const std::wstring& cmd) {
    std::string collected;
    runProcessStreaming(cmd, [&collected](std::string_view chunk) { collected += chunk; });
    std::istringstream iss(collected);
    std::string line, lastLine;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
            line.pop_back();
        }
        if (!line.empty()) lastLine = line;
    }
    return lastLine;
}

std::string formatCurrentBoardReport(const CurrentBoardBenchConfig& cfg,
    const std::vector<WorkerSample>& cppSamples,
    const std::vector<WorkerSample>& pySamples) {
    auto avgSim = [](const std::vector<WorkerSample>& v) {
        if (v.empty()) return 0.0;
        double sum = 0.0;
        for (const auto& x : v) sum += x.simS;
        return sum / static_cast<double>(v.size());
        };
    auto avgNs = [](const std::vector<WorkerSample>& v) {
        if (v.empty()) return 0.0;
        double sum = 0.0;
        for (const auto& x : v) sum += x.nsPerCell;
        return sum / static_cast<double>(v.size());
        };
    auto avgMem = [](const std::vector<WorkerSample>& v) {
        if (v.empty()) return 0.0;
        double sum = 0.0;
        for (const auto& x : v) sum += x.peakMemMb;
        return sum / static_cast<double>(v.size());
        };

    const double cSim = avgSim(cppSamples);
    const double pSim = avgSim(pySamples);
    const double speedup = (cSim > 0.0 && pSim > 0.0) ? (pSim / cSim) : 0.0;
    const bool match = !cppSamples.empty() && !pySamples.empty() &&
        (cppSamples[0].population == pySamples[0].population) &&
        (cppSamples[0].hashHex == pySamples[0].hashHex);

    return std::format(
        "=== CURRENT BOARD BENCHMARK (ISOLATED SUBPROCESS) ===\n"
        "Grid   : {}x{} | Gens: {} | Runs: {} | Edge: {}\n"
        "------------------------------------------------------------\n"
        "C++17  : {:.5f} s | {:.1f} ns/c | {:.1f} MB | Pop: {}\n"
        "Python : {:.5f} s | {:.1f} ns/c | {:.1f} MB | Pop: {}\n"
        "------------------------------------------------------------\n"
        "Speedup: {:.1f}x faster in C++\n"
        "Parity : {} (Hash: {})\n",
        cfg.width, cfg.height, cfg.generations, cfg.runs,
        cfg.wrap ? "Wrap" : "Dead",
        cSim, avgNs(cppSamples), avgMem(cppSamples),
        cppSamples.empty() ? 0ULL : cppSamples[0].population,
        pSim, avgNs(pySamples), avgMem(pySamples),
        pySamples.empty() ? 0ULL : pySamples[0].population,
        speedup,
        match ? "[OK] 100% MATCH" : "[MISMATCH]",
        cppSamples.empty() ? "-" : cppSamples[0].hashHex.substr(0, 12)
    );
}

#endif

// ============================================================
// 7. SOYUT RENDERER + PARCALI KONTROLCULER + WIN32 GUI
// ============================================================
class Renderer {
public:
    virtual ~Renderer() = default;
    virtual void render(const GameOfLife& game) = 0;
};

#ifdef _WIN32
struct UiPalette {
    COLORREF panelBg = RGB(236, 240, 246);
    COLORREF panelText = RGB(24, 34, 48);
    COLORREF canvasBg = RGB(16, 19, 26);
    COLORREF boardBg = RGB(26, 30, 40);
    COLORREF aliveCell = RGB(74, 222, 128);
    COLORREF hoverFrame = RGB(250, 204, 21);
    COLORREF ghostCell = RGB(251, 191, 36);
    COLORREF gridLine = RGB(45, 52, 68);
    COLORREF boardBorder = RGB(110, 130, 165);
};

inline constexpr UiPalette kDefaultPalette{};

struct GridControls {
    HWND editW = nullptr;
    HWND editH = nullptr;
    HWND btnResize = nullptr;
    HWND btnGridLines = nullptr;
    HWND btnWrap = nullptr;
    HWND btnRule = nullptr;
};

struct SimControls {
    HWND btnPlay = nullptr;
    HWND btnStep = nullptr;
    HWND btnClear = nullptr;
    HWND editGens = nullptr;
    HWND btnRunN = nullptr;
    HWND btnFastN = nullptr;
};

struct PatternControls {
    HWND editPatName = nullptr;
    HWND btnSave = nullptr;
    HWND btnRefresh = nullptr;
    HWND listPatterns = nullptr;
    HWND lblSaveStatus = nullptr;
};

struct PerfControls {
    HWND btnPerfAll = nullptr;
    HWND btnPerfPat = nullptr;
    HWND btnPerfCur = nullptr;
    HWND editPerfOut = nullptr;
};

struct WindowHandles {
    HWND main = nullptr;
    GridControls grid{};
    SimControls sim{};
    PatternControls pattern{};
    PerfControls perf{};
    std::vector<HWND> labels;
};

struct GdiResources {
    HBRUSH bgBrush = nullptr;
    HBRUSH panelBrush = nullptr;
    HBRUSH boardBrush = nullptr;
    HBRUSH aliveBrush = nullptr;
    HBRUSH hoverBrush = nullptr;
    HBRUSH ghostBrush = nullptr;
    HPEN gridPen = nullptr;
    HPEN borderPen = nullptr;
    HFONT uiFont = nullptr;
    HFONT boldFont = nullptr;
    HFONT monoFont = nullptr;

    explicit GdiResources(const UiPalette& p) {
        bgBrush = CreateSolidBrush(p.canvasBg);
        panelBrush = CreateSolidBrush(p.panelBg);
        boardBrush = CreateSolidBrush(p.boardBg);
        aliveBrush = CreateSolidBrush(p.aliveCell);
        hoverBrush = CreateSolidBrush(p.hoverFrame);
        ghostBrush = CreateSolidBrush(p.ghostCell);
        gridPen = CreatePen(PS_SOLID, 1, p.gridLine);
        borderPen = CreatePen(PS_SOLID, 2, p.boardBorder);
        uiFont = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        boldFont = CreateFontW(15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        monoFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    }

    ~GdiResources() {
        release();
    }

    GdiResources(const GdiResources&) = delete;
    GdiResources& operator=(const GdiResources&) = delete;

    GdiResources(GdiResources&& other) noexcept
        : bgBrush(std::exchange(other.bgBrush, nullptr)),
        panelBrush(std::exchange(other.panelBrush, nullptr)),
        boardBrush(std::exchange(other.boardBrush, nullptr)),
        aliveBrush(std::exchange(other.aliveBrush, nullptr)),
        hoverBrush(std::exchange(other.hoverBrush, nullptr)),
        ghostBrush(std::exchange(other.ghostBrush, nullptr)),
        gridPen(std::exchange(other.gridPen, nullptr)),
        borderPen(std::exchange(other.borderPen, nullptr)),
        uiFont(std::exchange(other.uiFont, nullptr)),
        boldFont(std::exchange(other.boldFont, nullptr)),
        monoFont(std::exchange(other.monoFont, nullptr)) {}

    GdiResources& operator=(GdiResources&& other) noexcept {
        if (this != &other) {
            release();
            bgBrush = std::exchange(other.bgBrush, nullptr);
            panelBrush = std::exchange(other.panelBrush, nullptr);
            boardBrush = std::exchange(other.boardBrush, nullptr);
            aliveBrush = std::exchange(other.aliveBrush, nullptr);
            hoverBrush = std::exchange(other.hoverBrush, nullptr);
            ghostBrush = std::exchange(other.ghostBrush, nullptr);
            gridPen = std::exchange(other.gridPen, nullptr);
            borderPen = std::exchange(other.borderPen, nullptr);
            uiFont = std::exchange(other.uiFont, nullptr);
            boldFont = std::exchange(other.boldFont, nullptr);
            monoFont = std::exchange(other.monoFont, nullptr);
        }
        return *this;
    }

private:
    void release() noexcept {
        if (bgBrush) DeleteObject(bgBrush);
        if (panelBrush) DeleteObject(panelBrush);
        if (boardBrush) DeleteObject(boardBrush);
        if (aliveBrush) DeleteObject(aliveBrush);
        if (hoverBrush) DeleteObject(hoverBrush);
        if (ghostBrush) DeleteObject(ghostBrush);
        if (gridPen) DeleteObject(gridPen);
        if (borderPen) DeleteObject(borderPen);
        if (uiFont) DeleteObject(uiFont);
        if (boldFont) DeleteObject(boldFont);
        if (monoFont) DeleteObject(monoFont);
    }
};

struct ViewState {
    float cellSize = 10.0f;
    float offsetX = 16.0f;
    float offsetY = 16.0f;
    bool paused = true;
    int remainingSteps = -1;
    bool showGridLines = true;
    bool usingHighLife = false;
    int stepIntervalMs = 75;
    bool painting = false;
    bool erasing = false;
    bool panning = false;
    bool draggingPattern = false;
    int lastMouseX = 0;
    int lastMouseY = 0;
    int hoverRow = -1;
    int hoverCol = -1;
};

struct BoardRects {
    int cw = 0;
    int boardLeft = 0;
    int boardTop = 0;
    int boardRight = 0;
    int boardBottom = 0;
    int cStart = 0;
    int cEnd = 0;
    int rStart = 0;
    int rEnd = 0;
};

class BoardCanvasRenderer {
public:
    static int canvasWidth(int clientW) noexcept {
        return maxInt(kMinCanvasWidth, clientW - kPanelWidth);
    }

    static int toScreenX(const ViewState& view, float colF) noexcept {
        return static_cast<int>(std::lround(view.offsetX + colF * view.cellSize));
    }

    static int toScreenY(const ViewState& view, float rowF) noexcept {
        return static_cast<int>(std::lround(view.offsetY + rowF * view.cellSize));
    }

    static void screenToCell(const ViewState& view, int mx, int my, int& row, int& col) noexcept {
        const auto mxF = static_cast<float>(mx);
        const auto myF = static_cast<float>(my);
        col = static_cast<int>(std::floor((mxF - view.offsetX) / view.cellSize));
        row = static_cast<int>(std::floor((myF - view.offsetY) / view.cellSize));
    }

    static BoardRects computeRects(const Grid& g, const ViewState& view, int clientW, int clientH) noexcept {
        const auto cw = canvasWidth(clientW);
        const auto cwF = static_cast<float>(cw);
        const auto chF = static_cast<float>(clientH);
        return BoardRects{
            cw,
            toScreenX(view, 0.0f),
            toScreenY(view, 0.0f),
            toScreenX(view, static_cast<float>(g.width())),
            toScreenY(view, static_cast<float>(g.height())),
            maxInt(0, static_cast<int>(std::floor(-view.offsetX / view.cellSize))),
            minInt(g.width() - 1, static_cast<int>(std::ceil((cwF - view.offsetX) / view.cellSize))),
            maxInt(0, static_cast<int>(std::floor(-view.offsetY / view.cellSize))),
            minInt(g.height() - 1, static_cast<int>(std::ceil((chF - view.offsetY) / view.cellSize)))
        };
    }

    static void drawGridLines(HDC memDC, const GdiResources& gdi, const ViewState& view,
        int clientH, const BoardRects& br) {
        if (!view.showGridLines || view.cellSize < 6.0f) return;
        const HGDIOBJ oldPen = SelectObject(memDC, gdi.gridPen);
        for (int c = br.cStart; c <= br.cEnd + 1; ++c) {
            const auto x = toScreenX(view, static_cast<float>(c));
            MoveToEx(memDC, x, maxInt(0, br.boardTop), nullptr);
            LineTo(memDC, x, minInt(clientH, br.boardBottom));
        }
        for (int r = br.rStart; r <= br.rEnd + 1; ++r) {
            const auto y = toScreenY(view, static_cast<float>(r));
            MoveToEx(memDC, maxInt(0, br.boardLeft), y, nullptr);
            LineTo(memDC, minInt(br.cw, br.boardRight), y);
        }
        SelectObject(memDC, oldPen);
    }

    static void drawGhostPreview(HDC memDC, const Grid& g, const GdiResources& gdi,
        const ViewState& view,
        const std::vector<PatternLibrary::Coord>& coords, int pad) {
        for (const auto& [dr, dc] : coords) {
            const auto rr = view.hoverRow + dr;
            const auto cc = view.hoverCol + dc;
            if (rr < 0 || rr >= g.height() || cc < 0 || cc >= g.width()) continue;
            const auto x0 = toScreenX(view, static_cast<float>(cc)) + pad;
            const auto y0 = toScreenY(view, static_cast<float>(rr)) + pad;
            RECT gr{
                x0, y0,
                maxInt(x0 + 1, toScreenX(view, static_cast<float>(cc + 1))),
                maxInt(y0 + 1, toScreenY(view, static_cast<float>(rr + 1)))
            };
            FillRect(memDC, &gr, gdi.ghostBrush);
        }
    }

    static void drawCellsAndCursor(HDC memDC, const Grid& g, const GdiResources& gdi,
        const ViewState& view,
        const std::vector<PatternLibrary::Coord>& dragCoords,
        const BoardRects& br) {
        const uint8_t* raw = g.rawCells().data();
        const auto uw = static_cast<std::size_t>(g.width());
        const auto pad = (view.cellSize >= 6.0f) ? 1 : 0;

        for (int r = br.rStart; r <= br.rEnd; ++r) {
            const auto rowBase = static_cast<std::size_t>(r) * uw;
            const auto y0 = toScreenY(view, static_cast<float>(r)) + pad;
            const auto y1 = maxInt(y0 + 1, toScreenY(view, static_cast<float>(r + 1)));
            for (int c = br.cStart; c <= br.cEnd; ++c) {
                if (raw[rowBase + static_cast<std::size_t>(c)] == 0) continue;
                const auto x0 = toScreenX(view, static_cast<float>(c)) + pad;
                const auto x1 = maxInt(x0 + 1, toScreenX(view, static_cast<float>(c + 1)));
                RECT cellRect{ x0, y0, x1, y1 };
                FillRect(memDC, &cellRect, gdi.aliveBrush);
            }
        }

        const bool hoverValid = (view.hoverRow >= 0 && view.hoverRow < g.height() &&
            view.hoverCol >= 0 && view.hoverCol < g.width());
        if (view.draggingPattern && hoverValid && !dragCoords.empty()) {
            drawGhostPreview(memDC, g, gdi, view, dragCoords, pad);
        }
        else if (hoverValid) {
            RECT hr{
                toScreenX(view, static_cast<float>(view.hoverCol)),
                toScreenY(view, static_cast<float>(view.hoverRow)),
                toScreenX(view, static_cast<float>(view.hoverCol + 1)),
                toScreenY(view, static_cast<float>(view.hoverRow + 1))
            };
            FrameRect(memDC, &hr, gdi.hoverBrush);
        }
    }

    static void renderFrame(HDC targetDC, const Grid& g, const GdiResources& gdi,
        const ViewState& view,
        const std::vector<PatternLibrary::Coord>& dragCoords,
        int clientW, int clientH) {
        if (clientW <= 0 || clientH <= 0) return;
        const auto br = computeRects(g, view, clientW, clientH);

        HDC memDC = CreateCompatibleDC(targetDC);
        HBITMAP memBmp = CreateCompatibleBitmap(targetDC, br.cw, clientH);
        const HGDIOBJ oldBmp = SelectObject(memDC, memBmp);

        RECT canvasRect{ 0, 0, br.cw, clientH };
        FillRect(memDC, &canvasRect, gdi.bgBrush);

        RECT boardRect{ br.boardLeft, br.boardTop, br.boardRight, br.boardBottom };
        FillRect(memDC, &boardRect, gdi.boardBrush);

        drawGridLines(memDC, gdi, view, clientH, br);
        drawCellsAndCursor(memDC, g, gdi, view, dragCoords, br);

        const HGDIOBJ oldBorderPen = SelectObject(memDC, gdi.borderPen);
        const HGDIOBJ oldNullBrush = SelectObject(memDC, GetStockObject(HOLLOW_BRUSH));
        Rectangle(memDC, br.boardLeft, br.boardTop, br.boardRight + 1, br.boardBottom + 1);
        SelectObject(memDC, oldNullBrush);
        SelectObject(memDC, oldBorderPen);

        BitBlt(targetDC, 0, 0, br.cw, clientH, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDC);

        RECT panelRect{ br.cw, 0, clientW, clientH };
        FillRect(targetDC, &panelRect, gdi.panelBrush);
    }
};

class PatternCatalogController {
public:
    struct PatternEntry {
        std::string label;
        bool isFile = false;
        std::string source;
    };

private:
    std::vector<PatternEntry> entries_;
    std::string draggedName_;
    std::vector<PatternLibrary::Coord> draggedCoords_;

public:
    const std::string& draggedName() const noexcept { return draggedName_; }
    const std::vector<PatternLibrary::Coord>& draggedCoords() const noexcept { return draggedCoords_; }
    std::size_t savedFileCount() const noexcept {
        std::size_t n = 0;
        for (const auto& e : entries_) {
            if (e.isFile) ++n;
        }
        return n;
    }

    void collectEntries(std::vector<PatternEntry>& out) const {
        fs::create_directories("patterns");
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator("patterns")) {
            if (!entry.is_regular_file()) continue;
            std::string ext = entry.path().extension().string();
            std::ranges::transform(ext, ext.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext == ".cells" || ext == ".rle") {
                files.emplace_back(entry.path());
            }
        }
        std::ranges::sort(files);
        for (const auto& p : files) {
            out.emplace_back(std::format("[Saved] {}", p.filename().string()), true, p.string());
        }
        for (const std::string_view key : builtinPatternNames()) {
            out.emplace_back(std::format("[Built-in] {}", key), false, std::string(key));
        }
    }

    void refreshList(HWND listBox, std::string_view selectLabel = {}) {
        entries_.clear();
        SendMessageW(listBox, LB_RESETCONTENT, 0, 0);
        collectEntries(entries_);

        int selectIdx = 0;
        for (int i = 0; i < static_cast<int>(entries_.size()); ++i) {
            const auto uIdx = static_cast<std::size_t>(i);
            const std::wstring wl = toWide(entries_[uIdx].label);
            SendMessageW(listBox, LB_ADDSTRING, 0, std::bit_cast<LPARAM>(wl.c_str()));
            if (!selectLabel.empty() && entries_[uIdx].label == selectLabel) {
                selectIdx = i;
            }
        }
        if (!entries_.empty()) {
            SendMessageW(listBox, LB_SETCURSEL, selectIdx, 0);
        }
    }

    bool loadByIndex(int idx) {
        if (idx < 0 || idx >= static_cast<int>(entries_.size())) return false;
        const auto& item = entries_[static_cast<std::size_t>(idx)];
        draggedName_ = item.label;
        try {
            if (item.isFile) {
                draggedCoords_ = PatternLibrary::parsePatternFile(item.source);
            }
            else {
                const auto& db = PatternLibrary::patterns();
                const auto it = db.find(item.source);
                draggedCoords_ = (it != db.end()) ? it->second : std::vector<PatternLibrary::Coord>{};
            }
            return !draggedCoords_.empty();
        }
        catch (...) {
            draggedCoords_.clear();
            return false;
        }
    }
};

class BenchmarkRunnerController {
private:
    std::atomic<bool> running_{ false };
    std::jthread workerThread_;
    std::mutex mutex_;
    std::string outputText_;

    void appendChunk(HWND notifyWnd, UINT updateMsg, std::string_view chunk) {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            outputText_ += chunk;
        }
        if (notifyWnd) PostMessageW(notifyWnd, updateMsg, 0, 0);
    }

    void runWorkerJob(HWND notifyWnd, UINT updateMsg, bool onlyPatterns, std::stop_token st) {
        if (st.stop_requested()) {
            running_ = false;
            return;
        }
        const std::wstring flags = onlyPatterns
            ? L" -u perf_suite.py --only-patterns"
            : L" -u perf_suite.py --quick";
        const bool startedPy = runProcessStreaming(
            L"py" + flags,
            [this, notifyWnd, updateMsg](std::string_view c) { appendChunk(notifyWnd, updateMsg, c); }
        );
        const bool startedPython = startedPy || runProcessStreaming(
            L"python" + flags,
            [this, notifyWnd, updateMsg](std::string_view c) { appendChunk(notifyWnd, updateMsg, c); }
        );
        if (!startedPython) {
            appendChunk(notifyWnd, updateMsg,
                "\n[ERROR] Failed to run Python (py / python) or perf_suite.py was not found.\n"
                "Make sure GameOfLife.exe is in the same folder as perf_suite.py.\n");
        }
        running_ = false;
    }

public:
    ~BenchmarkRunnerController() {
        stopAndJoin();
    }

    void stopAndJoin() {
        if (workerThread_.joinable()) {
            workerThread_.request_stop();
            workerThread_.join();
        }
    }

    void start(HWND notifyWnd, HWND editOut, UINT updateMsg, bool onlyPatterns) {
        if (running_.exchange(true)) return;
        stopAndJoin();
        {
            std::lock_guard<std::mutex> lk(mutex_);
            outputText_ = onlyPatterns
                ? ">> Mode: Measuring patterns/ only (C++ vs Python)...\n\n"
                : ">> Mode: Quick scale + pattern benchmark started (C++ vs Python)...\n\n";
        }
        writeToEdit(editOut, outputText_);
        workerThread_ = std::jthread([this, notifyWnd, updateMsg, onlyPatterns](std::stop_token st) {
            runWorkerJob(notifyWnd, updateMsg, onlyPatterns, st);
            });
    }


    std::wstring currentExePathW() const {
        std::wstring buf(MAX_PATH, L' ');
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0 || len == buf.size()) return L"GameOfLife.exe";
        buf.resize(static_cast<std::size_t>(len));
        return buf;
    }

    fs::path resolvePerfSuitePath(const std::wstring& exeW) const {
        std::error_code ec;
        if (fs::exists("perf_suite.py", ec)) return fs::path("perf_suite.py");
        const fs::path exeDir = fs::path(exeW).parent_path();
        const fs::path besideExe = exeDir / "perf_suite.py";
        if (fs::exists(besideExe, ec)) return besideExe;
        return {};
    }

    void runCurrentBoardJob(HWND notifyWnd, UINT updateMsg,
        const CurrentBoardBenchConfig& cfg, std::stop_token st) {
        if (st.stop_requested()) {
            running_ = false;
            return;
        }
        std::vector<WorkerSample> cppSamples;
        std::vector<WorkerSample> pySamples;
        const int wrapFlag = cfg.wrap ? 1 : 0;
        const std::wstring exeW = currentExePathW();
        const fs::path suitePath = resolvePerfSuitePath(exeW);
        const bool hasPerfSuite = !suitePath.empty();
        const std::wstring suiteW = suitePath.wstring();

        for (int i = 0; i < cfg.runs; ++i) {
            if (st.stop_requested()) break;
            const std::wstring cppCmd = std::format(
                L"\"{}\" --worker-pattern \"patterns/_current_canvas.cells\" {} {} {} {}",
                exeW, cfg.width, cfg.height, cfg.generations, wrapFlag
            );
            const std::string cppLine = runHeadlessCommandOnce(cppCmd);
            if (!cppLine.empty()) cppSamples.emplace_back(parseWorkerLine(cppLine));

            if (hasPerfSuite) {
                const std::wstring pyCmd = std::format(
                    L"py -B \"{}\" --py-worker pattern pure \"patterns/_current_canvas.cells\" {} {} {} {}",
                    suiteW, cfg.width, cfg.height, cfg.generations, wrapFlag
                );
                std::string pyLine = runHeadlessCommandOnce(pyCmd);
                if (pyLine.empty()) {
                    const std::wstring pyAlt = std::format(
                        L"python -B \"{}\" --py-worker pattern pure \"patterns/_current_canvas.cells\" {} {} {} {}",
                        suiteW, cfg.width, cfg.height, cfg.generations, wrapFlag
                    );
                    pyLine = runHeadlessCommandOnce(pyAlt);
                }
                if (!pyLine.empty()) {
                    const WorkerSample ws = parseWorkerLine(pyLine);
                    if (!ws.hashHex.empty()) pySamples.emplace_back(ws);
                }
            }
        }

        std::error_code ec;
        fs::remove("patterns/_current_canvas.cells", ec);
        {
            std::lock_guard<std::mutex> lk(mutex_);
            outputText_ = formatCurrentBoardReport(cfg, cppSamples, pySamples);
            if (!hasPerfSuite) {
                outputText_ += "\n[Warning: Python skipped because perf_suite.py was not found.]\n";
            }
            else if (pySamples.empty()) {
                outputText_ += "\n[Warning: Python worker returned no output (check py/python PATH or game_of_life.py).]\n";
            }
        }
        if (notifyWnd && IsWindow(notifyWnd)) {
            PostMessageW(notifyWnd, updateMsg, 0, 0);
        }
        running_ = false;
    }

    void startCurrentBoard(HWND notifyWnd, HWND editOut, UINT updateMsg,
        const Grid& currentGrid, int generations) {
        if (running_.exchange(true)) return;
        stopAndJoin();
        const auto saved = PatternLibrary::saveCellsFileVerified(
            currentGrid, "patterns/_current_canvas.cells", "CurrentCanvas"
        );
        if (!saved.ok) {
            running_ = false;
            writeToEdit(editOut,
                "[CURRENT BOARD BENCHMARK CANCELLED]\n"
                "There are no live cells on the current grid.\n"
                "Draw cells or drop a pattern first and try again.\n");
            return;
        }

        CurrentBoardBenchConfig cfg{
            currentGrid.width(), currentGrid.height(), generations, currentGrid.wrap(), 3
        };
        {
            std::lock_guard<std::mutex> lk(mutex_);
            outputText_ = std::format(
                ">> Measuring current board ({}x{}, {} gens) with C++ and Python\n"
                "   in isolated subprocesses...\n",
                cfg.width, cfg.height, cfg.generations
            );
        }
        writeToEdit(editOut, outputText_);

        workerThread_ = std::jthread([this, notifyWnd, updateMsg, cfg](std::stop_token st) {
            runCurrentBoardJob(notifyWnd, updateMsg, cfg, st);
            });
    }

    std::string consumeText() {
        std::lock_guard<std::mutex> lk(mutex_);
        return outputText_;
    }

    static void writeToEdit(HWND editOut, std::string_view text) {
        if (!editOut) return;
        std::string crlf;
        crlf.reserve(text.size() + 64);
        for (const char c : text) {
            if (c == '\n') crlf += "\r\n";
            else if (c != '\r') crlf += c;
        }
        SetWindowTextW(editOut, toWide(crlf).c_str());
        const auto len = GetWindowTextLengthW(editOut);
        SendMessageW(editOut, EM_SETSEL, len, len);
        SendMessageW(editOut, EM_SCROLLCARET, 0, 0);
    }
};

class Win32GuiRenderer : public Renderer {
private:
    static constexpr UINT WM_BENCH_UPDATE = WM_APP + 1;

    enum ControlId : int {
        ID_EDIT_W = 101,
        ID_EDIT_H = 102,
        ID_BTN_RESIZE = 103,
        ID_BTN_GRIDLINES = 104,
        ID_BTN_WRAP = 105,
        ID_BTN_RULE = 106,
        ID_BTN_PLAY = 107,
        ID_BTN_STEP = 108,
        ID_EDIT_GENS = 109,
        ID_BTN_RUN_N = 110,
        ID_BTN_FAST_N = 111,
        ID_BTN_CLEAR = 112,
        ID_EDIT_PATNAME = 113,
        ID_BTN_SAVE = 114,
        ID_LIST_PATTERNS = 115,
        ID_BTN_REFRESH = 116,
        ID_BTN_PERF_ALL = 117,
        ID_BTN_PERF_PAT = 118,
        ID_BTN_PERF_CUR = 120,
        ID_EDIT_PERF_OUT = 119
    };

    GameOfLife* engine_ = nullptr;
    int winWidth_;
    int winHeight_;
    UiPalette palette_{ kDefaultPalette };
    GdiResources gdi_{ palette_ };
    WindowHandles ui_{};
    ViewState view_{};
    PatternCatalogController catalog_{};
    BenchmarkRunnerController benchmark_{};
    WNDPROC origListProc_ = nullptr;

    std::string getEditText(HWND hEdit) const {
        const auto len = GetWindowTextLengthW(hEdit);
        if (len <= 0) return "";
        std::wstring ws(static_cast<std::size_t>(len), L'\0');
        GetWindowTextW(hEdit, ws.data(), len + 1);
        return toUtf8(ws);
    }

    int getEditInt(HWND hEdit, int fallback, int minVal, int maxVal) const {
        try {
            return clampInt(std::stoi(getEditText(hEdit)), minVal, maxVal);
        }
        catch (...) {
            return fallback;
        }
    }

    void setSaveStatus(std::string_view msg) const {
        if (!ui_.pattern.lblSaveStatus) return;
        SetWindowTextW(ui_.pattern.lblSaveStatus, toWide(msg).c_str());
    }

    void updateTitleAndButtons() const {
        if (!ui_.main || !engine_) return;
        std::string status = "RUNNING";
        if (view_.draggingPattern) {
            status = std::format("DRAG: {}", catalog_.draggedName());
        }
        else if (view_.paused) {
            status = "PAUSED";
        }
        else if (view_.remainingSteps > 0) {
            status = std::format("RUNNING ({} left)", view_.remainingSteps);
        }

        const std::string title = std::format(
            "Game of Life (C++17/20 OOP) | {} | Gen: {} | Alive: {} | Grid: {}x{}",
            status, engine_->generation(), engine_->population(),
            engine_->grid().width(), engine_->grid().height()
        );
        SetWindowTextW(ui_.main, toWide(title).c_str());

        if (ui_.sim.btnPlay) SetWindowTextW(ui_.sim.btnPlay, view_.paused ? L"Start (Space)" : L"Pause (Space)");
        if (ui_.grid.btnGridLines) SetWindowTextW(ui_.grid.btnGridLines, view_.showGridLines ? L"Grid: On" : L"Grid: Off");
        if (ui_.grid.btnWrap) SetWindowTextW(ui_.grid.btnWrap, engine_->grid().wrap() ? L"Edge: Wrap" : L"Edge: Dead");
        if (ui_.grid.btnRule) SetWindowTextW(ui_.grid.btnRule, view_.usingHighLife ? L"Rule: HighLife" : L"Rule: Conway");
    }

    static Win32GuiRenderer* instanceFromWindow(HWND hwnd) noexcept {
        const auto raw = GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        return static_cast<Win32GuiRenderer*>(std::bit_cast<void*>(raw));
    }

    static LRESULT CALLBACK listBoxProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        auto* self = instanceFromWindow(hwnd);
        if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);

        if (msg == WM_LBUTTONDOWN) {
            const auto res = CallWindowProcW(self->origListProc_, hwnd, msg, wParam, lParam);
            const auto sel = SendMessageW(hwnd, LB_GETCURSEL, 0, 0);
            if (sel != LB_ERR && self->catalog_.loadByIndex(static_cast<int>(sel))) {
                self->view_.draggingPattern = true;
                SetCapture(self->ui_.main);
                self->setSaveStatus(std::format("Dragging: {} (release left click)", self->catalog_.draggedName()));
                self->updateTitleAndButtons();
                InvalidateRect(self->ui_.main, nullptr, FALSE);
            }
            return res;
        }
        return CallWindowProcW(self->origListProc_, hwnd, msg, wParam, lParam);
    }

    void fitGridToCanvas() {
        if (!ui_.main || !engine_) return;
        RECT rc{};
        GetClientRect(ui_.main, &rc);
        const auto cwF = static_cast<float>(BoardCanvasRenderer::canvasWidth(rc.right - rc.left) - 32);
        const auto chF = static_cast<float>(maxInt(kMinCanvasHeight, rc.bottom - rc.top) - 32);
        const auto fitW = cwF / static_cast<float>(engine_->grid().width());
        const auto fitH = chF / static_cast<float>(engine_->grid().height());
        view_.cellSize = clampFloat(minFloat(fitW, fitH), 2.0f, 24.0f);
        view_.offsetX = 16.0f;
        view_.offsetY = 16.0f;
    }

    HWND makeControl(HWND parent, const wchar_t* cls, const wchar_t* txt, DWORD style, int id, HFONT font) const {
        const std::wstring_view clsView(cls);
        const DWORD exStyle = (clsView == L"EDIT" || clsView == L"LISTBOX") ? WS_EX_CLIENTEDGE : 0UL;
        HWND h = CreateWindowExW(
            exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
            0, 0, 10, 10, parent,
            std::bit_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr
        );
        SendMessageW(h, WM_SETFONT, std::bit_cast<WPARAM>(font), TRUE);
        return h;
    }

    void createGridAndSimControls(HWND hwnd) {
        auto addSectionHeader = [&](const wchar_t* txt) {
            HWND lbl = makeControl(hwnd, L"STATIC", txt, SS_LEFT, 0, gdi_.boldFont);
            ui_.labels.emplace_back(lbl);
            };
        auto addSubLabel = [&](const wchar_t* txt) {
            HWND lbl = makeControl(hwnd, L"STATIC", txt, SS_LEFT, 0, gdi_.uiFont);
            ui_.labels.emplace_back(lbl);
            };

        const std::wstring initW = toWide(std::to_string(engine_->grid().width()));
        const std::wstring initH = toWide(std::to_string(engine_->grid().height()));

        addSectionHeader(L"1. GRID & RULE SETTINGS");
        addSubLabel(L"Width:");
        ui_.grid.editW = makeControl(hwnd, L"EDIT", initW.c_str(), ES_NUMBER, ID_EDIT_W, gdi_.uiFont);
        addSubLabel(L"Height:");
        ui_.grid.editH = makeControl(hwnd, L"EDIT", initH.c_str(), ES_NUMBER, ID_EDIT_H, gdi_.uiFont);
        ui_.grid.btnResize = makeControl(hwnd, L"BUTTON", L"Apply Size", BS_PUSHBUTTON, ID_BTN_RESIZE, gdi_.uiFont);
        ui_.grid.btnGridLines = makeControl(hwnd, L"BUTTON", L"Grid: On", BS_PUSHBUTTON, ID_BTN_GRIDLINES, gdi_.uiFont);
        ui_.grid.btnWrap = makeControl(hwnd, L"BUTTON", L"Edge: Dead", BS_PUSHBUTTON, ID_BTN_WRAP, gdi_.uiFont);
        ui_.grid.btnRule = makeControl(hwnd, L"BUTTON", L"Rule: Conway", BS_PUSHBUTTON, ID_BTN_RULE, gdi_.uiFont);

        addSectionHeader(L"2. SIMULATION & GENERATION CONTROL");
        ui_.sim.btnPlay = makeControl(hwnd, L"BUTTON", L"Start (Space)", BS_PUSHBUTTON, ID_BTN_PLAY, gdi_.uiFont);
        ui_.sim.btnStep = makeControl(hwnd, L"BUTTON", L"+1 Step", BS_PUSHBUTTON, ID_BTN_STEP, gdi_.uiFont);
        ui_.sim.btnClear = makeControl(hwnd, L"BUTTON", L"Clear", BS_PUSHBUTTON, ID_BTN_CLEAR, gdi_.uiFont);

        addSubLabel(L"Generations (N):");
        ui_.sim.editGens = makeControl(hwnd, L"EDIT", L"50", ES_NUMBER | ES_AUTOHSCROLL, ID_EDIT_GENS, gdi_.uiFont);
        ui_.sim.btnRunN = makeControl(hwnd, L"BUTTON", L"Run N Steps", BS_PUSHBUTTON, ID_BTN_RUN_N, gdi_.uiFont);
        ui_.sim.btnFastN = makeControl(hwnd, L"BUTTON", L"Instant +N", BS_PUSHBUTTON, ID_BTN_FAST_N, gdi_.uiFont);
    }

    void createPatternAndPerfControls(HWND hwnd) {
        auto addSectionHeader = [&](const wchar_t* txt) {
            HWND lbl = makeControl(hwnd, L"STATIC", txt, SS_LEFT, 0, gdi_.boldFont);
            ui_.labels.emplace_back(lbl);
            };

        addSectionHeader(L"3. PATTERN SAVE & DRAG-AND-DROP");
        ui_.pattern.editPatName = makeControl(hwnd, L"EDIT", L"pattern_1", ES_AUTOHSCROLL, ID_EDIT_PATNAME, gdi_.uiFont);
        ui_.pattern.btnSave = makeControl(hwnd, L"BUTTON", L"Save & Verify", BS_PUSHBUTTON, ID_BTN_SAVE, gdi_.uiFont);
        ui_.pattern.btnRefresh = makeControl(hwnd, L"BUTTON", L"Refresh", BS_PUSHBUTTON, ID_BTN_REFRESH, gdi_.uiFont);
        ui_.pattern.listPatterns = makeControl(
            hwnd, L"LISTBOX", L"", LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
            ID_LIST_PATTERNS, gdi_.uiFont
        );
        ui_.pattern.lblSaveStatus = makeControl(
            hwnd, L"STATIC", L"Status: Saved pattern list ready.", SS_LEFT, 0, gdi_.uiFont
        );

        SetWindowLongPtrW(ui_.pattern.listPatterns, GWLP_USERDATA, std::bit_cast<LONG_PTR>(this));
        origListProc_ = std::bit_cast<WNDPROC>(
            SetWindowLongPtrW(ui_.pattern.listPatterns, GWLP_WNDPROC, std::bit_cast<LONG_PTR>(&Win32GuiRenderer::listBoxProc))
        );

        addSectionHeader(L"4. BENCHMARK RESULTS (C++ & PYTHON)");
        ui_.perf.btnPerfAll = makeControl(hwnd, L"BUTTON", L"Full Bench", BS_PUSHBUTTON, ID_BTN_PERF_ALL, gdi_.boldFont);
        ui_.perf.btnPerfPat = makeControl(hwnd, L"BUTTON", L"Saved Patterns", BS_PUSHBUTTON, ID_BTN_PERF_PAT, gdi_.uiFont);
        ui_.perf.btnPerfCur = makeControl(hwnd, L"BUTTON", L"Measure Current", BS_PUSHBUTTON, ID_BTN_PERF_CUR, gdi_.boldFont);
        ui_.perf.editPerfOut = makeControl(
            hwnd, L"EDIT",
            L"Click a benchmark button to run C++ and Python\r\n"
            L"engines in isolated headless processes and view\r\n"
            L"results as a summary table here.\r\n",
            ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY | WS_VSCROLL | WS_HSCROLL,
            ID_EDIT_PERF_OUT,
            gdi_.monoFont
        );

        catalog_.refreshList(ui_.pattern.listPatterns);
        setSaveStatus(std::format("Saved files: {} (patterns/)", catalog_.savedFileCount()));
    }

    void createSidePanelControls(HWND hwnd) {
        ui_.main = hwnd;
        createGridAndSimControls(hwnd);
        createPatternAndPerfControls(hwnd);
    }

    void layoutSidePanel(int clientW, int clientH) const {
        if (!ui_.grid.editW) return;
        const auto x0 = BoardCanvasRenderer::canvasWidth(clientW) + 14;
        constexpr int wFull = kPanelWidth - 28;
        int y = 12;

        auto place = [](HWND h, int x, int yy, int w, int hh) {
            MoveWindow(h, x, yy, w, hh, TRUE);
            };

        // 1. Grid ve Kural Ayari (labels: [0]=header, [1]=Genislik, [2]=Yukseklik)
        place(ui_.labels[0], x0, y, wFull, 20); y += 24;
        place(ui_.labels[1], x0, y + 3, 66, 18);
        place(ui_.grid.editW, x0 + 70, y, 68, 24);
        place(ui_.labels[2], x0 + 148, y + 3, 76, 18);
        place(ui_.grid.editH, x0 + 228, y, 68, 24);
        place(ui_.grid.btnResize, x0 + 308, y, wFull - 308, 26); y += 32;

        const int w3 = (wFull - 12) / 3;
        place(ui_.grid.btnGridLines, x0, y, w3, 28);
        place(ui_.grid.btnWrap, x0 + w3 + 6, y, w3, 28);
        place(ui_.grid.btnRule, x0 + (w3 + 6) * 2, y, wFull - (w3 + 6) * 2, 28); y += 38;

        // 2. Simulasyon ve Nesil Kontrolu (labels: [3]=header, [4]=Nesil (N):)
        place(ui_.labels[3], x0, y, wFull, 20); y += 24;
        place(ui_.sim.btnPlay, x0, y, 184, 28);
        place(ui_.sim.btnStep, x0 + 192, y, 152, 28);
        place(ui_.sim.btnClear, x0 + 352, y, wFull - 352, 28); y += 34;

        place(ui_.labels[4], x0, y + 4, 80, 18);
        place(ui_.sim.editGens, x0 + 84, y, 76, 24);
        place(ui_.sim.btnRunN, x0 + 170, y, 162, 28);
        place(ui_.sim.btnFastN, x0 + 340, y, wFull - 340, 28); y += 38;

        // 3. Desen Kaydetme ve Surukle-Birak (labels: [5]=header)
        place(ui_.labels[5], x0, y, wFull, 20); y += 24;
        place(ui_.pattern.editPatName, x0, y, 224, 26);
        place(ui_.pattern.btnSave, x0 + 232, y, 174, 28);
        place(ui_.pattern.btnRefresh, x0 + 414, y, wFull - 414, 28); y += 34;

        constexpr int listH = 122;
        place(ui_.pattern.listPatterns, x0, y, wFull, listH); y += listH + 6;
        place(ui_.pattern.lblSaveStatus, x0, y, wFull, 20); y += 28;

        // 4. Performans Test Sonuclari (labels: [6]=header)
        place(ui_.labels[6], x0, y, wFull, 20); y += 24;
        const int bw3 = (wFull - 12) / 3;
        place(ui_.perf.btnPerfAll, x0, y, bw3, 30);
        place(ui_.perf.btnPerfPat, x0 + bw3 + 6, y, bw3, 30);
        place(ui_.perf.btnPerfCur, x0 + (bw3 + 6) * 2, y, wFull - (bw3 + 6) * 2, 30); y += 36;

        const auto outH = maxInt(kMinPerfBoxHeight, clientH - y - 14);
        place(ui_.perf.editPerfOut, x0, y, wFull, outH);
    }

    void saveCurrentPattern() {
        const std::string rawName = getEditText(ui_.pattern.editPatName);
        std::string clean;
        for (const char ch : rawName) {
            if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-') clean += ch;
        }
        if (clean.empty()) clean = "custom_pattern";
        const std::string fname = std::format("{}.cells", clean);
        const std::string fpath = std::format("patterns/{}", fname);

        const auto saved = PatternLibrary::saveCellsFileVerified(engine_->grid(), fpath, clean);
        if (saved.ok) {
            catalog_.refreshList(ui_.pattern.listPatterns, std::format("[Saved] {}", fname));
            setSaveStatus(std::format("VERIFIED: {} ({} alive, {} bytes)",
                fname, saved.liveCells, saved.byteSize));
            BenchmarkRunnerController::writeToEdit(
                ui_.perf.editPerfOut,
                std::format(
                    "[PATTERN SAVE VERIFICATION: SUCCESS]\n"
                    "File       : {}\n"
                    "Live Cells : {}\n"
                    "File Size  : {} bytes\n"
                    "List State : {} saved pattern(s) found.\n\n"
                    "Usage: Select '{}' from list and drag onto grid.",
                    saved.fullPath, saved.liveCells, saved.byteSize,
                    catalog_.savedFileCount(), fname
                )
            );
        }
        else {
            setSaveStatus("SAVE FAILED: Grid must have at least 1 live cell.");
            BenchmarkRunnerController::writeToEdit(
                ui_.perf.editPerfOut,
                "[PATTERN SAVE VERIFICATION: FAILED]\n"
                "Grid is empty or disk write permission is denied.\n"
                "Draw cells on the grid or drop a pattern first."
            );
        }
    }

    void applySimAndGridCommand(int id) {
        if (id == ID_BTN_RESIZE) {
            const auto nw = getEditInt(ui_.grid.editW, 100, 10, 2000);
            const auto nh = getEditInt(ui_.grid.editH, 80, 10, 2000);
            view_.paused = true;
            view_.remainingSteps = -1;
            engine_->resizeGrid(nw, nh);
            fitGridToCanvas();
        }
        else if (id == ID_BTN_GRIDLINES) {
            view_.showGridLines = !view_.showGridLines;
        }
        else if (id == ID_BTN_WRAP) {
            engine_->grid().setWrap(!engine_->grid().wrap());
        }
        else if (id == ID_BTN_RULE) {
            view_.usingHighLife = !view_.usingHighLife;
            if (view_.usingHighLife) engine_->setRule(std::make_unique<HighLifeRule>());
            else engine_->setRule(std::make_unique<ConwayRule>());
        }
        else if (id == ID_BTN_PLAY) {
            view_.paused = !view_.paused;
            view_.remainingSteps = -1;
        }
        else if (id == ID_BTN_STEP) {
            view_.paused = true;
            view_.remainingSteps = -1;
            engine_->step();
        }
        else if (id == ID_BTN_RUN_N) {
            view_.remainingSteps = getEditInt(ui_.sim.editGens, 50, 1, 1000000);
            view_.paused = false;
        }
        else if (id == ID_BTN_FAST_N) {
            const auto n = getEditInt(ui_.sim.editGens, 50, 1, 1000000);
            view_.paused = true;
            view_.remainingSteps = -1;
            engine_->run(n);
        }
        else if (id == ID_BTN_CLEAR) {
            view_.paused = true;
            view_.remainingSteps = -1;
            engine_->grid().clear();
            engine_->resetGeneration();
        }
    }

    void handleCommand(int id, int notifyCode) {
        if (id == ID_EDIT_W || id == ID_EDIT_H || id == ID_EDIT_GENS ||
            id == ID_EDIT_PATNAME || id == ID_EDIT_PERF_OUT || id == ID_LIST_PATTERNS) {
            return;
        }
        if (notifyCode != BN_CLICKED && notifyCode != 0) {
            return;
        }
        if (id >= ID_EDIT_W && id <= ID_BTN_CLEAR) {
            applySimAndGridCommand(id);
        }
        else if (id == ID_BTN_SAVE) {
            saveCurrentPattern();
        }
        else if (id == ID_BTN_REFRESH) {
            catalog_.refreshList(ui_.pattern.listPatterns);
            setSaveStatus(std::format("Refreshed: {} saved pattern(s) found.", catalog_.savedFileCount()));
        }
        else if (id == ID_BTN_PERF_ALL) {
            benchmark_.start(ui_.main, ui_.perf.editPerfOut, WM_BENCH_UPDATE, false);
        }
        else if (id == ID_BTN_PERF_PAT) {
            benchmark_.start(ui_.main, ui_.perf.editPerfOut, WM_BENCH_UPDATE, true);
        }
        else if (id == ID_BTN_PERF_CUR) {
            const int gens = getEditInt(ui_.sim.editGens, 50, 1, 100000);
            benchmark_.startCurrentBoard(ui_.main, ui_.perf.editPerfOut, WM_BENCH_UPDATE, engine_->grid(), gens);
        }
        else {
            return;
        }
        SetFocus(ui_.main);
        updateTitleAndButtons();
        InvalidateRect(ui_.main, nullptr, FALSE);
    }

    bool isInsideCanvas(HWND hwnd, int mx) const {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        return mx < BoardCanvasRenderer::canvasWidth(rc.right - rc.left);
    }

    void handleLeftButtonDown(int mx, int my) {
        if (!isInsideCanvas(ui_.main, mx)) return;
        SetFocus(ui_.main);
        SetCapture(ui_.main);
        view_.painting = true;
        BoardCanvasRenderer::screenToCell(view_, mx, my, view_.hoverRow, view_.hoverCol);
        engine_->grid().set(view_.hoverRow, view_.hoverCol, true);
        updateTitleAndButtons();
        InvalidateRect(ui_.main, nullptr, FALSE);
    }

    void handleLeftButtonUp(int mx, int my) {
        if (view_.draggingPattern) {
            if (isInsideCanvas(ui_.main, mx)) {
                int r = 0;
                int c = 0;
                BoardCanvasRenderer::screenToCell(view_, mx, my, r, c);
                PatternLibrary::stampCoords(engine_->grid(), catalog_.draggedCoords(), r, c);
                setSaveStatus(std::format("Dropped: {} -> ({}, {})", catalog_.draggedName(), r, c));
            }
            else {
                setSaveStatus("Drag cancelled (released outside grid).");
            }
            view_.draggingPattern = false;
            ReleaseCapture();
            updateTitleAndButtons();
            InvalidateRect(ui_.main, nullptr, FALSE);
            return;
        }
        if (view_.painting) {
            view_.painting = false;
            ReleaseCapture();
        }
    }

    void handleMouseMove(int mx, int my) {
        if (view_.panning) {
            view_.offsetX += static_cast<float>(mx - view_.lastMouseX);
            view_.offsetY += static_cast<float>(my - view_.lastMouseY);
            view_.lastMouseX = mx;
            view_.lastMouseY = my;
            InvalidateRect(ui_.main, nullptr, FALSE);
            return;
        }
        if (!isInsideCanvas(ui_.main, mx)) {
            if (view_.draggingPattern) {
                view_.hoverRow = -1;
                view_.hoverCol = -1;
                InvalidateRect(ui_.main, nullptr, FALSE);
            }
            return;
        }

        int r = 0;
        int c = 0;
        BoardCanvasRenderer::screenToCell(view_, mx, my, r, c);
        const bool changed = (r != view_.hoverRow || c != view_.hoverCol);
        view_.hoverRow = r;
        view_.hoverCol = c;
        if (view_.painting) {
            engine_->grid().set(r, c, true);
            updateTitleAndButtons();
            InvalidateRect(ui_.main, nullptr, FALSE);
        }
        else if (view_.erasing) {
            engine_->grid().set(r, c, false);
            updateTitleAndButtons();
            InvalidateRect(ui_.main, nullptr, FALSE);
        }
        else if (changed || view_.draggingPattern) {
            InvalidateRect(ui_.main, nullptr, FALSE);
        }
    }

    void handleMouseWheel(WPARAM wParam, LPARAM lParam) {
        POINT pt{
            static_cast<int>(static_cast<short>(LOWORD(lParam))),
            static_cast<int>(static_cast<short>(HIWORD(lParam)))
        };
        ScreenToClient(ui_.main, &pt);
        if (!isInsideCanvas(ui_.main, pt.x)) return;

        const auto delta = static_cast<short>(HIWORD(wParam));
        const auto oldSize = view_.cellSize;
        view_.cellSize = (delta > 0)
            ? minFloat(48.0f, view_.cellSize * 1.15f)
            : maxFloat(2.0f, view_.cellSize / 1.15f);
        const auto scale = view_.cellSize / oldSize;
        const auto pxF = static_cast<float>(pt.x);
        const auto pyF = static_cast<float>(pt.y);
        view_.offsetX = pxF - (pxF - view_.offsetX) * scale;
        view_.offsetY = pyF - (pyF - view_.offsetY) * scale;
        InvalidateRect(ui_.main, nullptr, FALSE);
    }

    bool handleKeyDown(WPARAM wParam) {
        switch (wParam) {
        case VK_SPACE:
            view_.paused = !view_.paused;
            view_.remainingSteps = -1;
            break;
        case VK_ESCAPE:
            if (view_.draggingPattern) {
                view_.draggingPattern = false;
                ReleaseCapture();
            }
            break;
        case VK_RIGHT:
            view_.paused = true;
            view_.remainingSteps = -1;
            engine_->step();
            break;
        case VK_UP:
            view_.stepIntervalMs = maxInt(5, static_cast<int>(static_cast<double>(view_.stepIntervalMs) * 0.75));
            break;
        case VK_DOWN:
            view_.stepIntervalMs = minInt(1000, static_cast<int>(static_cast<double>(view_.stepIntervalMs) * 1.35) + 5);
            break;
        case 'C':
            view_.paused = true;
            view_.remainingSteps = -1;
            engine_->grid().clear();
            engine_->resetGeneration();
            break;
        case 'G':
            view_.showGridLines = !view_.showGridLines;
            break;
        case 'W': view_.offsetY += 40.0f; break;
        case 'S': view_.offsetY -= 40.0f; break;
        case 'A': view_.offsetX += 40.0f; break;
        case 'D': view_.offsetX -= 40.0f; break;
        default:
            return false;
        }
        updateTitleAndButtons();
        InvalidateRect(ui_.main, nullptr, FALSE);
        return true;
    }

    void handleRightButtonDown(HWND hwnd, int mx, int my) {
        if (!isInsideCanvas(hwnd, mx)) return;
        SetFocus(hwnd);
        SetCapture(hwnd);
        view_.erasing = true;
        BoardCanvasRenderer::screenToCell(view_, mx, my, view_.hoverRow, view_.hoverCol);
        engine_->grid().set(view_.hoverRow, view_.hoverCol, false);
        updateTitleAndButtons();
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void handleMiddleButtonDown(HWND hwnd, int mx, int my) {
        if (!isInsideCanvas(hwnd, mx)) return;
        SetFocus(hwnd);
        SetCapture(hwnd);
        view_.panning = true;
        view_.lastMouseX = mx;
        view_.lastMouseY = my;
    }

    LRESULT handleMouseMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        const auto mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const auto my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        if (msg == WM_LBUTTONDOWN) { handleLeftButtonDown(mx, my); return 0; }
        if (msg == WM_LBUTTONUP) { handleLeftButtonUp(mx, my); return 0; }
        if (msg == WM_RBUTTONDOWN) { handleRightButtonDown(hwnd, mx, my); return 0; }
        if (msg == WM_RBUTTONUP) {
            if (view_.erasing) { view_.erasing = false; ReleaseCapture(); }
            return 0;
        }
        if (msg == WM_MBUTTONDOWN) { handleMiddleButtonDown(hwnd, mx, my); return 0; }
        if (msg == WM_MBUTTONUP) {
            if (view_.panning) { view_.panning = false; ReleaseCapture(); }
            return 0;
        }
        if (msg == WM_MOUSEMOVE) { handleMouseMove(mx, my); return 0; }
        if (msg == WM_MOUSEWHEEL) { handleMouseWheel(wParam, lParam); return 0; }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    void handlePaintMessage(HWND hwnd) const {
        PAINTSTRUCT ps{};
        const HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        BoardCanvasRenderer::renderFrame(
            hdc, engine_->grid(), gdi_, view_, catalog_.draggedCoords(),
            rc.right - rc.left, rc.bottom - rc.top
        );
        EndPaint(hwnd, &ps);
    }

    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_CREATE) { createSidePanelControls(hwnd); return 0; }
        if (msg == WM_SIZE) { layoutSidePanel(LOWORD(lParam), HIWORD(lParam)); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (msg == WM_CTLCOLORSTATIC) {
            const auto hdc = std::bit_cast<HDC>(wParam);
            SetBkColor(hdc, palette_.panelBg);
            SetTextColor(hdc, palette_.panelText);
            return std::bit_cast<LRESULT>(gdi_.panelBrush);
        }
        if (msg == WM_COMMAND) { handleCommand(LOWORD(wParam), HIWORD(wParam)); return 0; }
        if (msg == WM_BENCH_UPDATE) {
            BenchmarkRunnerController::writeToEdit(ui_.perf.editPerfOut, benchmark_.consumeText());
            return 0;
        }
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_PAINT) { handlePaintMessage(hwnd); return 0; }
        if (msg == WM_KEYDOWN) return handleKeyDown(wParam) ? 0 : DefWindowProcW(hwnd, msg, wParam, lParam);
        if (msg == WM_CLOSE) { DestroyWindow(hwnd); return 0; }
        if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
        return handleMouseMessage(hwnd, msg, wParam, lParam);
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            const auto* cs = std::bit_cast<const CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, std::bit_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        auto* self = instanceFromWindow(hwnd);
        if (self) return self->handleMessage(hwnd, msg, wParam, lParam);
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

public:
    Win32GuiRenderer(int width, int height, const UiPalette& palette = kDefaultPalette)
        : winWidth_(width), winHeight_(height), palette_(palette), gdi_(palette_) {}

    ~Win32GuiRenderer() override {
        benchmark_.stopAndJoin();
    }

    Win32GuiRenderer(const Win32GuiRenderer&) = delete;
    Win32GuiRenderer& operator=(const Win32GuiRenderer&) = delete;
    Win32GuiRenderer(Win32GuiRenderer&&) = delete;
    Win32GuiRenderer& operator=(Win32GuiRenderer&&) = delete;

    void render(const GameOfLife& /*game*/) override {
        if (ui_.main) {
            updateTitleAndButtons();
            InvalidateRect(ui_.main, nullptr, FALSE);
        }
    }

    void advanceSimulationTick(GameOfLife& engine, std::chrono::steady_clock::time_point& lastStepTime) {
        if (view_.paused) return;
        const auto now = std::chrono::steady_clock::now();
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastStepTime).count();
        if (elapsedMs < view_.stepIntervalMs) return;

        engine.step();
        lastStepTime = now;
        if (view_.remainingSteps > 0) {
            --view_.remainingSteps;
            if (view_.remainingSteps == 0) {
                view_.paused = true;
                view_.remainingSteps = -1;
            }
        }
        render(engine);
    }

    void runInteractive(GameOfLife& engine) {
        engine_ = &engine;
        constexpr const wchar_t* className = L"GameOfLifeWin32DragDropGui";
        const HINSTANCE hInst = GetModuleHandleW(nullptr);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = Win32GuiRenderer::wndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = className;
        RegisterClassExW(&wc);

        const HWND hwnd = CreateWindowExW(
            0, className, L"Game of Life (C++17/20 OOP)",
            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, winWidth_, winHeight_,
            nullptr, nullptr, hInst, this
        );

        ShowWindow(hwnd, SW_SHOW);
        fitGridToCanvas();
        UpdateWindow(hwnd);
        updateTitleAndButtons();

        auto lastStepTime = std::chrono::steady_clock::now();
        MSG msg{};
        bool running = true;

        while (running) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    running = false;
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!running) break;

            advanceSimulationTick(engine, lastStepTime);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        benchmark_.stopAndJoin();
        UnregisterClassW(className, hInst);
        ui_.main = nullptr;
    }
};
#endif

// ============================================================
// 8. MAIN
// ============================================================
int main(int argc, char* argv[]) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--test") {
            runSelfTests();
            return 0;
        }
        if (argc == 6 && std::string_view(argv[1]) == "--worker") {
            return runWorkerRandom(std::stoi(argv[2]), std::stoi(argv[3]),
                static_cast<uint32_t>(std::stoul(argv[4])), std::stoi(argv[5]));
        }
        if (argc == 7 && std::string_view(argv[1]) == "--worker-pattern") {
            return runWorkerPattern(argv[2], std::stoi(argv[3]), std::stoi(argv[4]),
                std::stoi(argv[5]), std::stoi(argv[6]) != 0);
        }

#ifdef _WIN32
        GameOfLife game(Grid(100, 80, false), std::make_unique<ConwayRule>());
        Win32GuiRenderer gui(1620, 900);
        gui.runInteractive(game);
#endif
        return 0;
    }
    catch (const std::exception& ex) {
        std::cerr << std::format("HATA: {}\n", ex.what());
        return 1;
    }
}
