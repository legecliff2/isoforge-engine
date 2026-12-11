// Breath overlay on the null device. Same inputs, same draw list. Colour is a hard step
// of core / mid / edge; alpha runs from alpha_max to alpha_min. Specks, stripes, mottled
// blobs and a jagged rim are extra sprites on top of that fill. Alpha blend only.
#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>

#include "breath_overlay.hpp"
#include "iso2d/breath_look.hpp"
#include "render_null/null_device.hpp"
#include "slice_view.hpp"

using namespace eng;
using namespace slice;

namespace {

uint64_t frame_hash(const render::NullFrameStats& st) {
    uint64_t h = st.upload_hash;
    auto mix = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (8 * i)) & 0xFF;
            h *= 1099511628211ull;
        }
    };
    mix(st.draw_calls);
    for (const auto& d : st.draws) {
        mix(d.texture.index);
        mix(d.index_count);
        mix(d.first_index);
        mix(uint64_t(uint32_t(d.vertex_offset)));
    }
    return h;
}

#ifndef SLICE_EMPTY_EQUIP_KIT
#define SLICE_EMPTY_EQUIP_KIT ""
#endif

struct Frame {
    uint64_t hash = 0;
    uint32_t sprites = 0;
};

Frame draw(const ViewModel& vm) {
    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    iso2d::Camera cam;
    REQUIRE(dev.begin_frame());
    view.prepare(vm, cam, 1280, 720);
    auto& cl = dev.command_list();
    cl.begin_pass(render::TargetId{}, Color{0, 0, 0, 1});
    view.submit(cl);
    cl.end_pass();
    dev.end_frame();
    CHECK(dev.errors() == 0);
    return {frame_hash(dev.last_frame()), view.world_sprites()};
}

ViewModel floors(std::vector<Vec2i> tiles) {
    ViewModel vm;
    for (Vec2i t : tiles) vm.tiles.push_back(TileView{t, 0, 0, TileKind::Floor});
    return vm;
}

BreathBurstView line_burst() {
    BreathBurstView b;
    b.look_key = "srd51.monster.black_dragon_wyrmling#acid_breath";
    b.shape = BreathShape::Line;
    b.damage = iso2d::BreathDamage::Acid;
    b.origin = {4, 4};
    b.footprint = 1;
    b.aim = {8, 4};
    b.tiles = {{5, 4}, {6, 4}, {7, 4}, {5, 5}, {6, 5}, {7, 5}};
    b.start_ms = 0;
    return b;
}

} // namespace

TEST_CASE("breath colour is three hard steps, and alpha runs from the mouth to the rim") {
    const iso2d::BreathLook& look = iso2d::breath_default_look();
    CHECK(breath_colour_band(0, 0, 9) == 0);
    CHECK(breath_colour_band(2, 0, 9) == 0);
    CHECK(breath_colour_band(3, 0, 9) == 1);
    CHECK(breath_colour_band(5, 0, 9) == 1);
    CHECK(breath_colour_band(6, 0, 9) == 2);
    CHECK(breath_colour_band(9, 0, 9) == 2);
    CHECK(breath_band_rgb(look, 0).r == look.core.r);
    CHECK(breath_band_rgb(look, 1).g == look.mid.g);
    CHECK(breath_band_rgb(look, 2).b == look.edge_color.b);
    CHECK(breath_band_rgb(look, 0).r != breath_band_rgb(look, 1).r);
    CHECK(breath_tile_alpha(look, 0, 0, 9, 0) == doctest::Approx(look.alpha_max));
    CHECK(breath_tile_alpha(look, 9, 0, 9, 0) == doctest::Approx(look.alpha_min));
    const float mid = breath_tile_alpha(look, 4, 0, 9, 0);
    CHECK(mid < look.alpha_max);
    CHECK(mid > look.alpha_min);
    CHECK(breath_mouth_distance({4, 4}, {4, 4}, 1) == 0);
    CHECK(breath_mouth_distance({7, 4}, {4, 4}, 1) == 3);
    CHECK(breath_lateral({6, 4}, {4, 4}, 1, {8, 4}) < breath_lateral({6, 5}, {4, 4}, 1, {8, 4}));
}

TEST_CASE("breath patterns: specks, stripes, mottled blobs, and a jagged gap") {
    int specks = 0, stripes = 0, blobs = 0, gaps = 0;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 6; ++x) {
            specks += int(breath_pattern_mark(iso2d::ZonePattern::Specks, x, y, 0));
            stripes += int(breath_pattern_mark(iso2d::ZonePattern::Stripes, x, y, 0));
            blobs += int(breath_pattern_mark(iso2d::ZonePattern::Mottled, x, y, 0));
            gaps += int(breath_jagged_gap(x, y));
            CHECK_FALSE(breath_pattern_mark(iso2d::ZonePattern::Wash, x, y, 0));
        }
    }
    CHECK(specks > 0);
    CHECK(specks < 36);
    CHECK(stripes > 0);
    CHECK(stripes < 36);
    CHECK(blobs > 0);
    CHECK(blobs < 36);
    CHECK(gaps > 0);
    CHECK(gaps < 36);
    CHECK(specks != stripes);
}

TEST_CASE("breath overlay determinism: cone and line, both line rows, patterns on top, empty tiles") {
    CHECK(iso2d::kBreathFillZ == 5);
    CHECK(iso2d::kBreathEdgeZ == 6);
    CHECK(iso2d::kBreathFillZ > kAreaAimZ);
    CHECK(iso2d::kBreathFillZ > iso2d::kZoneOverlayZ);
    CHECK(iso2d::kBreathEdgeZ < 8);

    ViewModel bare = floors({{4, 4}, {5, 4}, {6, 4}, {7, 4}, {5, 5}, {6, 5}, {7, 5}});
    const Frame bare_frame = draw(bare);
    CHECK(draw(bare).hash == bare_frame.hash);

    ViewModel line = bare;
    line.breaths = {line_burst()};
    line.frame_ms = 0;
    const Frame at_mouth = draw(line);
    CHECK(at_mouth.hash == draw(line).hash);
    CHECK(at_mouth.hash == 0x86352056128a2b4full);
    CHECK(at_mouth.sprites > bare_frame.sprites);

    line.frame_ms = iso2d::breath_default_look().burst_ms;
    const Frame full = draw(line);
    CHECK(full.hash == draw(line).hash);
    CHECK(full.hash == 0xde167348b3899a95ull);
    CHECK(full.hash != at_mouth.hash);
    CHECK(full.sprites > at_mouth.sprites);

    ViewModel one_row = line;
    one_row.breaths[0].tiles = {{5, 4}, {6, 4}, {7, 4}};
    const Frame narrow = draw(one_row);
    CHECK(narrow.sprites < full.sprites);

    ViewModel cone = line;
    cone.breaths[0].shape = BreathShape::Cone;
    cone.breaths[0].look_key = "srd51.monster.red_dragon_wyrmling#fire_breath";
    cone.breaths[0].damage = iso2d::BreathDamage::Fire;
    cone.breaths[0].tiles = {{5, 4}, {6, 4}, {6, 5}, {7, 3}, {7, 4}, {7, 5}};
    const Frame cone_frame = draw(cone);
    CHECK(cone_frame.hash == draw(cone).hash);
    CHECK(cone_frame.hash == 0x96def6fec0056d4dull);
    CHECK(cone_frame.hash != full.hash);

    ViewModel none = line;
    none.breaths[0].tiles.clear();
    CHECK(draw(none).sprites == bare_frame.sprites);

    // The burst painter, on its own batch (alpha pipeline). Each cue is a real sprite
    // on top of the stepped fill. Two runs of the same look match.
    render::NullDevice dev;
    const std::byte px[] = {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    auto make_tex = [&](const char* name) {
        return dev.create_texture({1, 1, render::Format::RGBA8_UNORM, render::Filter::Nearest, false, name},
                                  std::span<const std::byte>(px, 4));
    };
    const render::TextureId floor = make_tex("floor");
    const render::TextureId ring = make_tex("ring");
    const render::TextureId white = make_tex("white");
    iso2d::SpriteBatch batch(dev);
    BreathOverlayGfx gfx{batch, floor, ring, white, 64, 32, 8};
    // One rank around the mouth, so age 0 shows every tile. The set is chosen so specks,
    // stripes, mottled blobs and a jagged rim each add a sprite the flat fill does not.
    ViewModel marks = floors({{5, 4}, {5, 3}, {4, 5}, {3, 4}});
    marks.frame_ms = 0;
    BreathBurstView burst = line_burst();
    burst.tiles = {{5, 4}, {5, 3}, {4, 5}, {3, 4}};

    auto count = [&](const iso2d::BreathLook& look) {
        batch.begin();
        paint_breath_burst(gfx, marks, burst, look);
        const uint32_t n = batch.sprite_count();
        batch.begin();
        paint_breath_burst(gfx, marks, burst, look);
        CHECK(batch.sprite_count() == n);
        return n;
    };
    iso2d::BreathLook wash = iso2d::breath_default_look();
    wash.secondary.reset();
    wash.pattern = iso2d::ZonePattern::Wash;
    wash.edge = iso2d::ZoneEdge::None;
    const uint32_t flat = count(wash);

    iso2d::BreathLook specks = wash;
    specks.secondary = iso2d::ZonePattern::Specks;
    iso2d::BreathLook stripes = wash;
    stripes.secondary = iso2d::ZonePattern::Stripes;
    iso2d::BreathLook mottled = wash;
    mottled.secondary = iso2d::ZonePattern::Mottled;
    iso2d::BreathLook jagged = wash;
    jagged.edge = iso2d::ZoneEdge::Jagged;
    CHECK(count(specks) > flat);
    CHECK(count(stripes) > flat);
    CHECK(count(mottled) > flat);
    CHECK(count(jagged) > flat);
    CHECK(count(specks) != count(stripes));
}
