// Combat::area_preview: the tiles of the template Combat::area_targets resolves, not a second geometry.
// 1x1 expectations are the documented rules (Chebyshev tiles, cone half-angle atan 1/2, line width and length,
// cube beside the caster or centred on the aim). Cylinder height is not modelled; the test pins that it changes nothing.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::AreaShape;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kFighter = "srd51.character.fighter_1";
const char* kGoblin = "srd51.monster.goblin";
constexpr int kMap = 32;

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json drake(const std::string& id, const char* size) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@4";
    m["id"] = id;
    m["size"] = size;
    m["hit_points"]["average"] = 200;
    return m;
}
struct Spawn { std::string archetype; int x, y; };
world::Chunk arena(const std::vector<Spawn>& spawns, std::vector<Vec2i> sight_walls = {}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : sight_walls) c.layers[2][std::size_t(w.y * kMap + w.x)].flags = world::tile_flags::kBlocksSight;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].archetype, Vec2i{spawns[i].x, spawns[i].y}, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}
ContentLibrary preview_lib() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    REQUIRE_FALSE(l.add(drake("t.large", "large"), "monster"));
    REQUIRE_FALSE(l.add(drake("t.huge", "huge"), "monster"));
    REQUIRE_FALSE(l.add(drake("t.gargantuan", "gargantuan"), "monster"));
    return l;
}
rules5e::SpellDef tmpl(AreaShape s, int range_ft, int size_ft, int width_ft = 0, int height_ft = 0) {
    rules5e::SpellDef d;
    d.area = s;
    d.range_ft = uint16_t(range_ft);
    d.area_size_ft = uint16_t(size_ft);
    d.area_width_ft = uint16_t(width_ft);
    d.area_height_ft = uint16_t(height_ft);
    return d;
}
std::string show(const std::vector<Vec2i>& v) {
    std::string o;
    for (Vec2i t : v) o += "(" + std::to_string(t.x) + "," + std::to_string(t.y) + ")";
    return o;
}
void expect_tiles(const std::string& what, const std::vector<Vec2i>& got, const std::vector<Vec2i>& exp) {
    CHECK_MESSAGE(got == exp, what << "\n got " << show(got) << "\n exp " << show(exp));
}

// Documented 1x1 membership on a clear map, scanned in row order and clipped to the chunk. Not the sim's doubled grid:
// a cone is Chebyshev length with half-angle atan(1/2); a line starts at the caster's front edge (SRD 5.1).
int tiles_of(int ft) { return ft / kFeetPerTile; }
bool cone_1x1(Vec2i caster, Vec2i aim, Vec2i t, int size) {
    const int vx = t.x - caster.x, vy = t.y - caster.y;
    const int dx = aim.x - caster.x, dy = aim.y - caster.y;
    const int64_t dot = int64_t(vx) * dx + int64_t(vy) * dy;
    const int64_t cross = int64_t(vx) * dy - int64_t(vy) * dx;
    const int cheb = std::max(std::abs(vx), std::abs(vy));
    if (dot <= 0 || cheb <= 0 || cheb > size) return false;
    const int64_t cr = cross < 0 ? -cross : cross;
    return cr * 2 <= dot;
}
bool line_1x1(Vec2i caster, Vec2i aim, Vec2i t, int size, int width) {
    if (t.x == caster.x && t.y == caster.y) return false;
    const int dx = aim.x - caster.x, dy = aim.y - caster.y;
    if (dx == 0 && dy == 0) return false;
    const int lo = -((width - 1) / 2), hi = width / 2;
    if (dy == 0) {
        if (dx > 0) {
            if (t.x < caster.x + 1 || t.x >= caster.x + 1 + size) return false;
        } else if (t.x >= caster.x || t.x < caster.x - size) {
            return false;
        }
        return t.y >= caster.y + lo && t.y <= caster.y + hi;
    }
    if (dx == 0) {
        if (dy > 0) {
            if (t.y < caster.y + 1 || t.y >= caster.y + 1 + size) return false;
        } else if (t.y >= caster.y || t.y < caster.y - size) {
            return false;
        }
        return t.x >= caster.x + lo && t.x <= caster.x + hi;
    }
    if (std::abs(dx) == std::abs(dy)) {
        const int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
        for (int k = 1; k <= size; ++k) {
            const int lx = caster.x + k * sx, ly = caster.y + k * sy;
            for (int i = 0; i < width; ++i)
                if (t.x == lx + i * (-sx) && t.y == ly) return true;
        }
        return false;
    }
    const int Sx = 2 * caster.x + 1, Sy = 2 * caster.y + 1;
    const int minx = 2 * caster.x, maxx = 2 * (caster.x + 1);
    const int miny = 2 * caster.y, maxy = 2 * (caster.y + 1);
    int un = 0, ud = 1;
    bool have = false;
    auto consider = [&](int num, int den) {
        if (den <= 0) return;
        if (!have || int64_t(num) * ud < int64_t(un) * den) {
            un = num;
            ud = den;
            have = true;
        }
    };
    if (dx > 0) consider(maxx - Sx, 2 * dx);
    else if (dx < 0) consider(Sx - minx, -2 * dx);
    if (dy > 0) consider(maxy - Sy, 2 * dy);
    else if (dy < 0) consider(Sy - miny, -2 * dy);
    if (!have) return false;
    const int64_t Oxn = int64_t(Sx) * ud + int64_t(un) * 2 * dx;
    const int64_t Oyn = int64_t(Sy) * ud + int64_t(un) * 2 * dy;
    const int64_t Vxn = int64_t(2 * t.x + 1) * ud - Oxn;
    const int64_t Vyn = int64_t(2 * t.y + 1) * ud - Oyn;
    const int64_t aa = int64_t(dx) * dx + int64_t(dy) * dy;
    const int64_t ud2 = int64_t(ud) * ud;
    const int64_t dotn = Vxn * dx + Vyn * dy;
    if (dotn <= 0) return false;
    if (dotn * dotn > 4 * int64_t(size) * size * aa * ud2) return false;
    const int64_t crossn = Vxn * dy - Vyn * dx;
    const int64_t lhs = crossn * crossn;
    const int64_t rhs = int64_t(width) * width * aa * ud2;
    if (lhs < rhs) return true;
    if (lhs > rhs) return false;
    int px = -dy, py = dx;
    if (px < 0 || (px == 0 && py < 0)) {
        px = -px;
        py = -py;
    }
    return Vxn * px + Vyn * py > 0;
}
bool cube_1x1(Vec2i caster, Vec2i aim, Vec2i t, int size, bool self) {
    const int lo = -((size - 1) / 2), hi = size / 2;
    if (!self) return t.x >= aim.x + lo && t.x <= aim.x + hi && t.y >= aim.y + lo && t.y <= aim.y + hi;
    const int dx = aim.x - caster.x, dy = aim.y - caster.y;
    if (std::abs(dx) >= std::abs(dy)) {
        const int x0 = dx > 0 ? caster.x + 1 : caster.x - size;
        return t.x >= x0 && t.x < x0 + size && t.y >= caster.y + lo && t.y <= caster.y + hi;
    }
    const int y0 = dy > 0 ? caster.y + 1 : caster.y - size;
    return t.y >= y0 && t.y < y0 + size && t.x >= caster.x + lo && t.x <= caster.x + hi;
}
bool disk(Vec2i centre, Vec2i t, int radius) {
    return std::max(std::abs(t.x - centre.x), std::abs(t.y - centre.y)) <= radius;
}
// Self-origin cube over its unclamped tile box. The square touches the footprint on the aim's
// dominant axis (a tie prefers x) and is centred across on the footprint centre. clip_box then
// keeps only chunk tiles. This is the pre-clamp membership, not Combat::area_preview.
struct CubeBox { int x0, x1, y0, y1; };
CubeBox self_cube_box(Vec2i anchor, int n, Vec2i aim, int size) {
    const int c2x = 2 * anchor.x + n - 1;
    const int c2y = 2 * anchor.y + n - 1;
    const int a2x = 2 * aim.x - c2x;
    const int a2y = 2 * aim.y - c2y;
    const int lo = -((size - 1) / 2);
    const int hi = size / 2;
    const int mid_x = c2x / 2;
    const int mid_y = c2y / 2;
    CubeBox box;
    if (std::abs(a2x) >= std::abs(a2y)) {
        const int left = a2x > 0 ? anchor.x + n : anchor.x - size;
        box.x0 = left;
        box.x1 = left + size - 1;
        box.y0 = mid_y + lo;
        box.y1 = mid_y + hi;
    } else {
        const int top = a2y > 0 ? anchor.y + n : anchor.y - size;
        box.y0 = top;
        box.y1 = top + size - 1;
        box.x0 = mid_x + lo;
        box.x1 = mid_x + hi;
    }
    return box;
}
std::vector<Vec2i> clip_box(CubeBox box) {
    std::vector<Vec2i> out;
    for (int y = box.y0; y <= box.y1; ++y)
        for (int x = box.x0; x <= box.x1; ++x)
            if (x >= 0 && y >= 0 && x < kMap && y < kMap) out.push_back({x, y});
    return out;
}
int box_count(CubeBox box) {
    if (box.x1 < box.x0 || box.y1 < box.y0) return 0;
    return (box.x1 - box.x0 + 1) * (box.y1 - box.y0 + 1);
}

std::vector<Vec2i> scan_1x1(AreaShape shape, int range_ft, int size_ft, int width_ft, Vec2i caster, Vec2i aim) {
    const int size = tiles_of(size_ft);
    const int width = std::max(1, tiles_of(width_ft));
    const bool self = range_ft == 0;
    std::vector<Vec2i> out;
    for (int y = 0; y < kMap; ++y)
        for (int x = 0; x < kMap; ++x) {
            const Vec2i t{x, y};
            bool in = false;
            switch (shape) {
                case AreaShape::Cone: in = cone_1x1(caster, aim, t, size); break;
                case AreaShape::Line: in = line_1x1(caster, aim, t, size, width); break;
                case AreaShape::Cube: in = cube_1x1(caster, aim, t, size, self); break;
                case AreaShape::Sphere:
                case AreaShape::Cylinder: in = disk(self ? caster : aim, t, size); break;
                default: break;
            }
            if (in) out.push_back(t);
        }
    return out;
}

struct Board {
    ecs::Registry reg;
    world::Chunk ch;
    std::optional<Combat> c;
    std::vector<Vec2i> at;
    Board(const ContentLibrary& lib, std::vector<Spawn> sp, std::vector<Vec2i> walls = {}) {
        for (const auto& s : sp) at.push_back({s.x, s.y});
        ch = arena(std::move(sp), std::move(walls));
        std::string err;
        c = Combat::create(reg, ch, lib, 1, &err);
        REQUIRE_MESSAGE(c, err);
    }
    CombatantId id(std::size_t i) const { return ch.spawns[i].stable_id; }
    const Combat& view() const { return *c; }
};
} // namespace

TEST_CASE("area preview: 1x1 cone, line, cube, sphere and cylinder match the documented tile set") {
    auto lib = preview_lib();
    Board b(lib, {{kFighter, 10, 10}});
    const CombatantId me = b.id(0);
    const Vec2i caster{10, 10};
    const uint64_t hash = b.view().hash();
    const uint64_t log = b.view().log_hash();
    const std::size_t events = b.view().events().size();

    // Hand list for a 15 ft cone aimed east: length 3, and 2*|dy| <= dx. Anchors the scan below.
    const std::vector<Vec2i> cone_east{{12, 9}, {13, 9}, {11, 10}, {12, 10}, {13, 10}, {12, 11}, {13, 11}};
    CHECK(scan_1x1(AreaShape::Cone, 0, 15, 0, caster, {11, 10}) == cone_east);
    // 15 ft cone aimed north: 2*|dx| <= -dy, dy < 0.
    const std::vector<Vec2i> cone_north{{9, 7}, {10, 7}, {11, 7}, {9, 8}, {10, 8}, {11, 8}, {10, 9}};
    CHECK(scan_1x1(AreaShape::Cone, 0, 15, 0, caster, {10, 9}) == cone_north);

    auto preview = [&](const rules5e::SpellDef& d, Vec2i aim, std::string* err = nullptr) {
        return b.view().area_preview(me, d, aim, err);
    };
    expect_tiles("cone east", preview(tmpl(AreaShape::Cone, 0, 15), {11, 10}), cone_east);
    expect_tiles("cone east, aim distance ignored", preview(tmpl(AreaShape::Cone, 0, 15), {18, 10}), cone_east);
    expect_tiles("cone north", preview(tmpl(AreaShape::Cone, 0, 15), {10, 9}), cone_north);
    // Diagonal: (12,8) is on the 15 ft cone toward (11,9); (14,7) is past the length.
    const auto diagonal = preview(tmpl(AreaShape::Cone, 0, 15), {11, 9});
    CHECK(std::find(diagonal.begin(), diagonal.end(), Vec2i{12, 8}) != diagonal.end());
    CHECK(std::find(diagonal.begin(), diagonal.end(), Vec2i{14, 7}) == diagonal.end());
    expect_tiles("cone diagonal", diagonal, scan_1x1(AreaShape::Cone, 0, 15, 0, caster, {11, 9}));
    expect_tiles("cone 30 east", preview(tmpl(AreaShape::Cone, 0, 30), {11, 10}),
                 scan_1x1(AreaShape::Cone, 0, 30, 0, caster, {11, 10}));

    const std::vector<Vec2i> line_east{{11, 10}, {12, 10}, {13, 10}, {14, 10}, {15, 10}, {16, 10}};
    CHECK(scan_1x1(AreaShape::Line, 0, 30, 5, caster, {12, 10}) == line_east);
    expect_tiles("line 30x5", preview(tmpl(AreaShape::Line, 0, 30, 5), {12, 10}), line_east);
    expect_tiles("line width 0 is one tile, same as width 5", preview(tmpl(AreaShape::Line, 0, 30, 0), {12, 10}), line_east);
    expect_tiles("line 30x10", preview(tmpl(AreaShape::Line, 0, 30, 10), {12, 10}),
                 {{11, 10}, {12, 10}, {13, 10}, {14, 10}, {15, 10}, {16, 10},
                  {11, 11}, {12, 11}, {13, 11}, {14, 11}, {15, 11}, {16, 11}});
    expect_tiles("line 30x15", preview(tmpl(AreaShape::Line, 0, 30, 15), {12, 10}),
                 scan_1x1(AreaShape::Line, 0, 30, 15, caster, {12, 10}));
    expect_tiles("line diagonal", preview(tmpl(AreaShape::Line, 0, 30, 5), {12, 8}),
                 {{16, 4}, {15, 5}, {14, 6}, {13, 7}, {12, 8}, {11, 9}});
    // A line is directional: a non-zero range does not move its origin onto the aim or shorten it.
    expect_tiles("line ignores range", preview(tmpl(AreaShape::Line, 5, 30, 5), {12, 10}), line_east);

    const auto cube = tmpl(AreaShape::Cube, 0, 15);
    expect_tiles("cube east", preview(cube, {11, 10}), scan_1x1(AreaShape::Cube, 0, 15, 0, caster, {11, 10}));
    expect_tiles("cube north", preview(cube, {10, 9}), scan_1x1(AreaShape::Cube, 0, 15, 0, caster, {10, 9}));
    expect_tiles("cube west", preview(cube, {9, 10}), scan_1x1(AreaShape::Cube, 0, 15, 0, caster, {9, 10}));
    expect_tiles("cube south", preview(cube, {10, 11}), scan_1x1(AreaShape::Cube, 0, 15, 0, caster, {10, 11}));
    // A diagonal tie prefers the x axis, so north-east is the east cube.
    expect_tiles("cube northeast is east", preview(cube, {11, 9}), preview(cube, {11, 10}));
    expect_tiles("point cube", preview(tmpl(AreaShape::Cube, 60, 10), {13, 11}),
                 scan_1x1(AreaShape::Cube, 60, 10, 0, caster, {13, 11}));

    const auto sphere = tmpl(AreaShape::Sphere, 0, 10);
    const auto self_disk = preview(sphere, {10, 11});
    expect_tiles("self sphere", self_disk, scan_1x1(AreaShape::Sphere, 0, 10, 0, caster, {10, 11}));
    CHECK(std::find(self_disk.begin(), self_disk.end(), caster) != self_disk.end());   // the caster's tile is inside
    expect_tiles("12 ft sphere quantizes to 10 ft", preview(tmpl(AreaShape::Sphere, 0, 12), {10, 11}),
                 preview(sphere, {10, 11}));
    expect_tiles("self cylinder ignores height", preview(tmpl(AreaShape::Cylinder, 0, 10, 0, 100), {10, 11}),
                 preview(sphere, {10, 11}));
    expect_tiles("point sphere", preview(tmpl(AreaShape::Sphere, 60, 20), {15, 10}),
                 scan_1x1(AreaShape::Sphere, 60, 20, 0, caster, {15, 10}));
    expect_tiles("point cylinder ignores height", preview(tmpl(AreaShape::Cylinder, 60, 20, 0, 40), {15, 10}),
                 preview(tmpl(AreaShape::Sphere, 60, 20), {15, 10}));

    CHECK(b.view().hash() == hash);
    CHECK(b.view().log_hash() == log);
    CHECK(b.view().events().size() == events);
    CHECK(preview(sphere, {10, 11}) == b.view().area_preview(me, sphere, {10, 11}));
}

TEST_CASE("area preview: the same aim rejections as area_targets, except an empty creature list") {
    auto lib = preview_lib();
    Board b(lib, {{kFighter, 10, 10}});
    const CombatantId me = b.id(0);
    const Combat& view = b.view();
    auto both = [&](const rules5e::SpellDef& d, Vec2i aim, const char* why) {
        std::string preview_err = "unset", target_err = "unset";
        CHECK(view.area_preview(me, d, aim, &preview_err).empty());
        CHECK(view.area_targets(me, d, aim, &target_err).empty());
        CHECK(preview_err == why);
        CHECK(target_err == why);
    };
    both(tmpl(AreaShape::None, 0, 15), {11, 10}, "spell has no area");
    {
        std::string preview_err, target_err;
        const auto cone = tmpl(AreaShape::Cone, 0, 15);
        CHECK(view.area_preview(0, cone, {11, 10}, &preview_err).empty());
        CHECK(view.area_targets(0, cone, {11, 10}, &target_err).empty());
        CHECK(preview_err == "bad caster");
        CHECK(target_err == "bad caster");
    }
    both(tmpl(AreaShape::Cone, 0, 15), {32, 10}, "aim tile out of bounds");
    both(tmpl(AreaShape::Sphere, 0, 10), {-1, 0}, "aim tile out of bounds");
    both(tmpl(AreaShape::Cone, 0, 15), {10, 10}, "aim must differ from the caster's tile");
    both(tmpl(AreaShape::Line, 0, 30, 5), {10, 10}, "aim must differ from the caster's tile");
    both(tmpl(AreaShape::Cube, 0, 15), {10, 10}, "aim must differ from the caster's tile");
    both(tmpl(AreaShape::Sphere, 20, 10), {15, 10}, "aim beyond range");
    both(tmpl(AreaShape::Cube, 20, 10), {15, 10}, "aim beyond range");

    // A self sphere may be aimed at the caster's own tile. The disk is still about the caster.
    // A success leaves *error alone, including a string the caller had already filled.
    std::string err;
    CHECK_FALSE(view.area_preview(me, tmpl(AreaShape::Sphere, 0, 10), {10, 10}, &err).empty());
    CHECK(err.empty());
    err = "stale";
    CHECK_FALSE(view.area_preview(me, tmpl(AreaShape::Sphere, 0, 10), {10, 11}, &err).empty());
    CHECK(err == "stale");
    // A rejected call with a null error pointer does not throw; a successful one leaves a fresh string empty.
    CHECK(view.area_preview(me, tmpl(AreaShape::Cone, 0, 15), {40, 40}).empty());
    CHECK_FALSE(view.area_preview(me, tmpl(AreaShape::Cone, 0, 15), {11, 10}).empty());

    // Nobody stands in a point sphere in the empty corner. The tiles are still the disk.
    // area_targets reports no creature; the preview does not.
    const auto far = tmpl(AreaShape::Sphere, 90, 5);
    const Vec2i corner{28, 28};
    err.clear();
    const auto tiles = view.area_preview(me, far, corner, &err);
    expect_tiles("empty corner", tiles, scan_1x1(AreaShape::Sphere, 90, 5, 0, {10, 10}, corner));
    CHECK(err.empty());
    std::string target_err;
    CHECK(view.area_targets(me, far, corner, &target_err).empty());
    CHECK(target_err == "no creature in the area");
    const auto self_targets = view.area_targets(me, tmpl(AreaShape::Sphere, 0, 10), {10, 11});
    CHECK(std::find(self_targets.begin(), self_targets.end(), me) == self_targets.end());
}

TEST_CASE("area preview: a 1x1 creature is hit exactly when its tile is in the preview") {
    auto lib = preview_lib();
    const Vec2i caster{10, 10};
    const auto cone = tmpl(AreaShape::Cone, 0, 15);
    const Vec2i aim{11, 10};
    const auto shape = scan_1x1(AreaShape::Cone, 0, 15, 0, caster, aim);
    std::vector<Spawn> sp{{kFighter, caster.x, caster.y}};
    std::vector<Vec2i> probes = shape;
    probes.push_back({13, 12});   // one step past the half-angle
    probes.push_back({14, 10});   // one step past the length
    probes.push_back({9, 10});    // behind the caster
    for (Vec2i t : probes) sp.push_back({kGoblin, t.x, t.y});
    Board b(lib, sp);
    const auto tiles = b.view().area_preview(b.id(0), cone, aim);
    expect_tiles("crowded cone", tiles, shape);
    std::vector<Vec2i> hit;
    std::string err;
    for (CombatantId id : b.view().area_targets(b.id(0), cone, aim, &err))
        for (std::size_t i = 1; i < b.at.size(); ++i)
            if (b.id(i) == id) hit.push_back(b.at[i]);
    CHECK(err.empty());
    std::sort(hit.begin(), hit.end(), [](Vec2i p, Vec2i q) { return p.y != q.y ? p.y < q.y : p.x < q.x; });
    expect_tiles("targets are the preview tiles", hit, shape);
}

TEST_CASE("area preview: line of sight punches the same holes area_targets uses") {
    auto lib = preview_lib();
    const auto cone = tmpl(AreaShape::Cone, 0, 30);
    Board open(lib, {{kFighter, 10, 10}});
    const auto clear = open.view().area_preview(open.id(0), cone, {13, 10});
    CHECK(std::find(clear.begin(), clear.end(), Vec2i{13, 10}) != clear.end());

    Board walled(lib, {{kFighter, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 13, 10}}, {{12, 10}});
    const auto blocked = walled.view().area_preview(walled.id(0), cone, {13, 10});
    CHECK(std::find(blocked.begin(), blocked.end(), Vec2i{11, 10}) != blocked.end());
    CHECK(std::find(blocked.begin(), blocked.end(), Vec2i{12, 10}) != blocked.end());   // the wall tile is the endpoint
    CHECK(std::find(blocked.begin(), blocked.end(), Vec2i{13, 10}) == blocked.end());
    std::string err;
    const auto ids = walled.view().area_targets(walled.id(0), cone, {13, 10}, &err);
    CHECK(err.empty());
    CHECK(ids.size() == 1);
    CHECK(ids[0] == walled.id(1));   // (11,10) is seen; (13,10) is not

    // Point origin: the aim itself has to be seen. A 1x1 caster cannot see past the wall; the preview is empty.
    const auto ball = tmpl(AreaShape::Sphere, 60, 10);
    err = "unset";
    CHECK(walled.view().area_preview(walled.id(0), ball, {15, 10}, &err).empty());
    CHECK(err == "aim not in line of sight");
}

TEST_CASE("area preview: footprints use the caster's centre, except a line which starts at the front edge") {
    auto lib = preview_lib();
    // Self sphere, radius 5 ft, is the footprint plus its adjacent ring (rect_distance), corners included.
    {
        Board b(lib, {{"t.large", 10, 10}});
        const auto got = b.view().area_preview(b.id(0), tmpl(AreaShape::Sphere, 0, 5), {12, 10});
        std::vector<Vec2i> exp;
        for (int y = 0; y < kMap; ++y)
            for (int x = 0; x < kMap; ++x)
                if (rect_distance({10, 10}, 2, {x, y}, 1) <= 1) exp.push_back({x, y});
        expect_tiles("large self sphere", got, exp);
        // A point sphere of the same radius centred on the anchor is a different set: (12,11) touches the
        // footprint but is two tiles from the anchor. range_ft is what selects which one.
        const auto point = b.view().area_preview(b.id(0), tmpl(AreaShape::Sphere, 30, 5), {10, 10});
        CHECK(std::find(got.begin(), got.end(), Vec2i{12, 11}) != got.end());
        CHECK(std::find(point.begin(), point.end(), Vec2i{12, 11}) == point.end());
        expect_tiles("point sphere on the anchor", point, scan_1x1(AreaShape::Sphere, 30, 5, 0, {10, 10}, {10, 10}));
        expect_tiles("large cylinder ignores height",
                     b.view().area_preview(b.id(0), tmpl(AreaShape::Cylinder, 0, 5, 0, 40), {12, 10}), exp);
    }
    // 15 ft cube east of a 2x2: x 12..14, y 9..11. A 4x4's south cube is x 10..12, y 14..16.
    {
        Board b(lib, {{"t.large", 10, 10}});
        std::vector<Vec2i> exp;
        for (int y = 9; y <= 11; ++y)
            for (int x = 12; x <= 14; ++x) exp.push_back({x, y});
        expect_tiles("large cube east", b.view().area_preview(b.id(0), tmpl(AreaShape::Cube, 0, 15), {12, 10}), exp);
    }
    {
        Board b(lib, {{"t.gargantuan", 10, 10}});
        std::vector<Vec2i> exp;
        for (int y = 14; y <= 16; ++y)
            for (int x = 10; x <= 12; ++x) exp.push_back({x, y});
        expect_tiles("gargantuan cube south", b.view().area_preview(b.id(0), tmpl(AreaShape::Cube, 0, 15), {11, 14}), exp);
    }
    // Huge cone, 30 ft east from the centre tile (11,11). Pins from the footprint hand check, not a full listing.
    {
        const std::vector<Vec2i> pins{{13, 11}, {17, 11}, {17, 8}, {18, 11}, {17, 7}, {9, 11}};
        const std::vector<Vec2i> inside{{13, 11}, {17, 11}, {17, 8}};
        std::vector<Spawn> sp{{"t.huge", 10, 10}};
        for (Vec2i t : pins) sp.push_back({kGoblin, t.x, t.y});
        Board b(lib, sp);
        const auto cone = tmpl(AreaShape::Cone, 0, 30);
        const auto tiles = b.view().area_preview(b.id(0), cone, {13, 11});
        for (Vec2i t : inside) CHECK(std::find(tiles.begin(), tiles.end(), t) != tiles.end());
        for (Vec2i t : pins)
            if (std::find(inside.begin(), inside.end(), t) == inside.end())
                CHECK(std::find(tiles.begin(), tiles.end(), t) == tiles.end());
        std::vector<Vec2i> hit;
        for (CombatantId id : b.view().area_targets(b.id(0), cone, {13, 11}))
            for (std::size_t i = 1; i < b.at.size(); ++i)
                if (b.id(i) == id) hit.push_back(b.at[i]);
        std::sort(hit.begin(), hit.end(), [](Vec2i p, Vec2i q) { return p.y != q.y ? p.y < q.y : p.x < q.x; });
        std::vector<Vec2i> exp = inside;
        std::sort(exp.begin(), exp.end(), [](Vec2i p, Vec2i q) { return p.y != q.y ? p.y < q.y : p.x < q.x; });
        expect_tiles("huge cone probes", hit, exp);
    }
    // Gargantuan 30x5 line aimed east on the cube centre row. Length is six tiles past the front edge.
    {
        const std::vector<Vec2i> inside{{14, 11}, {15, 11}, {16, 11}, {17, 11}, {18, 11}, {19, 11}};
        const std::vector<Vec2i> outside{{17, 10}, {20, 11}};
        std::vector<Spawn> sp{{"t.gargantuan", 10, 10}};
        for (Vec2i t : inside) sp.push_back({kGoblin, t.x, t.y});
        for (Vec2i t : outside) sp.push_back({kGoblin, t.x, t.y});
        Board b(lib, sp);
        const auto line = tmpl(AreaShape::Line, 0, 30, 5);
        const auto tiles = b.view().area_preview(b.id(0), line, {14, 11});
        expect_tiles("gargantuan line east", tiles, inside);
        for (Vec2i t : outside) CHECK(std::find(tiles.begin(), tiles.end(), t) == tiles.end());
        CHECK(b.view().area_targets(b.id(0), line, {14, 11}).size() == inside.size());
    }
}

TEST_CASE("area preview: a partly covered footprint is one target, and the map edge clips the disk") {
    auto lib = preview_lib();
    {
        Board b(lib, {{kFighter, 10, 10}, {"t.gargantuan", 20, 10}});
        const auto ball = tmpl(AreaShape::Sphere, 120, 10);
        const auto tiles = b.view().area_preview(b.id(0), ball, {18, 10});
        CHECK(std::find(tiles.begin(), tiles.end(), Vec2i{20, 10}) != tiles.end());
        CHECK(std::find(tiles.begin(), tiles.end(), Vec2i{21, 10}) == tiles.end());
        const auto ids = b.view().area_targets(b.id(0), ball, {18, 10});
        CHECK(ids.size() == 1);
        CHECK(ids[0] == b.id(1));
    }
    {
        Board b(lib, {{kFighter, 0, 0}});
        const auto got = b.view().area_preview(b.id(0), tmpl(AreaShape::Sphere, 0, 10), {1, 0});
        std::vector<Vec2i> exp;
        for (int y = 0; y <= 2; ++y)
            for (int x = 0; x <= 2; ++x) exp.push_back({x, y});
        expect_tiles("corner sphere", got, exp);
        for (Vec2i t : got) CHECK(t.x >= 0);
    }
    // A 2x2 still sees an aim the anchor's line cannot, so the point sphere is the disk about that aim.
    {
        Board blocked(lib, {{"t.large", 10, 10}}, {{12, 10}});
        std::string err;
        const auto disk = blocked.view().area_preview(blocked.id(0), tmpl(AreaShape::Sphere, 90, 5), {16, 10}, &err);
        CHECK(err.empty());
        expect_tiles("large caster sees the aim", disk, scan_1x1(AreaShape::Sphere, 90, 5, 0, {10, 10}, {16, 10}));
        Board small(lib, {{kFighter, 10, 10}}, {{12, 10}});
        err = "unset";
        CHECK(small.view().area_preview(small.id(0), tmpl(AreaShape::Sphere, 90, 5), {16, 10}, &err).empty());
        CHECK(err == "aim not in line of sight");
    }
}

TEST_CASE("area preview: a scan clamped to the grid matches the unclamped in-bounds tiles") {
    auto lib = preview_lib();
    // 15 ft cube west of a caster on column 1. The unclamped square is x -2..0, y 9..11.
    // Aim (0, 10) stays on the map; the two columns past the edge do not.
    {
        const Vec2i anchor{1, 10};
        const Vec2i aim{0, 10};
        const CubeBox box = self_cube_box(anchor, 1, aim, 3);
        CHECK(box.x0 < 0);
        CHECK(box_count(box) > 3);
        const std::vector<Vec2i> exp = clip_box(box);
        const std::vector<Vec2i> hand{{0, 9}, {0, 10}, {0, 11}};
        expect_tiles("hand list is the clipped unclamped box", exp, hand);
        CHECK(scan_1x1(AreaShape::Cube, 0, 15, 0, anchor, aim) == exp);

        Board b(lib, {{kFighter, anchor.x, anchor.y}, {kGoblin, 0, 9}, {kGoblin, 0, 10}, {kGoblin, 0, 12}, {kGoblin, 2, 10}});
        const uint64_t hash = b.view().hash();
        const uint64_t log = b.view().log_hash();
        const std::size_t events = b.view().events().size();
        const auto cube = tmpl(AreaShape::Cube, 0, 15);
        std::string part_err;
        expect_tiles("partly off cube", b.view().area_preview(b.id(0), cube, aim, &part_err), exp);
        CHECK(part_err.empty());
        std::vector<CombatantId> exp_ids;
        for (std::size_t i = 1; i < b.at.size(); ++i)
            if (std::find(exp.begin(), exp.end(), b.at[i]) != exp.end()) exp_ids.push_back(b.id(i));
        CHECK(exp_ids.size() == 2);
        std::string target_err;
        CHECK(b.view().area_targets(b.id(0), cube, aim, &target_err) == exp_ids);
        CHECK(target_err.empty());
        CHECK(b.view().hash() == hash);
        CHECK(b.view().log_hash() == log);
        CHECK(b.view().events().size() == events);
    }
    // A 2x2 on the east edge can aim at its own east tile. The 15 ft cube then starts at x = 32,
    // entirely past the chunk. A 1x1 cannot: aiming further east would leave the map.
    {
        const Vec2i anchor{30, 10};
        const Vec2i aim{31, 10};
        const CubeBox box = self_cube_box(anchor, 2, aim, 3);
        CHECK(box.x0 >= kMap);
        CHECK(box_count(box) > 0);
        const std::vector<Vec2i> exp = clip_box(box);
        CHECK(exp.empty());

        Board b(lib, {{"t.large", anchor.x, anchor.y}, {kGoblin, 29, 10}, {kGoblin, 31, 9}});
        const uint64_t hash = b.view().hash();
        const uint64_t log = b.view().log_hash();
        const std::size_t events = b.view().events().size();
        const auto cube = tmpl(AreaShape::Cube, 0, 15);
        std::string full_err;
        expect_tiles("fully off cube", b.view().area_preview(b.id(0), cube, aim, &full_err), exp);
        CHECK(full_err.empty());
        std::string target_err = "unset";
        CHECK(b.view().area_targets(b.id(0), cube, aim, &target_err).empty());
        CHECK(target_err == "no creature in the area");
        CHECK(b.view().hash() == hash);
        CHECK(b.view().log_hash() == log);
        CHECK(b.view().events().size() == events);
    }
}

TEST_CASE("area preview: line tiles start at the front edge for Medium through Gargantuan") {
    auto lib = preview_lib();
    auto caster_id = [](int n) -> const char* {
        return n == 1 ? kFighter : n == 2 ? "t.large" : n == 3 ? "t.huge" : "t.gargantuan";
    };
    struct Row {
        int n;
        int width_ft;
        const char* dir;
        Vec2i aim;
        std::vector<Vec2i> tiles;
    };
    const Row rows[] = {
        {1, 5, "E", {12, 10}, {{11, 10}, {12, 10}, {13, 10}, {14, 10}, {15, 10}, {16, 10}}},
        {1, 5, "N", {10, 9}, {{10, 4}, {10, 5}, {10, 6}, {10, 7}, {10, 8}, {10, 9}}},
        {1, 5, "W", {9, 10}, {{4, 10}, {5, 10}, {6, 10}, {7, 10}, {8, 10}, {9, 10}}},
        {1, 5, "S", {10, 11}, {{10, 11}, {10, 12}, {10, 13}, {10, 14}, {10, 15}, {10, 16}}},
        {1, 5, "NE", {12, 8}, {{16, 4}, {15, 5}, {14, 6}, {13, 7}, {12, 8}, {11, 9}}},
        {1, 5, "NW", {8, 8}, {{4, 4}, {5, 5}, {6, 6}, {7, 7}, {8, 8}, {9, 9}}},
        {1, 5, "SE", {12, 12}, {{11, 11}, {12, 12}, {13, 13}, {14, 14}, {15, 15}, {16, 16}}},
        {1, 5, "SW", {8, 12}, {{9, 11}, {8, 12}, {7, 13}, {6, 14}, {5, 15}, {4, 16}}},
        {1, 5, "OFF", {13, 9}, {{15, 8}, {16, 8}, {12, 9}, {13, 9}, {14, 9}, {11, 10}}},
        {1, 10, "E", {12, 10}, {{11, 10}, {12, 10}, {13, 10}, {14, 10}, {15, 10}, {16, 10}, {11, 11}, {12, 11}, {13, 11}, {14, 11}, {15, 11}, {16, 11}}},
        {1, 10, "N", {10, 9}, {{10, 4}, {11, 4}, {10, 5}, {11, 5}, {10, 6}, {11, 6}, {10, 7}, {11, 7}, {10, 8}, {11, 8}, {10, 9}, {11, 9}}},
        {1, 10, "W", {9, 10}, {{4, 10}, {5, 10}, {6, 10}, {7, 10}, {8, 10}, {9, 10}, {4, 11}, {5, 11}, {6, 11}, {7, 11}, {8, 11}, {9, 11}}},
        {1, 10, "S", {10, 11}, {{10, 11}, {11, 11}, {10, 12}, {11, 12}, {10, 13}, {11, 13}, {10, 14}, {11, 14}, {10, 15}, {11, 15}, {10, 16}, {11, 16}}},
        {1, 10, "NE", {12, 8}, {{15, 4}, {16, 4}, {14, 5}, {15, 5}, {13, 6}, {14, 6}, {12, 7}, {13, 7}, {11, 8}, {12, 8}, {10, 9}, {11, 9}}},
        {1, 10, "NW", {8, 8}, {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {7, 6}, {7, 7}, {8, 7}, {8, 8}, {9, 8}, {9, 9}, {10, 9}}},
        {1, 10, "SE", {12, 12}, {{10, 11}, {11, 11}, {11, 12}, {12, 12}, {12, 13}, {13, 13}, {13, 14}, {14, 14}, {14, 15}, {15, 15}, {15, 16}, {16, 16}}},
        {1, 10, "SW", {8, 12}, {{9, 11}, {10, 11}, {8, 12}, {9, 12}, {7, 13}, {8, 13}, {6, 14}, {7, 14}, {5, 15}, {6, 15}, {4, 16}, {5, 16}}},
        {1, 10, "OFF", {13, 9}, {{13, 8}, {14, 8}, {15, 8}, {16, 8}, {11, 9}, {12, 9}, {13, 9}, {14, 9}, {15, 9}, {16, 9}, {11, 10}, {12, 10}, {13, 10}}},
        {2, 5, "E", {12, 10}, {{12, 10}, {13, 10}, {14, 10}, {15, 10}, {16, 10}, {17, 10}}},
        {2, 5, "N", {10, 9}, {{10, 4}, {10, 5}, {10, 6}, {10, 7}, {10, 8}, {10, 9}}},
        {2, 5, "W", {9, 10}, {{4, 10}, {5, 10}, {6, 10}, {7, 10}, {8, 10}, {9, 10}}},
        {2, 5, "S", {10, 12}, {{10, 12}, {10, 13}, {10, 14}, {10, 15}, {10, 16}, {10, 17}}},
        {2, 5, "NE", {12, 8}, {{17, 4}, {16, 5}, {15, 6}, {14, 7}, {13, 8}, {12, 9}}},
        {2, 5, "OFF", {13, 9}, {{15, 8}, {16, 8}, {17, 8}, {12, 9}, {13, 9}, {14, 9}}},
        {2, 10, "E", {12, 10}, {{12, 10}, {13, 10}, {14, 10}, {15, 10}, {16, 10}, {17, 10}, {12, 11}, {13, 11}, {14, 11}, {15, 11}, {16, 11}, {17, 11}}},
        {2, 10, "N", {10, 9}, {{10, 4}, {11, 4}, {10, 5}, {11, 5}, {10, 6}, {11, 6}, {10, 7}, {11, 7}, {10, 8}, {11, 8}, {10, 9}, {11, 9}}},
        {2, 10, "W", {9, 10}, {{4, 10}, {5, 10}, {6, 10}, {7, 10}, {8, 10}, {9, 10}, {4, 11}, {5, 11}, {6, 11}, {7, 11}, {8, 11}, {9, 11}}},
        {2, 10, "S", {10, 12}, {{10, 12}, {11, 12}, {10, 13}, {11, 13}, {10, 14}, {11, 14}, {10, 15}, {11, 15}, {10, 16}, {11, 16}, {10, 17}, {11, 17}}},
        {2, 10, "NE", {12, 8}, {{16, 4}, {17, 4}, {15, 5}, {16, 5}, {14, 6}, {15, 6}, {13, 7}, {14, 7}, {12, 8}, {13, 8}, {11, 9}, {12, 9}}},
        {2, 10, "NW", {8, 8}, {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {7, 6}, {7, 7}, {8, 7}, {8, 8}, {9, 8}, {9, 9}, {10, 9}}},
        {2, 10, "SE", {12, 12}, {{11, 12}, {12, 12}, {12, 13}, {13, 13}, {13, 14}, {14, 14}, {14, 15}, {15, 15}, {15, 16}, {16, 16}, {16, 17}, {17, 17}}},
        {2, 10, "SW", {8, 12}, {{9, 12}, {10, 12}, {8, 13}, {9, 13}, {7, 14}, {8, 14}, {6, 15}, {7, 15}, {5, 16}, {6, 16}, {4, 17}, {5, 17}}},
        {2, 10, "OFF", {13, 9}, {{16, 7}, {13, 8}, {14, 8}, {15, 8}, {16, 8}, {17, 8}, {12, 9}, {13, 9}, {14, 9}, {15, 9}, {16, 9}, {12, 10}, {13, 10}}},
        {3, 5, "E", {13, 11}, {{13, 11}, {14, 11}, {15, 11}, {16, 11}, {17, 11}, {18, 11}}},
        {3, 5, "N", {11, 9}, {{11, 4}, {11, 5}, {11, 6}, {11, 7}, {11, 8}, {11, 9}}},
        {3, 5, "W", {9, 11}, {{4, 11}, {5, 11}, {6, 11}, {7, 11}, {8, 11}, {9, 11}}},
        {3, 5, "S", {11, 13}, {{11, 13}, {11, 14}, {11, 15}, {11, 16}, {11, 17}, {11, 18}}},
        {3, 5, "NE", {13, 9}, {{18, 4}, {17, 5}, {16, 6}, {15, 7}, {14, 8}, {13, 9}}},
        {3, 5, "OFF", {14, 10}, {{16, 9}, {17, 9}, {18, 9}, {13, 10}, {14, 10}, {15, 10}}},
        {3, 10, "E", {13, 11}, {{13, 11}, {14, 11}, {15, 11}, {16, 11}, {17, 11}, {18, 11}, {13, 12}, {14, 12}, {15, 12}, {16, 12}, {17, 12}, {18, 12}}},
        {3, 10, "N", {11, 9}, {{11, 4}, {12, 4}, {11, 5}, {12, 5}, {11, 6}, {12, 6}, {11, 7}, {12, 7}, {11, 8}, {12, 8}, {11, 9}, {12, 9}}},
        {3, 10, "W", {9, 11}, {{4, 11}, {5, 11}, {6, 11}, {7, 11}, {8, 11}, {9, 11}, {4, 12}, {5, 12}, {6, 12}, {7, 12}, {8, 12}, {9, 12}}},
        {3, 10, "S", {11, 13}, {{11, 13}, {12, 13}, {11, 14}, {12, 14}, {11, 15}, {12, 15}, {11, 16}, {12, 16}, {11, 17}, {12, 17}, {11, 18}, {12, 18}}},
        {3, 10, "NE", {13, 9}, {{17, 4}, {18, 4}, {16, 5}, {17, 5}, {15, 6}, {16, 6}, {14, 7}, {15, 7}, {13, 8}, {14, 8}, {12, 9}, {13, 9}}},
        {3, 10, "NW", {9, 9}, {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {7, 6}, {7, 7}, {8, 7}, {8, 8}, {9, 8}, {9, 9}, {10, 9}}},
        {3, 10, "SE", {13, 13}, {{12, 13}, {13, 13}, {13, 14}, {14, 14}, {14, 15}, {15, 15}, {15, 16}, {16, 16}, {16, 17}, {17, 17}, {17, 18}, {18, 18}}},
        {3, 10, "SW", {9, 13}, {{9, 13}, {10, 13}, {8, 14}, {9, 14}, {7, 15}, {8, 15}, {6, 16}, {7, 16}, {5, 17}, {6, 17}, {4, 18}, {5, 18}}},
        {3, 10, "OFF", {14, 10}, {{17, 8}, {14, 9}, {15, 9}, {16, 9}, {17, 9}, {18, 9}, {13, 10}, {14, 10}, {15, 10}, {16, 10}, {17, 10}, {13, 11}, {14, 11}}},
        {4, 5, "E", {14, 11}, {{14, 11}, {15, 11}, {16, 11}, {17, 11}, {18, 11}, {19, 11}}},
        {4, 5, "N", {11, 9}, {{11, 4}, {11, 5}, {11, 6}, {11, 7}, {11, 8}, {11, 9}}},
        {4, 5, "W", {9, 11}, {{4, 11}, {5, 11}, {6, 11}, {7, 11}, {8, 11}, {9, 11}}},
        {4, 5, "S", {11, 14}, {{11, 14}, {11, 15}, {11, 16}, {11, 17}, {11, 18}, {11, 19}}},
        {4, 5, "NE", {13, 9}, {{19, 4}, {18, 5}, {17, 6}, {16, 7}, {15, 8}, {14, 9}}},
        {4, 5, "OFF", {14, 10}, {{19, 8}, {16, 9}, {17, 9}, {18, 9}, {14, 10}, {15, 10}}},
        {4, 10, "E", {14, 11}, {{14, 11}, {15, 11}, {16, 11}, {17, 11}, {18, 11}, {19, 11}, {14, 12}, {15, 12}, {16, 12}, {17, 12}, {18, 12}, {19, 12}}},
        {4, 10, "N", {11, 9}, {{11, 4}, {12, 4}, {11, 5}, {12, 5}, {11, 6}, {12, 6}, {11, 7}, {12, 7}, {11, 8}, {12, 8}, {11, 9}, {12, 9}}},
        {4, 10, "W", {9, 11}, {{4, 11}, {5, 11}, {6, 11}, {7, 11}, {8, 11}, {9, 11}, {4, 12}, {5, 12}, {6, 12}, {7, 12}, {8, 12}, {9, 12}}},
        {4, 10, "S", {11, 14}, {{11, 14}, {12, 14}, {11, 15}, {12, 15}, {11, 16}, {12, 16}, {11, 17}, {12, 17}, {11, 18}, {12, 18}, {11, 19}, {12, 19}}},
        {4, 10, "NE", {13, 9}, {{18, 4}, {19, 4}, {17, 5}, {18, 5}, {16, 6}, {17, 6}, {15, 7}, {16, 7}, {14, 8}, {15, 8}, {13, 9}, {14, 9}}},
        {4, 10, "NW", {9, 9}, {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {7, 6}, {7, 7}, {8, 7}, {8, 8}, {9, 8}, {9, 9}, {10, 9}}},
        {4, 10, "SE", {15, 15}, {{13, 14}, {14, 14}, {14, 15}, {15, 15}, {15, 16}, {16, 16}, {16, 17}, {17, 17}, {17, 18}, {18, 18}, {18, 19}, {19, 19}}},
        {4, 10, "SW", {9, 13}, {{9, 14}, {10, 14}, {8, 15}, {9, 15}, {7, 16}, {8, 16}, {6, 17}, {7, 17}, {5, 18}, {6, 18}, {4, 19}, {5, 19}}},
        {4, 10, "OFF", {14, 10}, {{17, 8}, {18, 8}, {19, 8}, {14, 9}, {15, 9}, {16, 9}, {17, 9}, {18, 9}, {19, 9}, {14, 10}, {15, 10}, {16, 10}, {17, 10}, {14, 11}}},
    };
    const Vec2i anchor{10, 10};
    for (const Row& row : rows) {
        std::vector<Spawn> sp{{caster_id(row.n), anchor.x, anchor.y}};
        for (Vec2i t : row.tiles) sp.push_back({kGoblin, t.x, t.y});
        std::vector<Vec2i> misses;
        auto known = [&](Vec2i t) {
            if (t.x >= anchor.x && t.x < anchor.x + row.n && t.y >= anchor.y && t.y < anchor.y + row.n) return true;
            for (Vec2i e : row.tiles)
                if (e == t) return true;
            for (Vec2i m : misses)
                if (m == t) return true;
            return false;
        };
        for (Vec2i t : row.tiles) {
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    Vec2i q{t.x + dx, t.y + dy};
                    if (q.x < 0 || q.y < 0 || q.x >= kMap || q.y >= kMap || known(q)) continue;
                    misses.push_back(q);
                    sp.push_back({kGoblin, q.x, q.y});
                }
        }
        Board b(lib, sp);
        const auto line = tmpl(AreaShape::Line, 0, 30, row.width_ft);
        const auto tiles = b.view().area_preview(b.id(0), line, row.aim);
        const std::string what = std::string("line n=") + std::to_string(row.n) + " w=" + std::to_string(row.width_ft) + " " + row.dir;
        expect_tiles(what, tiles, row.tiles);
        for (Vec2i t : tiles) {
            const bool on_caster = t.x >= anchor.x && t.x < anchor.x + row.n && t.y >= anchor.y && t.y < anchor.y + row.n;
            CHECK_FALSE(on_caster);
        }
        if (std::string(row.dir) == "E") {
            int max_x = tiles.front().x;
            for (Vec2i t : tiles) max_x = std::max(max_x, t.x);
            CHECK(max_x == anchor.x + row.n + 5);   // 30 ft = 6 tiles past the front edge
        }
        std::vector<Vec2i> hit;
        std::string err;
        for (CombatantId id : b.view().area_targets(b.id(0), line, row.aim, &err))
            for (std::size_t i = 1; i < b.at.size(); ++i)
                if (b.id(i) == id) hit.push_back(b.at[i]);
        CHECK(err.empty());
        std::sort(hit.begin(), hit.end(), [](Vec2i p, Vec2i q) { return p.y != q.y ? p.y < q.y : p.x < q.x; });
        expect_tiles(what + " targets", hit, row.tiles);
        for (Vec2i m : misses)
            CHECK(std::find(hit.begin(), hit.end(), m) == hit.end());
    }
}

TEST_CASE("area preview: a line aim on any caster footprint tile is refused") {
    auto lib = preview_lib();
    Board large(lib, {{"t.large", 10, 10}});
    Board garg(lib, {{"t.gargantuan", 10, 10}});
    const auto line = tmpl(AreaShape::Line, 0, 30, 5);
    auto refused = [&](const Combat& view, CombatantId id, Vec2i aim) {
        std::string err = "unset";
        CHECK(view.area_preview(id, line, aim, &err).empty());
        CHECK(err == "aim must differ from the caster's tile");
        err = "unset";
        CHECK(view.area_targets(id, line, aim, &err).empty());
        CHECK(err == "aim must differ from the caster's tile");
    };
    refused(large.view(), large.id(0), {10, 10});
    refused(large.view(), large.id(0), {11, 10});
    refused(large.view(), large.id(0), {10, 11});
    refused(large.view(), large.id(0), {11, 11});
    refused(garg.view(), garg.id(0), {12, 12});
    std::string err;
    CHECK_FALSE(large.view().area_preview(large.id(0), line, {12, 10}, &err).empty());
}

TEST_CASE("area preview: even line footprints on negative anchors use the lower centre tile") {
    auto lib = preview_lib();
    // World tiles on chunk (-1,-1): local = world + 32. The single-chunk overload is local, so this
    // board uses the multi-chunk create and absolute coordinates.
    auto world_board = [&](const char* caster, Vec2i anchor) {
        world::Chunk c{};
        c.coord = {-1, -1, 0};
        c.origin = world::Chunk::Origin::Handcrafted;
        c.palette = {"", "floor", "wall"};
        for (auto& cell : c.layers[0]) cell.tile = 1;
        const Vec2i local{anchor.x + 32, anchor.y + 32};
        c.spawns.push_back({caster, local, world::spawn_stable_id(c.coord, 0), ""});
        c.content_hash = world::compute_content_hash(c);
        return c;
    };
    struct Row {
        int n;
        int width_ft;
        const char* dir;
        Vec2i aim;
        std::vector<Vec2i> tiles;
    };
    const Row rows[] = {
        {2, 5, "E", {-8, -10}, {{-8, -10}, {-7, -10}, {-6, -10}, {-5, -10}, {-4, -10}, {-3, -10}}},
        {2, 5, "W", {-11, -10}, {{-16, -10}, {-15, -10}, {-14, -10}, {-13, -10}, {-12, -10}, {-11, -10}}},
        {2, 5, "N", {-10, -11}, {{-10, -16}, {-10, -15}, {-10, -14}, {-10, -13}, {-10, -12}, {-10, -11}}},
        {2, 5, "S", {-10, -8}, {{-10, -8}, {-10, -7}, {-10, -6}, {-10, -5}, {-10, -4}, {-10, -3}}},
        {2, 5, "NE", {-8, -12}, {{-3, -16}, {-4, -15}, {-5, -14}, {-6, -13}, {-7, -12}, {-8, -11}}},
        {2, 10, "E", {-8, -10}, {{-8, -10}, {-7, -10}, {-6, -10}, {-5, -10}, {-4, -10}, {-3, -10}, {-8, -9}, {-7, -9}, {-6, -9}, {-5, -9}, {-4, -9}, {-3, -9}}},
        {2, 10, "W", {-11, -10}, {{-16, -10}, {-15, -10}, {-14, -10}, {-13, -10}, {-12, -10}, {-11, -10}, {-16, -9}, {-15, -9}, {-14, -9}, {-13, -9}, {-12, -9}, {-11, -9}}},
        {2, 10, "N", {-10, -11}, {{-10, -16}, {-9, -16}, {-10, -15}, {-9, -15}, {-10, -14}, {-9, -14}, {-10, -13}, {-9, -13}, {-10, -12}, {-9, -12}, {-10, -11}, {-9, -11}}},
        {2, 10, "S", {-10, -8}, {{-10, -8}, {-9, -8}, {-10, -7}, {-9, -7}, {-10, -6}, {-9, -6}, {-10, -5}, {-9, -5}, {-10, -4}, {-9, -4}, {-10, -3}, {-9, -3}}},
        {2, 10, "NE", {-8, -12}, {{-4, -16}, {-3, -16}, {-5, -15}, {-4, -15}, {-6, -14}, {-5, -14}, {-7, -13}, {-6, -13}, {-8, -12}, {-7, -12}, {-9, -11}, {-8, -11}}},
        {4, 5, "E", {-6, -9}, {{-6, -9}, {-5, -9}, {-4, -9}, {-3, -9}, {-2, -9}, {-1, -9}}},
        {4, 5, "W", {-11, -9}, {{-16, -9}, {-15, -9}, {-14, -9}, {-13, -9}, {-12, -9}, {-11, -9}}},
        {4, 5, "N", {-9, -11}, {{-9, -16}, {-9, -15}, {-9, -14}, {-9, -13}, {-9, -12}, {-9, -11}}},
        {4, 5, "S", {-9, -6}, {{-9, -6}, {-9, -5}, {-9, -4}, {-9, -3}, {-9, -2}, {-9, -1}}},
        {4, 5, "NE", {-7, -11}, {{-1, -16}, {-2, -15}, {-3, -14}, {-4, -13}, {-5, -12}, {-6, -11}}},
        {4, 10, "E", {-6, -9}, {{-6, -9}, {-5, -9}, {-4, -9}, {-3, -9}, {-2, -9}, {-1, -9}, {-6, -8}, {-5, -8}, {-4, -8}, {-3, -8}, {-2, -8}, {-1, -8}}},
        {4, 10, "W", {-11, -9}, {{-16, -9}, {-15, -9}, {-14, -9}, {-13, -9}, {-12, -9}, {-11, -9}, {-16, -8}, {-15, -8}, {-14, -8}, {-13, -8}, {-12, -8}, {-11, -8}}},
        {4, 10, "N", {-9, -11}, {{-9, -16}, {-8, -16}, {-9, -15}, {-8, -15}, {-9, -14}, {-8, -14}, {-9, -13}, {-8, -13}, {-9, -12}, {-8, -12}, {-9, -11}, {-8, -11}}},
        {4, 10, "S", {-9, -6}, {{-9, -6}, {-8, -6}, {-9, -5}, {-8, -5}, {-9, -4}, {-8, -4}, {-9, -3}, {-8, -3}, {-9, -2}, {-8, -2}, {-9, -1}, {-8, -1}}},
        {4, 10, "NE", {-7, -11}, {{-2, -16}, {-1, -16}, {-3, -15}, {-2, -15}, {-4, -14}, {-3, -14}, {-5, -13}, {-4, -13}, {-6, -12}, {-5, -12}, {-7, -11}, {-6, -11}}},
    };
    const Vec2i anchor{-10, -10};
    for (const Row& row : rows) {
        const char* caster = row.n == 2 ? "t.large" : "t.gargantuan";
        world::Chunk ch = world_board(caster, anchor);
        ecs::Registry reg;
        std::string err;
        const world::Chunk* chunks[] = {&ch};
        auto combat = Combat::create(reg, std::span<const world::Chunk* const>(chunks), lib, 1, &err);
        REQUIRE_MESSAGE(combat, err);
        const auto line = tmpl(AreaShape::Line, 0, 30, row.width_ft);
        const auto tiles = combat->area_preview(ch.spawns[0].stable_id, line, row.aim);
        const std::string what = std::string("neg line n=") + std::to_string(row.n) + " w=" + std::to_string(row.width_ft) + " " + row.dir;
        expect_tiles(what, tiles, row.tiles);
        // The old truncating centre put a 5-ft east band on the upper row. That row is outside this set.
        if (row.n == 2 && row.width_ft == 5 && std::string(row.dir) == "E") {
            CHECK(std::find(tiles.begin(), tiles.end(), Vec2i{-8, -9}) == tiles.end());
        }
    }
    // Aiming at the lower centre tile is refused. The truncating centre would have named (-9,-9) instead.
    {
        world::Chunk ch = world_board("t.large", anchor);
        ecs::Registry reg;
        std::string err;
        const world::Chunk* chunks[] = {&ch};
        auto combat = Combat::create(reg, std::span<const world::Chunk* const>(chunks), lib, 1, &err);
        REQUIRE_MESSAGE(combat, err);
        std::string preview_err = "unset";
        CHECK(combat->area_preview(ch.spawns[0].stable_id, tmpl(AreaShape::Line, 0, 30, 5), {-10, -10}, &preview_err).empty());
        CHECK(preview_err == "aim must differ from the caster's tile");
        preview_err = "unset";
        CHECK(combat->area_preview(ch.spawns[0].stable_id, tmpl(AreaShape::Line, 0, 30, 5), {-9, -9}, &preview_err).empty());
        CHECK(preview_err == "aim must differ from the caster's tile");
        preview_err = "unset";
        CHECK(combat->area_preview(ch.spawns[0].stable_id, tmpl(AreaShape::Line, 0, 30, 5), {-9, -10}, &preview_err).empty());
        CHECK(preview_err == "aim must differ from the caster's tile");
    }
}
