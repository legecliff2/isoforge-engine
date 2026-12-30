#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "assets/clip_registry.hpp"
#include "footprint_visuals.hpp"
#include "render/sprite.hpp"
#include "presentation/standin.hpp"
#include "render_null/null_device.hpp"
#include "ecs/registry.hpp"
#include "rules5e/types.hpp"
#include "session.hpp"
#include "shape_form.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "slice_view.hpp"
#include "world/chunk.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace slice;

#ifndef SLICE_CLIP_FILE
#define SLICE_CLIP_FILE ""
#endif
#ifndef SLICE_STANDIN_DECISION_FIXTURE
#define SLICE_STANDIN_DECISION_FIXTURE ""
#endif
#ifndef SLICE_EMPTY_EQUIP_KIT
#define SLICE_EMPTY_EQUIP_KIT ""
#endif

TEST_CASE("Core clip registry is the only stand-in alias path") {
    assets::ClipFile file;
    const auto err = assets::load_clip_file(std::filesystem::path{SLICE_CLIP_FILE}, file);
    REQUIRE_FALSE(err);
    const assets::ClipRegistry* standin = nullptr;
    const assets::ClipRegistry* doll = nullptr;
    for (const assets::ClipRegistry& k : file.kits) {
        if (k.id == "standin.small") standin = &k;
        if (k.id == "paperdoll") doll = &k;
    }
    REQUIRE(standin);
    REQUIRE(doll);
    CHECK(standin->resolve("climb") == std::optional<std::string>{"walk"});
    CHECK(standin->resolve("crawl") == std::optional<std::string>{"walk"});
    CHECK(standin->resolve("hide") == std::optional<std::string>{"idle"});
    // melee → attack is in Core's stand-in registry (not a second table).
    CHECK(standin->resolve("melee") == std::optional<std::string>{"attack"});
    CHECK(standin->resolve("hard-land") == std::optional<std::string>{"fall_impact"});
    CHECK(standin->resolve("no-such") == std::optional<std::string>{"idle"});
    CHECK(doll->resolve("hard-land") == std::optional<std::string>{"prone_idle"});
}

TEST_CASE("session view: Core classifies the humanoid goblin and the fighter as paperdoll") {
    std::string err;
    auto s = Session::open({{SLICE_PACK_ROOT}, {SLICE_PACK}, 1, false}, &err);
    REQUIRE_MESSAGE(s, err);
    const ViewModel vm = s->view();
    const ActorView* pc = nullptr;
    const ActorView* gob = nullptr;
    for (const ActorView& a : vm.actors) (a.is_pc ? pc : gob) = &a;
    REQUIRE(pc);
    REQUIRE(gob);
    CHECK(pc->visual_kind == "paperdoll");
    CHECK(pc->kit == "paperdoll");
    CHECK(pc->standin_bin.empty());
    CHECK(pc->clip.empty());
    CHECK(pc->content_id == "srd51.character.fighter_1");
    CHECK(pc->body_size == BodySize::Medium);
    CHECK_FALSE(pc->size_short);
    CHECK(gob->visual_kind == "paperdoll");
    CHECK(gob->kit == "paperdoll");
    CHECK(gob->standin_bin.empty());
    CHECK(gob->content_id == "srd51.monster.goblin");
    CHECK(gob->body_size == BodySize::Small);
    CHECK_FALSE(gob->size_short);
}

TEST_CASE("active_shape_id reads Combat::current_shape_id and ignores a MERGE pool id") {
    sim::ContentLibrary lib;
    REQUIRE(lib.load_pack((std::filesystem::path(SLICE_PACK_ROOT) / "srd51.core").string()).empty());

    world::Chunk chunk{};
    chunk.coord = {0, 0, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "floor"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    chunk.spawns.push_back({"srd51.monster.werewolf", Vec2i{2, 2}, world::spawn_stable_id(chunk.coord, 0), R"({"team":"a"})"});
    chunk.spawns.push_back({"srd51.monster.couatl", Vec2i{6, 2}, world::spawn_stable_id(chunk.coord, 1), R"({"team":"b"})"});

    ecs::Registry reg;
    std::string create_err;
    auto combat = sim::Combat::create(reg, chunk, lib, 2, &create_err);
    REQUIRE_MESSAGE(combat, create_err);
    const uint32_t wolfman = chunk.spawns[0].stable_id;
    const uint32_t couatl = chunk.spawns[1].stable_id;
    CHECK(active_shape_id(*combat, wolfman).empty());
    std::string err;
    REQUIRE(combat->force_shape_form(wolfman, "hybrid", &err));
    CHECK(combat->current_shape_id(wolfman) == "hybrid");
    CHECK(active_shape_id(*combat, wolfman) == "hybrid");

    // Couatl MERGE reports the pool archetype id. The kit helper must stay empty.
    const sim::Archetype* arch = combat->archetype(couatl);
    REQUIRE(arch);
    REQUIRE_FALSE(arch->form_features.empty());
    const auto& ff = arch->form_features.begin()->second;
    REQUIRE(ff.shapes.empty());
    REQUIRE_FALSE(ff.forms.empty());
    // force_shape_form only accepts shapes[]. Drive MERGE through UseFeature on the couatl's turn.
    for (int i = 0; i < 8 && rules5e::current_actor(combat->state()) != couatl; ++i) {
        sim::Command end;
        end.request = {rules5e::current_actor(combat->state()), rules5e::ActionKind::EndTurn};
        REQUIRE(combat->submit(end).ok);
    }
    REQUIRE(rules5e::current_actor(combat->state()) == couatl);
    sim::Command use;
    use.request = {couatl, rules5e::ActionKind::UseFeature};
    use.request.feature_id = arch->form_features.begin()->first;
    use.request.form_archetype = 1;
    REQUIRE(combat->submit(use).ok);
    CHECK_FALSE(combat->current_shape_id(couatl).empty());
    CHECK(combat->current_shape_id(couatl).find('.') != std::string_view::npos);
    CHECK(active_shape_id(*combat, couatl).empty());
}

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

struct Shot {
    uint64_t hash = 0;
    uint32_t sprites = 0;
};

Shot draw(const ViewModel& vm, double t) {
    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    view.set_present_time(t);
    iso2d::Camera cam;
    cam.viewport_w = 640;
    cam.viewport_h = 360;
    REQUIRE(dev.begin_frame());
    view.prepare(vm, cam, 640, 360);
    auto& cl = dev.command_list();
    cl.begin_pass(render::TargetId{}, Color{0, 0, 0, 1});
    view.submit(cl);
    cl.end_pass();
    dev.end_frame();
    CHECK(dev.errors() == 0);
    return {frame_hash(dev.last_frame()), view.world_sprites()};
}

ActorView body(uint32_t id, Vec2i tile) {
    ActorView a;
    a.id = id;
    a.name = "WOLF";
    a.tile = tile;
    a.hp = 7;
    a.hp_max = 7;
    a.visual_kind = "standin";
    a.standin_bin = "small";
    a.kit = "standin.small";
    a.clip = "idle";
    return a;
}

ViewModel scene(ActorView a) {
    ViewModel vm;
    TileView t;
    t.tile = a.tile;
    t.kind = TileKind::Floor;
    vm.tiles.push_back(t);
    vm.actors.push_back(std::move(a));
    return vm;
}

// Records sprite quads in world pixels (camera is applied later, in the shader).
struct Quad {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    uint32_t tw = 0, th = 0;
    uint8_t r = 0, g = 0, b = 0;
    float w() const { return x1 - x0; }
    float h() const { return y1 - y0; }
};

class CaptureDevice final : public render::IRenderDevice, private render::ICommandList {
public:
    std::vector<Quad> quads;
    uint32_t errors = 0;

    render::DeviceCaps caps() const override { return {4096, false, false, "capture"}; }
    render::TextureId create_texture(const render::TextureDesc& d, std::span<const std::byte> px) override {
        Tex t{d.w, d.h};
        if (px.size() >= 3) {
            t.r = uint8_t(px[0]);
            t.g = uint8_t(px[1]);
            t.b = uint8_t(px[2]);
        }
        tex_.push_back(t);
        return render::TextureId{uint32_t(tex_.size() - 1), 1};
    }
    render::BufferId create_buffer(const render::BufferDesc& d) override {
        buf_.push_back(std::vector<std::byte>(d.size));
        return render::BufferId{uint32_t(buf_.size() - 1), 1};
    }
    render::PipelineId create_pipeline(const render::PipelineDesc&) override { return render::PipelineId{1, 1}; }
    void update_buffer(render::BufferId b, uint32_t off, std::span<const std::byte> data) override {
        if (b.index == 0 || b.index >= buf_.size() || size_t(off) + data.size() > buf_[b.index].size()) {
            ++errors;
            return;
        }
        std::memcpy(buf_[b.index].data() + off, data.data(), data.size());
    }
    void update_texture(render::TextureId, RectI, std::span<const std::byte>) override {}
    void destroy(render::TextureId) override {}
    void destroy(render::BufferId) override {}
    void destroy(render::PipelineId) override {}
    bool begin_frame() override { quads.clear(); return true; }
    render::ICommandList& command_list() override { return *this; }
    void end_frame() override {}
    void on_resize(uint32_t, uint32_t) override {}

    CaptureDevice() { tex_.push_back({}); buf_.push_back({}); }

private:
    struct Tex { uint32_t w = 0, h = 0; uint8_t r = 0, g = 0, b = 0; };
    void begin_pass(render::TargetId, Color) override {}
    void end_pass() override {}
    void set_pipeline(render::PipelineId) override {}
    void set_viewport(RectI) override {}
    void set_scissor(RectI) override {}
    void bind_texture(uint32_t, render::TextureId t) override { cur_tex_ = t.index; }
    void bind_vertex_buffer(render::BufferId b, uint32_t) override { vbo_ = b.index; }
    void bind_index_buffer(render::BufferId b, uint32_t) override { ibo_ = b.index; }
    void push_uniforms(uint32_t, std::span<const std::byte>) override {}
    void draw_indexed(uint32_t count, uint32_t first, int32_t voff, uint32_t) override {
        if (vbo_ == 0 || vbo_ >= buf_.size() || ibo_ == 0 || ibo_ >= buf_.size() || cur_tex_ == 0 || cur_tex_ >= tex_.size()) {
            ++errors;
            return;
        }
        const auto& vb = buf_[vbo_];
        const auto& ib = buf_[ibo_];
        const Tex& tex = tex_[cur_tex_];
        for (uint32_t i = 0; i + 6 <= count; i += 6) {
            float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
            bool ok = true;
            for (uint32_t k = 0; k < 6; ++k) {
                const size_t ioff = (size_t(first) + i + k) * sizeof(uint32_t);
                if (ioff + sizeof(uint32_t) > ib.size()) { ok = false; break; }
                uint32_t idx = 0;
                std::memcpy(&idx, ib.data() + ioff, sizeof idx);
                const int32_t vi = int32_t(idx) + voff;
                if (vi < 0) { ok = false; break; }
                const size_t vpos = size_t(vi) * sizeof(render::SpriteVertex);
                if (vpos + sizeof(render::SpriteVertex) > vb.size()) { ok = false; break; }
                render::SpriteVertex v{};
                std::memcpy(&v, vb.data() + vpos, sizeof v);
                x0 = std::min(x0, v.x);
                y0 = std::min(y0, v.y);
                x1 = std::max(x1, v.x);
                y1 = std::max(y1, v.y);
            }
            if (!ok) { ++errors; continue; }
            quads.push_back({x0, y0, x1, y1, tex.w, tex.h, tex.r, tex.g, tex.b});
        }
    }

    std::vector<Tex> tex_;
    std::vector<std::vector<std::byte>> buf_;
    uint32_t cur_tex_ = 0, vbo_ = 0, ibo_ = 0;
};

std::vector<Quad> draw_quads(CaptureDevice& dev, SliceView& view, const ViewModel& vm) {
    iso2d::Camera cam;
    cam.position = {0.f, 0.f};
    cam.zoom = 1.f;
    cam.viewport_w = 640;
    cam.viewport_h = 360;
    REQUIRE(dev.begin_frame());
    view.prepare(vm, cam, 640, 360);
    auto& cl = dev.command_list();
    cl.begin_pass(render::TargetId{}, {});
    view.submit(cl);
    cl.end_pass();
    dev.end_frame();
    CHECK(dev.errors == 0);
    return dev.quads;
}

int count_sized(const std::vector<Quad>& qs, float w, float h) {
    int n = 0;
    for (const Quad& q : qs)
        if (std::fabs(q.w() - w) < 0.01f && std::fabs(q.h() - h) < 0.01f) ++n;
    return n;
}

const Quad* only_sized(const std::vector<Quad>& qs, float w, float h) {
    const Quad* found = nullptr;
    int n = 0;
    for (const Quad& q : qs)
        if (std::fabs(q.w() - w) < 0.01f && std::fabs(q.h() - h) < 0.01f) { found = &q; ++n; }
    REQUIRE(n == 1);
    return found;
}

EquipVisual sword() {
    EquipVisual e;
    e.item = 3;
    e.slot = AttachSlot::MainHand;
    e.kind = EquipKind::Weapon;
    e.content_id = "srd51.item.longsword";
    return e;
}

} // namespace

TEST_CASE("stand-in draw: replaces the pawn, aliases share a frame, the clock advances death") {
    const ViewModel pawn = scene([] {
        ActorView a = body(1, {4, 4});
        a.visual_kind.clear();
        a.clip.clear();
        return a;
    }());
    const ViewModel idle = scene(body(1, {4, 4}));
    const Shot pawn_shot = draw(pawn, 0);
    const Shot idle_shot = draw(idle, 0);
    const Shot idle_again = draw(idle, 0);
    CHECK(pawn_shot.sprites == 2);   // floor + body
    CHECK(idle_shot.sprites == pawn_shot.sprites);
    CHECK(idle_shot.hash != pawn_shot.hash);
    CHECK(idle_shot.hash == idle_again.hash);

    ActorView climb = body(1, {4, 4});
    climb.clip = "climb";
    ActorView walk = body(1, {4, 4});
    walk.clip = "walk";
    CHECK(draw(scene(climb), 0).hash == draw(scene(walk), 0).hash);

    ActorView landed = body(1, {4, 4});
    landed.clip = "hard-land";
    ActorView impact = body(1, {4, 4});
    impact.clip = "fall_impact";
    CHECK(draw(scene(landed), 0).hash == draw(scene(impact), 0).hash);

    ActorView dead = body(1, {4, 4});
    dead.clip = "death";
    dead.dead = true;
    const Shot d0 = draw(scene(dead), 0);
    const Shot d1 = draw(scene(dead), 10);
    CHECK(d0.hash != d1.hash);
    CHECK(d1.hash == draw(scene(dead), 10).hash);

    ActorView doll = body(1, {4, 4});
    doll.visual_kind = "paperdoll";
    doll.kit = "doll.human";
    doll.standin_bin.clear();
    doll.clip.clear();
    CHECK(draw(scene(doll), 0).hash == pawn_shot.hash);

    ActorView short_flag = body(1, {4, 4});
    short_flag.size_short = true;
    CHECK(draw(scene(short_flag), 0).hash == idle_shot.hash);
}

TEST_CASE("stand-in walk plays when the tile changes and idle holds when it does not") {
    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    auto shot = [&](const ViewModel& vm) {
        view.set_present_time(0);
        iso2d::Camera cam;
        cam.viewport_w = 320;
        cam.viewport_h = 240;
        REQUIRE(dev.begin_frame());
        view.prepare(vm, cam, 320, 240);
        auto& cl = dev.command_list();
        cl.begin_pass(render::TargetId{}, {});
        view.submit(cl);
        cl.end_pass();
        dev.end_frame();
        CHECK(dev.errors() == 0);
        return frame_hash(dev.last_frame());
    };
    const uint64_t stay = shot(scene(body(1, {4, 4})));
    CHECK(shot(scene(body(1, {4, 4}))) == stay);
    CHECK(shot(scene(body(1, {5, 4}))) != stay);
}

TEST_CASE("large stand-in draws 1:1 on a 2x2; a pawn on that footprint still grows") {
    CaptureDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);

    auto centre_of = [&](Vec2i tile, int side) {
        const FootprintGeom fp = footprint_geom(tile, side, 64.f, 32.f);
        return std::pair<FootprintGeom, Vec2f>{fp, view.tile_center_px(fp.centre_iso.x, fp.centre_iso.y)};
    };

    ActorView ogre = body(1, {4, 6});
    ogre.name = "OGRE";
    ogre.standin_bin = "large";
    ogre.kit = "standin.large";
    ogre.footprint = 2;
    ogre.hp = ogre.hp_max = 20;
    ogre.unseen_attacker = true;
    ogre.equipment.push_back(sword());
    const ViewModel large = scene(ogre);
    const auto [fp2, centre2] = centre_of(ogre.tile, 2);
    const Vec2f focus2 = view.actors_focus_px(large);
    CHECK(focus2.x == doctest::Approx(centre2.x));
    // Camera box uses the 64px canvas at scale 1, not 64 * pawn_scale.
    CHECK(focus2.y == doctest::Approx(centre2.y + (fp2.ring_h * 0.5f - 64.f) * 0.5f));
    CHECK(focus2.y == doctest::Approx(centre2.y - 16.f));

    const std::vector<Quad> lq = draw_quads(dev, view, large);
    const Quad* bodyq = only_sized(lq, 48.f, 64.f);
    CHECK(bodyq->tw == 48);
    CHECK(bodyq->th == 64);
    CHECK(bodyq->x0 + 24.f == doctest::Approx(centre2.x));
    CHECK(bodyq->y0 + 63.f == doctest::Approx(centre2.y));
    CHECK(count_sized(lq, 96.f, 128.f) == 0);

    // Name / HP anchor is the same 1x height. The bar stays footprint-wide (40 * pawn_scale).
    const Vec2f head = footprint_head_px(centre2, 64.f, 1.f);
    CHECK(head.y == doctest::Approx(centre2.y - 60.f));
    const Quad* bar = only_sized(lq, 82.f, 7.f);
    CHECK(bar->tw == 1);
    CHECK(bar->th == 1);
    CHECK(bar->x0 == doctest::Approx(head.x - 41.f));
    CHECK(bar->y0 == doctest::Approx(head.y - 13.f));

    // Pip and the sword use the body's scale: native sizes, centre slide, no grow.
    const Quad* pip = only_sized(lq, 5.f, 9.f);
    CHECK(pip->y0 == doctest::Approx(bodyq->y0 - 2.f));
    CHECK(count_sized(lq, 10.f, 18.f) == 0);
    CHECK(count_sized(lq, 3.f, 16.f) == 1);
    CHECK(count_sized(lq, 6.f, 32.f) == 0);

    // A larger footprint does not resize the stand-in. The pivot follows the new centre.
    ogre.footprint = 4;
    ogre.unseen_attacker = false;
    ogre.equipment.clear();
    const ViewModel enlarged = scene(ogre);
    const auto [fp4, centre4] = centre_of(ogre.tile, 4);
    const Vec2f focus4 = view.actors_focus_px(enlarged);
    CHECK(focus4.y == doctest::Approx(centre4.y + (fp4.ring_h * 0.5f - 64.f) * 0.5f));
    const std::vector<Quad> eq = draw_quads(dev, view, enlarged);
    const Quad* still = only_sized(eq, 48.f, 64.f);
    CHECK(still->tw == 48);
    CHECK(still->th == 64);
    CHECK(still->x0 + 24.f == doctest::Approx(centre4.x));
    CHECK(still->y0 + 63.f == doctest::Approx(centre4.y));

    // Placeholder pawn and a paperdoll PC keep growing. A gargantuan stand-in draws 1:1
    // on its 96x128 canvas (pivot 48, 127), not the grown 112x176 pawn.
    ActorView pawn = body(1, {4, 6});
    pawn.visual_kind.clear();
    pawn.standin_bin.clear();
    pawn.kit.clear();
    pawn.clip.clear();
    pawn.name = "PAWN";
    pawn.footprint = 2;
    pawn.hp = pawn.hp_max = 20;
    pawn.unseen_attacker = true;
    pawn.equipment.push_back(sword());
    const ViewModel pawns = scene(pawn);
    const Vec2f pawn_focus = view.actors_focus_px(pawns);
    CHECK(pawn_focus.y == doctest::Approx(centre2.y + (fp2.ring_h * 0.5f - 88.f) * 0.5f));
    const std::vector<Quad> pq = draw_quads(dev, view, pawns);
    const Quad* grown = only_sized(pq, 56.f, 88.f);
    CHECK(grown->tw == 28);
    CHECK(grown->th == 44);
    CHECK(grown->x0 + 28.f == doctest::Approx(centre2.x));
    CHECK(grown->y0 + 80.f == doctest::Approx(centre2.y));
    const Vec2f pawn_head = footprint_head_px(centre2, 44.f, fp2.pawn_scale);
    CHECK(pawn_head.y == doctest::Approx(centre2.y - 80.f));
    const Quad* pawn_bar = only_sized(pq, 82.f, 7.f);
    CHECK(pawn_bar->y0 == doctest::Approx(pawn_head.y - 13.f));
    const Quad* pawn_pip = only_sized(pq, 10.f, 18.f);
    CHECK(pawn_pip->y0 == doctest::Approx(grown->y0 - 4.f));
    CHECK(count_sized(pq, 5.f, 9.f) == 0);
    CHECK(count_sized(pq, 6.f, 32.f) == 1);
    CHECK(count_sized(pq, 3.f, 16.f) == 0);

    pawn.visual_kind = "paperdoll";
    pawn.kit = "paperdoll";
    pawn.is_pc = true;
    pawn.unseen_attacker = false;
    pawn.equipment.clear();
    const std::vector<Quad> pcq = draw_quads(dev, view, scene(pawn));
    const Quad* pc = only_sized(pcq, 56.f, 88.f);
    CHECK(pc->tw == 28);
    CHECK(pc->th == 44);

    pawn.visual_kind = "standin";
    pawn.standin_bin = "gargantuan";
    pawn.kit = "standin.gargantuan";
    pawn.clip = "idle";
    pawn.is_pc = false;
    pawn.footprint = 4;
    pawn.unseen_attacker = true;
    const std::vector<Quad> gq = draw_quads(dev, view, scene(pawn));
    const Quad* garg_body = only_sized(gq, 96.f, 128.f);
    CHECK(garg_body->tw == 96);
    CHECK(garg_body->th == 128);
    CHECK(garg_body->x0 + 48.f == doctest::Approx(centre4.x));
    CHECK(garg_body->y0 + 127.f == doctest::Approx(centre4.y));
    CHECK(count_sized(gq, 112.f, 176.f) == 0);
    const Quad* garg_pip = only_sized(gq, 5.f, 9.f);
    CHECK(garg_pip->y0 == doctest::Approx(garg_body->y0 - 2.f));
    CHECK(view.actors_focus_px(scene(pawn)).y == doctest::Approx(centre4.y + (fp4.ring_h * 0.5f - 128.f) * 0.5f));

    // Tiny / small / medium are footprint 1: native canvas, pivot on the tile centre.
    // A small token enlarged to 2x2 stays 24x32.
    struct Bin {
        const char* name;
        float w, h, px, py;
    };
    const Bin bins[] = {{"tiny", 16.f, 16.f, 8.f, 15.f}, {"small", 24.f, 32.f, 12.f, 31.f}, {"medium", 32.f, 48.f, 16.f, 47.f}};
    for (const Bin& b : bins) {
        CAPTURE(b.name);
        ActorView a = body(1, {4, 6});
        a.standin_bin = b.name;
        a.kit = std::string("standin.") + b.name;
        a.footprint = 1;
        a.unseen_attacker = true;
        const auto [one, tile_c] = centre_of(a.tile, 1);
        const std::vector<Quad> sq = draw_quads(dev, view, scene(a));
        const Quad* q = only_sized(sq, b.w, b.h);
        const Quad* bin_pip = only_sized(sq, 5.f, 9.f);
        CHECK(bin_pip->y0 == doctest::Approx(q->y0 - 2.f));
        CHECK(q->tw == uint32_t(b.w));
        CHECK(q->th == uint32_t(b.h));
        CHECK(q->x0 + b.px == doctest::Approx(tile_c.x));
        CHECK(q->y0 + b.py == doctest::Approx(tile_c.y));
        CHECK(view.actors_focus_px(scene(a)).y == doctest::Approx(tile_c.y + (one.ring_h * 0.5f - b.h) * 0.5f));
    }
    ActorView small2 = body(1, {4, 6});
    small2.footprint = 2;
    const std::vector<Quad> s2 = draw_quads(dev, view, scene(small2));
    const Quad* small_big = only_sized(s2, 24.f, 32.f);
    CHECK(small_big->tw == 24);
    CHECK(small_big->th == 32);
    CHECK(small_big->x0 + 12.f == doctest::Approx(centre2.x));
    CHECK(small_big->y0 + 31.f == doctest::Approx(centre2.y));
    CHECK(count_sized(s2, 48.f, 64.f) == 0);
}

TEST_CASE("huge stand-in draws 1:1; an empty bin anchors the label to the body drawn") {
    CaptureDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    auto centre_of = [&](Vec2i tile, int side) {
        const FootprintGeom fp = footprint_geom(tile, side, 64.f, 32.f);
        return std::pair<FootprintGeom, Vec2f>{fp, view.tile_center_px(fp.centre_iso.x, fp.centre_iso.y)};
    };

    // standin.huge is in the clip registry. Missing PNGs are checker frames of the 72x96
    // canvas, drawn 1:1. The label uses that canvas, not the grown 84x132 pawn.
    ActorView huge = body(1, {4, 6});
    huge.visual_kind = "standin";
    huge.standin_bin = "huge";
    huge.kit = "standin.huge";
    huge.clip = "idle";
    huge.footprint = 3;
    huge.name = "HUGE";
    huge.hp = huge.hp_max = 20;
    huge.unseen_attacker = true;
    const auto [fp3, centre3] = centre_of(huge.tile, 3);
    const ViewModel huge_vm = scene(huge);
    CHECK(view.actors_focus_px(huge_vm).y == doctest::Approx(centre3.y + (fp3.ring_h * 0.5f - 96.f) * 0.5f));
    const std::vector<Quad> hq = draw_quads(dev, view, huge_vm);
    const Quad* bodyq = only_sized(hq, 72.f, 96.f);
    CHECK(bodyq->tw == 72);
    CHECK(bodyq->th == 96);
    CHECK(bodyq->x0 + 36.f == doctest::Approx(centre3.x));
    CHECK(bodyq->y0 + 95.f == doctest::Approx(centre3.y));
    CHECK(count_sized(hq, 84.f, 132.f) == 0);
    const Vec2f head = footprint_head_px(centre3, 96.f, 1.f);
    CHECK(head.y == doctest::Approx(centre3.y - 92.f));
    const Quad* bar = only_sized(hq, 122.f, 7.f);
    CHECK(bar->y0 == doctest::Approx(head.y - 13.f));
    CHECK(bar->y1 <= bodyq->y0);
    const Quad* pip = only_sized(hq, 5.f, 9.f);
    CHECK(pip->y0 == doctest::Approx(bodyq->y0 - 2.f));
    CHECK(count_sized(hq, 15.f, 27.f) == 0);

    // Empty bin loads medium and draws it 1:1. The label is the 48px canvas, not the 2x pawn.
    ActorView empty = body(1, {4, 6});
    empty.visual_kind = "standin";
    empty.standin_bin.clear();
    empty.kit.clear();
    empty.clip = "idle";
    empty.footprint = 2;
    empty.name = "MED";
    empty.hp = empty.hp_max = 20;
    const auto [fp2, centre2] = centre_of(empty.tile, 2);
    const ViewModel empty_vm = scene(empty);
    CHECK(view.actors_focus_px(empty_vm).y == doctest::Approx(centre2.y + (fp2.ring_h * 0.5f - 48.f) * 0.5f));
    const std::vector<Quad> eq = draw_quads(dev, view, empty_vm);
    const Quad* med = only_sized(eq, 32.f, 48.f);
    CHECK(med->y0 + 47.f == doctest::Approx(centre2.y));
    CHECK(count_sized(eq, 56.f, 88.f) == 0);
    const Vec2f med_head = footprint_head_px(centre2, 48.f, 1.f);
    CHECK(med_head.y == doctest::Approx(centre2.y - 44.f));
    const Quad* med_bar = only_sized(eq, 82.f, 7.f);
    CHECK(med_bar->y0 == doctest::Approx(med_head.y - 13.f));
    const Vec2f floated = footprint_head_px(centre2, 44.f, fp2.pawn_scale);
    CHECK(floated.y < med_head.y);
    CHECK(med_bar->y0 != doctest::Approx(floated.y - 13.f));
}

// Camera focus and the name/HP bar go through draws_standin. The body quad goes through body_for.
// On a 1x1 token the pawn is 28x44 and scale is 1, so the focus height is the drawn height.
TEST_CASE("draws_standin agrees with body_for on a fixture kit") {
    CaptureDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, SLICE_STANDIN_DECISION_FIXTURE,
                   SLICE_STANDIN_DECISION_FIXTURE "/clips.json");

    auto centre_of = [&](Vec2i tile) {
        const FootprintGeom fp = footprint_geom(tile, 1, 64.f, 32.f);
        return std::pair<FootprintGeom, Vec2f>{fp, view.tile_center_px(fp.centre_iso.x, fp.centre_iso.y)};
    };
    // Focus reads draws_standin before prepare. The bar is the label pass after body_for, still
    // in that prepare, so it has to use the same move body_for already consumed.
    auto expect = [&](const ViewModel& vm, float body_w, float body_h, float label_h) {
        const ActorView& a = vm.actors.at(0);
        const auto [fp, centre] = centre_of(a.tile);
        CHECK(view.actors_focus_px(vm).y == doctest::Approx(centre.y + (fp.ring_h * 0.5f - label_h) * 0.5f));
        const std::vector<Quad> qs = draw_quads(dev, view, vm);
        const Quad* q = only_sized(qs, body_w, body_h);
        CHECK(q->tw == uint32_t(body_w));
        CHECK(q->th == uint32_t(body_h));
        const Vec2f head = footprint_head_px(centre, label_h, 1.f);
        const Quad* bar = only_sized(qs, 42.f, 7.f);
        CHECK(bar->y0 == doctest::Approx(head.y - 13.f));
        return qs;
    };

    // Walk is a real clip on the per-monster kit kit_for resolves (checker frames, no PNGs).
    ActorView walking = body(1, {4, 4});
    walking.name = "WALK";
    walking.content_id = "fixture.monster.remap_wolf";
    walking.standin_bin = "small";
    walking.kit = "standin.small";
    walking.clip = "walk";
    expect(scene(walking), 24.f, 32.f, 32.f);

    // Idle is not a clip and the token has not moved, so there is nothing to draw.
    ActorView wolf = body(2, {4, 4});
    wolf.name = "WOLF";
    wolf.content_id = "fixture.monster.remap_wolf";
    wolf.standin_bin = "small";
    wolf.kit = "standin.small";
    wolf.clip = "idle";
    expect(scene(wolf), 28.f, 44.f, 44.f);

    // The next tile remaps idle to walk. That clip is reachable only through the remap.
    // draws_standin used to resolve idle, miss, and anchor the label on the pawn while the
    // body drew the 24x32 canvas.
    wolf.tile = {5, 4};
    expect(scene(wolf), 24.f, 32.f, 32.f);

    // Holding the new tile does not keep walk. Both answers fall back to the pawn.
    expect(scene(wolf), 28.f, 44.f, 44.f);

    // Registry resolves idle, but the clip has no frames, so kit_for loads no bin.
    // draws_standin used to trust the registry and anchor on the 48x64 canvas.
    ActorView blank = body(3, {2, 2});
    blank.name = "BLANK";
    blank.content_id = "fixture.monster.blank_kit";
    blank.standin_bin = "large";
    blank.kit = "standin.large";
    blank.clip = "idle";
    const std::vector<Quad> blank_qs = expect(scene(blank), 28.f, 44.f, 44.f);
    CHECK(count_sized(blank_qs, 48.f, 64.f) == 0);
}

std::string form_test_suffix() {
#ifdef _WIN32
    return std::to_string(_getpid());
#else
    return std::to_string(getpid());
#endif
}

TEST_CASE("kit_for form branch picks the form kit, then the base kit, then the shared bin") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-form-kit-view-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    const auto shipped = std::filesystem::path(SLICE_STANDIN_ROOT);
    auto place = [&](const std::filesystem::path& dir, const char* name, const char* src) {
        std::filesystem::create_directories(dir);
        std::filesystem::copy_file(shipped / src, dir / name);
    };
    place(root / "frames" / "medium" / "se", "mon_medium_se_idle_00.png", "frames/medium/se/mon_medium_se_idle_00.png");
    place(root / "srd" / "werewolf" / "medium" / "se", "mon_werewolf_medium_se_idle_00.png",
          "frames/medium/se/mon_medium_se_attack_01.png");
    place(root / "srd" / "werewolf-hybrid-form" / "medium" / "se", "mon_werewolf-hybrid-form_medium_se_idle_00.png",
          "frames/medium/se/mon_medium_se_attack_02.png");
    {
        std::ofstream clips(root / "clips.json");
        clips << R"({
  "kits": [{
    "id": "standin.medium",
    "kind": "standin",
    "bin": "medium",
    "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]
  }]
})";
    }

    CHECK(presentation::resolve_standin_kit(root, "srd51.monster.werewolf", "medium", "hybrid").slug ==
          "werewolf-hybrid-form");
    auto draw_kind = [&](std::string_view content_id, std::string_view form_id) {
        CaptureDevice dev;
        const std::string root_s = root.string();
        const std::string clips_s = (root / "clips.json").string();
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        ActorView a = body(1, {3, 3});
        a.standin_bin = "medium";
        a.kit = "standin.medium";
        a.clip = "idle";
        a.content_id = std::string(content_id);
        a.form_id = std::string(form_id);
        return draw_quads(dev, view, scene(a));
    };
    auto standin = [&](std::string_view content_id, std::string_view form_id) {
        const std::vector<Quad> qs = draw_kind(content_id, form_id);
        CHECK(count_sized(qs, 32.f, 48.f) == 1);
        CHECK(count_sized(qs, 28.f, 44.f) == 0);
    };
    // Form kit present, missing form kit with a base kit, no form, and neither kit.
    standin("srd51.monster.werewolf", "hybrid");
    standin("srd51.monster.werewolf", "wolf");
    standin("srd51.monster.werewolf", "");
    standin("srd51.monster.wererat", "hybrid");

    const presentation::KitClip idle[] = {{"idle", 1, 6, presentation::ClipMode::Loop}};
    auto frame_bytes = [&](std::string_view monster, std::string_view form) {
        const presentation::StandinKitLoc loc =
            presentation::resolve_standin_kit(root, monster, "medium", form);
        const auto kit = presentation::MonsterStandinKit::load(loc.root, "medium", idle, loc.slug);
        REQUIRE(kit);
        const presentation::StandinPose pose = kit->pose("se", "idle", 0);
        REQUIRE(pose.frame >= 0);
        const presentation::StandinFrameView fr = kit->frame_at(size_t(pose.frame));
        REQUIRE(fr.image);
        CHECK_FALSE(fr.missing);
        return fr.image->rgba;
    };
    const auto form_px = frame_bytes("srd51.monster.werewolf", "hybrid");
    const auto base_px = frame_bytes("srd51.monster.werewolf", "wolf");
    const auto shared_px = frame_bytes("srd51.monster.wererat", "hybrid");
    CHECK(form_px != base_px);
    CHECK(base_px != shared_px);
    CHECK(form_px != shared_px);
    CHECK(presentation::resolve_standin_kit(root, "srd51.monster.werewolf", "medium", "hybrid").slug ==
          "werewolf-hybrid-form");
    CHECK(presentation::resolve_standin_kit(root, "srd51.monster.werewolf", "medium", "wolf").slug == "werewolf");
    CHECK_FALSE(presentation::resolve_standin_kit(root, "srd51.monster.wererat", "medium", "hybrid").per_monster);
    std::filesystem::remove_all(root, ec);
}

void write_solid_png(const std::filesystem::path& path, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b);
const Quad* body_quad(const std::vector<Quad>& qs);

TEST_CASE("SliceView draws the form kit, the base kit, and the shared bin as distinct pixels") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-kit-identity-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    write_solid_png(root / "frames" / "medium" / "se" / "mon_medium_se_idle_00.png", 32, 48, 20, 40, 220);
    write_solid_png(root / "srd" / "werewolf" / "medium" / "se" / "mon_werewolf_medium_se_idle_00.png", 32, 48, 20, 180, 40);
    write_solid_png(root / "srd" / "werewolf-hybrid-form" / "medium" / "se" / "mon_werewolf-hybrid-form_medium_se_idle_00.png",
                    32, 48, 220, 30, 30);
    {
        std::ofstream clips(root / "clips.json");
        clips << R"({
  "kits": [{
    "id": "standin.medium",
    "kind": "standin",
    "bin": "medium",
    "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]
  }]
})";
    }

    auto drawn = [&](std::string_view content_id, std::string_view form_id) {
        CaptureDevice dev;
        const std::string root_s = root.string();
        const std::string clips_s = (root / "clips.json").string();
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        ActorView a = body(1, {3, 3});
        a.standin_bin = "medium";
        a.kit = "standin.medium";
        a.clip = "idle";
        a.content_id = std::string(content_id);
        a.form_id = std::string(form_id);
        const std::vector<Quad> qs = draw_quads(dev, view, scene(a));
        const Quad* q = body_quad(qs);
        REQUIRE(q);
        return std::array<uint8_t, 3>{q->r, q->g, q->b};
    };

    const auto form = drawn("srd51.monster.werewolf", "hybrid");
    const auto base = drawn("srd51.monster.werewolf", "");
    const auto shared = drawn("srd51.monster.wererat", "");
    CHECK(form == (std::array<uint8_t, 3>{220, 30, 30}));
    CHECK(base == (std::array<uint8_t, 3>{20, 180, 40}));
    CHECK(shared == (std::array<uint8_t, 3>{20, 40, 220}));
    std::filesystem::remove_all(root, ec);
}

TEST_CASE("session view copies the live Shapechanger form id") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-form-id-session-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root);
    const auto pack = root / "test.form";
    std::filesystem::copy(std::filesystem::path(SLICE_PACK_ROOT) / SLICE_PACK, pack,
                          std::filesystem::copy_options::recursive);
    std::string man;
    {
        std::ifstream man_in(pack / "manifest.json");
        REQUIRE(man_in.good());
        man.assign(std::istreambuf_iterator<char>(man_in), std::istreambuf_iterator<char>());
    }
    man.replace(man.find("\"sample.vertical_slice\""), 23, "\"test.form\"");
    {
        std::ofstream man_out(pack / "manifest.json");
        man_out << man;
    }
    std::string chunk;
    {
        std::ifstream chunk_in(pack / "chunks" / "0_0_0.json");
        REQUIRE(chunk_in.good());
        chunk.assign(std::istreambuf_iterator<char>(chunk_in), std::istreambuf_iterator<char>());
    }
    const auto gob = chunk.find("srd51.monster.goblin");
    REQUIRE(gob != std::string::npos);
    chunk.replace(gob, std::string("srd51.monster.goblin").size(), "srd51.monster.werewolf");
    const auto hash = chunk.find("\"content_hash\"");
    REQUIRE(hash != std::string::npos);
    const auto line_end = chunk.find('\n', hash);
    chunk.erase(hash, line_end - hash + 1);
    {
        std::ofstream chunk_out(pack / "chunks" / "0_0_0.json");
        chunk_out << chunk;
    }

    {
        Session::Options opt{{root.string(), SLICE_PACK_ROOT}, {"test.form"}, 1, true};
        std::string err;
        auto session = Session::open(opt, &err);
        REQUIRE_MESSAGE(session, err);
        const ViewModel before = session->view();
        const ActorView* wolf = nullptr;
        for (const ActorView& a : before.actors)
            if (a.content_id == "srd51.monster.werewolf") wolf = &a;
        REQUIRE(wolf);
        CHECK(wolf->form_id.empty());
        const uint32_t wolf_id = wolf->id;
        REQUIRE(session->force_shape_form(wolf_id, "hybrid", &err));
        const ViewModel after = session->view();
        const ActorView* shaped = nullptr;
        for (const ActorView& a : after.actors)
            if (a.id == wolf_id) shaped = &a;
        REQUIRE(shaped);
        CHECK(shaped->form_id == "hybrid");
    }
    std::filesystem::remove_all(root, ec);
}

uint32_t crc32_of(const uint8_t* data, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= data[i];
        for (int b = 0; b < 8; ++b) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

void put_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(uint8_t(v >> 24));
    out.push_back(uint8_t(v >> 16));
    out.push_back(uint8_t(v >> 8));
    out.push_back(uint8_t(v));
}

void png_chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    put_be32(out, uint32_t(data.size()));
    const size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    put_be32(out, crc32_of(out.data() + start, out.size() - start));
}

// Solid RGBA PNG. Stored deflate, so the test needs no zlib encoder.
void write_solid_png(const std::filesystem::path& path, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b) {
    std::vector<uint8_t> raw;
    raw.reserve(h * (1 + w * 4));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        for (uint32_t x = 0; x < w; ++x) {
            raw.push_back(r);
            raw.push_back(g);
            raw.push_back(b);
            raw.push_back(255);
        }
    }
    std::vector<uint8_t> z;
    z.push_back(0x78);
    z.push_back(0x01);
    size_t off = 0;
    while (off < raw.size()) {
        const size_t n = std::min<size_t>(65535, raw.size() - off);
        z.push_back(off + n == raw.size() ? 1 : 0);
        z.push_back(uint8_t(n));
        z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n));
        z.push_back(uint8_t((~n) >> 8));
        z.insert(z.end(), raw.begin() + std::ptrdiff_t(off), raw.begin() + std::ptrdiff_t(off + n));
        off += n;
    }
    uint32_t a = 1, ad = 0;
    for (uint8_t v : raw) {
        a += v;
        if (a >= 65521) a -= 65521;
        ad += a;
        if (ad >= 65521) ad -= 65521;
    }
    put_be32(z, (ad << 16) | a);

    std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<uint8_t> ihdr;
    put_be32(ihdr, w);
    put_be32(ihdr, h);
    ihdr.push_back(8);
    ihdr.push_back(6);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    png_chunk(png, "IHDR", ihdr);
    png_chunk(png, "IDAT", z);
    png_chunk(png, "IEND", {});
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out.good());
    out.write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
    REQUIRE(out.good());
}

const Quad* quad_tex(const std::vector<Quad>& qs, uint32_t tw, uint32_t th) {
    const Quad* found = nullptr;
    int n = 0;
    for (const Quad& q : qs)
        if (q.tw == tw && q.th == th) { found = &q; ++n; }
    if (n != 1) return nullptr;
    return found;
}

const Quad* body_quad(const std::vector<Quad>& qs) {
    for (const Quad& q : qs)
        if (q.tw == 32 && q.th == 48) return &q;
    return nullptr;
}

ActorView paperdoll_rat(std::string_view form_id, BodySize size) {
    ActorView a;
    a.id = 1;
    a.name = "RAT";
    a.tile = {3, 3};
    a.hp = a.hp_max = 33;
    a.visual_kind = "paperdoll";
    a.kit = "paperdoll";
    a.content_id = "srd51.monster.wererat";
    a.form_id = std::string(form_id);
    a.body_size = size;
    a.footprint = 1;
    return a;
}

// Paperdoll shapechangers draw a form kit only when that kit directory exists at the
// live size bin. True form and a form with no kit stay on the 28x44 pawn. Shared-bin
// and base-kit colors are present so a fallback would be visible in the capture.
TEST_CASE("paperdoll shapechanger draws its form kit and otherwise stays a paperdoll") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-paperdoll-form-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    write_solid_png(root / "frames" / "small" / "se" / "mon_small_se_idle_00.png", 24, 32, 20, 40, 220);
    write_solid_png(root / "frames" / "medium" / "se" / "mon_medium_se_idle_00.png", 32, 48, 20, 40, 220);
    write_solid_png(root / "srd" / "wererat" / "small" / "se" / "mon_wererat_small_se_idle_00.png", 24, 32, 20, 180, 40);
    write_solid_png(root / "srd" / "wererat" / "medium" / "se" / "mon_wererat_medium_se_idle_00.png", 32, 48, 20, 180, 40);
    write_solid_png(root / "srd" / "wererat-rat-form" / "small" / "se" / "mon_wererat-rat-form_small_se_idle_00.png",
                    24, 32, 220, 30, 30);
    write_solid_png(root / "srd" / "wererat-hybrid-form" / "medium" / "se" / "mon_wererat-hybrid-form_medium_se_idle_00.png",
                    32, 48, 220, 140, 20);
    {
        std::ofstream clips(root / "clips.json");
        clips << R"({
  "kits": [
    {"id": "standin.small", "kind": "standin", "bin": "small",
     "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]},
    {"id": "standin.medium", "kind": "standin", "bin": "medium",
     "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]}
  ]
})";
    }

    const std::string root_s = root.string();
    const std::string clips_s = (root / "clips.json").string();
    auto drawn = [&](const ActorView& actor) {
        CaptureDevice dev;
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        return draw_quads(dev, view, scene(actor));
    };

    // True form: paperdoll pawn, even though base and shared kits are on disk.
    {
        const std::vector<Quad> qs = drawn(paperdoll_rat("", BodySize::Medium));
        CHECK(quad_tex(qs, 28, 44));
        CHECK(quad_tex(qs, 32, 48) == nullptr);
        CHECK(quad_tex(qs, 24, 32) == nullptr);
    }

    // Rat form is Small. The form kit is the 24x32 canvas, not the base or shared small kit.
    {
        CaptureDevice dev;
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const ViewModel vm = scene(paperdoll_rat("rat", BodySize::Small));
        const FootprintGeom fp = footprint_geom(vm.actors[0].tile, 1, 64.f, 32.f);
        const Vec2f centre = view.tile_center_px(fp.centre_iso.x, fp.centre_iso.y);
        CHECK(view.actors_focus_px(vm).y == doctest::Approx(centre.y + (fp.ring_h * 0.5f - 32.f) * 0.5f));
        const std::vector<Quad> qs = draw_quads(dev, view, vm);
        const Quad* body = quad_tex(qs, 24, 32);
        REQUIRE(body);
        CHECK(body->r == 220);
        CHECK(body->g == 30);
        CHECK(body->b == 30);
        CHECK(quad_tex(qs, 28, 44) == nullptr);
        CHECK(std::fabs(body->w() - 24.f) < 0.01f);
        CHECK(std::fabs(body->h() - 32.f) < 0.01f);
    }

    // Hybrid form is Medium and draws the 32x48 hybrid kit.
    {
        const std::vector<Quad> qs = drawn(paperdoll_rat("hybrid", BodySize::Medium));
        const Quad* body = quad_tex(qs, 32, 48);
        REQUIRE(body);
        CHECK(body->r == 220);
        CHECK(body->g == 140);
        CHECK(body->b == 20);
        CHECK(quad_tex(qs, 28, 44) == nullptr);
    }

    // A form with no kit directory stays the paperdoll. Base and shared kits must not
    // appear, and a missing frame must not become a magenta canvas.
    {
        const std::vector<Quad> qs = drawn(paperdoll_rat("wolf", BodySize::Medium));
        CHECK(quad_tex(qs, 28, 44));
        CHECK(quad_tex(qs, 32, 48) == nullptr);
        CHECK(quad_tex(qs, 24, 32) == nullptr);
        for (const Quad& q : qs) {
            const bool magenta = q.r == 255 && q.g == 0 && q.b == 255;
            const bool base = q.r == 20 && q.g == 180 && q.b == 40;
            const bool shared = q.r == 20 && q.g == 40 && q.b == 220;
            CHECK_FALSE(magenta);
            CHECK_FALSE(base);
            CHECK_FALSE(shared);
        }
    }

    // The rat kit lives only under small/. A Medium body must not pick that directory
    // up by falling through to another bin.
    {
        const std::vector<Quad> qs = drawn(paperdoll_rat("rat", BodySize::Medium));
        CHECK(quad_tex(qs, 28, 44));
        CHECK(quad_tex(qs, 24, 32) == nullptr);
        CHECK(quad_tex(qs, 32, 48) == nullptr);
    }

    std::filesystem::remove_all(root, ec);
}

TEST_CASE("session paperdoll wererat draws the published form kit") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-paperdoll-form-session-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root);
    const auto pack = root / "test.form";
    std::filesystem::copy(std::filesystem::path(SLICE_PACK_ROOT) / SLICE_PACK, pack,
                          std::filesystem::copy_options::recursive);
    std::string man;
    {
        std::ifstream man_in(pack / "manifest.json");
        REQUIRE(man_in.good());
        man.assign(std::istreambuf_iterator<char>(man_in), std::istreambuf_iterator<char>());
    }
    man.replace(man.find("\"sample.vertical_slice\""), 23, "\"test.form\"");
    {
        std::ofstream man_out(pack / "manifest.json");
        man_out << man;
    }
    std::string chunk;
    {
        std::ifstream chunk_in(pack / "chunks" / "0_0_0.json");
        REQUIRE(chunk_in.good());
        chunk.assign(std::istreambuf_iterator<char>(chunk_in), std::istreambuf_iterator<char>());
    }
    const auto gob = chunk.find("srd51.monster.goblin");
    REQUIRE(gob != std::string::npos);
    chunk.replace(gob, std::string("srd51.monster.goblin").size(), "srd51.monster.wererat");
    const auto hash = chunk.find("\"content_hash\"");
    REQUIRE(hash != std::string::npos);
    const auto line_end = chunk.find('\n', hash);
    chunk.erase(hash, line_end - hash + 1);
    {
        std::ofstream chunk_out(pack / "chunks" / "0_0_0.json");
        chunk_out << chunk;
    }

    const auto art = root / "standins";
    write_solid_png(art / "srd" / "wererat-rat-form" / "small" / "se" / "mon_wererat-rat-form_small_se_idle_00.png",
                    24, 32, 220, 30, 30);
    write_solid_png(art / "frames" / "small" / "se" / "mon_small_se_idle_00.png", 24, 32, 20, 40, 220);
    write_solid_png(art / "frames" / "medium" / "se" / "mon_medium_se_idle_00.png", 32, 48, 20, 40, 220);
    {
        std::ofstream clips(art / "clips.json");
        clips << R"({
  "kits": [
    {"id": "standin.small", "kind": "standin", "bin": "small",
     "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]},
    {"id": "standin.medium", "kind": "standin", "bin": "medium",
     "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]}
  ]
})";
    }

    {
        Session::Options opt{{root.string(), SLICE_PACK_ROOT}, {"test.form"}, 1, true};
        std::string err;
        auto session = Session::open(opt, &err);
        REQUIRE_MESSAGE(session, err);
        const std::string art_s = art.string();
        const std::string clips_s = (art / "clips.json").string();

        auto find_rat = [](const ViewModel& vm) -> const ActorView* {
            for (const ActorView& a : vm.actors)
                if (a.content_id == "srd51.monster.wererat") return &a;
            return nullptr;
        };
        auto draw_actor = [&](const ActorView& actor) {
            CaptureDevice dev;
            SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, art_s, clips_s);
            ViewModel vm;
            TileView t;
            t.tile = actor.tile;
            t.kind = TileKind::Floor;
            vm.tiles.push_back(t);
            vm.actors.push_back(actor);
            return draw_quads(dev, view, vm);
        };

        const ViewModel before = session->view();
        const ActorView* rat = find_rat(before);
        REQUIRE(rat);
        CHECK(rat->visual_kind == "paperdoll");
        CHECK(rat->form_id.empty());
        CHECK(rat->standin_bin.empty());
        CHECK(rat->body_size == BodySize::Medium);
        const uint32_t rat_id = rat->id;
        {
            const std::vector<Quad> qs = draw_actor(*rat);
            CHECK(quad_tex(qs, 28, 44));
            CHECK(quad_tex(qs, 24, 32) == nullptr);
        }

        REQUIRE(session->force_shape_form(rat_id, "rat", &err));
        const ViewModel rat_form = session->view();
        const ActorView* shaped = find_rat(rat_form);
        REQUIRE(shaped);
        CHECK(shaped->form_id == "rat");
        CHECK(shaped->body_size == BodySize::Small);
        CHECK(shaped->visual_kind == "paperdoll");
        {
            const std::vector<Quad> qs = draw_actor(*shaped);
            const Quad* body = nullptr;
            for (const Quad& q : qs)
                if (q.tw == 24 && q.th == 32 && q.r == 220 && q.g == 30 && q.b == 30) body = &q;
            REQUIRE(body);
            CHECK(std::fabs(body->w() - 24.f) < 0.01f);
            CHECK(std::fabs(body->h() - 32.f) < 0.01f);
        }

        // Hybrid has no kit in this fixture. The published form stays a paperdoll.
        REQUIRE(session->force_shape_form(rat_id, "hybrid", &err));
        const ViewModel hybrid = session->view();
        const ActorView* mixed = find_rat(hybrid);
        REQUIRE(mixed);
        CHECK(mixed->form_id == "hybrid");
        CHECK(mixed->body_size == BodySize::Medium);
        {
            const std::vector<Quad> qs = draw_actor(*mixed);
            bool pawn = false;
            for (const Quad& q : qs)
                if (q.tw == 28 && q.th == 44) pawn = true;
            CHECK(pawn);
            for (const Quad& q : qs) {
                const bool medium_canvas = q.tw == 32 && q.th == 48;
                const bool magenta = q.r == 255 && q.g == 0 && q.b == 255;
                const bool shared = q.r == 20 && q.g == 40 && q.b == 220;
                CHECK_FALSE(medium_canvas);
                CHECK_FALSE(magenta);
                CHECK_FALSE(shared);
            }
        }
    }
    std::filesystem::remove_all(root, ec);
}

void write_medium_idle_clips(const std::filesystem::path& root) {
    std::ofstream clips(root / "clips.json");
    clips << R"({
  "kits": [{
    "id": "standin.medium",
    "kind": "standin",
    "bin": "medium",
    "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]
  }]
})";
}

ActorView standin_medium(std::string_view content_id, std::string_view form_id) {
    ActorView a = body(1, {3, 3});
    a.visual_kind = "standin";
    a.standin_bin = "medium";
    a.kit = "standin.medium";
    a.clip = "idle";
    a.content_id = std::string(content_id);
    a.form_id = std::string(form_id);
    a.body_size = BodySize::Medium;
    return a;
}

const Quad* medium_body(const std::vector<Quad>& qs) {
    const Quad* body = quad_tex(qs, 32, 48);
    REQUIRE(body);
    return body;
}

// kit_for caches a missing form kit and does not stat the tree again. A stand-in
// actor keeps the base or shared kit even after that form directory appears.
TEST_CASE("kit_for cached form miss keeps the stand-in fallback") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-kit-form-miss-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    write_solid_png(root / "frames" / "medium" / "se" / "mon_medium_se_idle_00.png", 32, 48, 20, 40, 220);
    write_solid_png(root / "srd" / "werewolf" / "medium" / "se" / "mon_werewolf_medium_se_idle_00.png", 32, 48, 20, 180, 40);
    write_medium_idle_clips(root);

    const std::string root_s = root.string();
    const std::string clips_s = (root / "clips.json").string();
    const auto form_png = root / "srd" / "werewolf-hybrid-form" / "medium" / "se" /
                          "mon_werewolf-hybrid-form_medium_se_idle_00.png";
    const auto shared_form_png = root / "srd" / "wererat-hybrid-form" / "medium" / "se" /
                                 "mon_wererat-hybrid-form_medium_se_idle_00.png";

    {
        CaptureDevice dev;
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const ViewModel wolf = scene(standin_medium("srd51.monster.werewolf", "hybrid"));
        const std::vector<Quad> first_qs = draw_quads(dev, view, wolf);
        const Quad* first = medium_body(first_qs);
        CHECK(first->r == 20);
        CHECK(first->g == 180);
        CHECK(first->b == 40);
        const std::vector<Quad> second_qs = draw_quads(dev, view, wolf);
        const Quad* second = medium_body(second_qs);
        CHECK(second->r == 20);
        CHECK(second->g == 180);
        CHECK(second->b == 40);

        write_solid_png(form_png, 32, 48, 220, 30, 30);
        const std::vector<Quad> cached_qs = draw_quads(dev, view, wolf);
        const Quad* cached = medium_body(cached_qs);
        CHECK(cached->r == 20);
        CHECK(cached->g == 180);
        CHECK(cached->b == 40);
    }
    {
        CaptureDevice fresh_dev;
        SliceView fresh(fresh_dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const std::vector<Quad> loaded_qs =
            draw_quads(fresh_dev, fresh, scene(standin_medium("srd51.monster.werewolf", "hybrid")));
        const Quad* loaded = medium_body(loaded_qs);
        CHECK(loaded->r == 220);
        CHECK(loaded->g == 30);
        CHECK(loaded->b == 30);
    }

    {
        CaptureDevice dev;
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const ViewModel rat = scene(standin_medium("srd51.monster.wererat", "hybrid"));
        const std::vector<Quad> first_qs = draw_quads(dev, view, rat);
        const Quad* first = medium_body(first_qs);
        CHECK(first->r == 20);
        CHECK(first->g == 40);
        CHECK(first->b == 220);
        const std::vector<Quad> second_qs = draw_quads(dev, view, rat);
        const Quad* second = medium_body(second_qs);
        CHECK(second->r == 20);
        CHECK(second->g == 40);
        CHECK(second->b == 220);

        write_solid_png(shared_form_png, 32, 48, 220, 140, 20);
        const std::vector<Quad> cached_qs = draw_quads(dev, view, rat);
        const Quad* cached = medium_body(cached_qs);
        CHECK(cached->r == 20);
        CHECK(cached->g == 40);
        CHECK(cached->b == 220);
    }
    {
        CaptureDevice fresh_dev;
        SliceView fresh(fresh_dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const std::vector<Quad> loaded_qs =
            draw_quads(fresh_dev, fresh, scene(standin_medium("srd51.monster.wererat", "hybrid")));
        const Quad* loaded = medium_body(loaded_qs);
        CHECK(loaded->r == 220);
        CHECK(loaded->g == 140);
        CHECK(loaded->b == 20);
    }

    std::filesystem::remove_all(root, ec);
}

// form_kit_only caches a missing form kit. A paperdoll in that form stays on the
// pawn even after the form directory appears. A new view picks the kit up.
TEST_CASE("form_kit_only cached miss keeps the paperdoll") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-paperdoll-form-miss-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    write_solid_png(root / "frames" / "medium" / "se" / "mon_medium_se_idle_00.png", 32, 48, 20, 40, 220);
    write_solid_png(root / "srd" / "wererat" / "medium" / "se" / "mon_wererat_medium_se_idle_00.png", 32, 48, 20, 180, 40);
    write_medium_idle_clips(root);

    const std::string root_s = root.string();
    const std::string clips_s = (root / "clips.json").string();
    const auto form_png = root / "srd" / "wererat-hybrid-form" / "medium" / "se" /
                          "mon_wererat-hybrid-form_medium_se_idle_00.png";
    const ViewModel vm = scene(paperdoll_rat("hybrid", BodySize::Medium));

    {
        CaptureDevice dev;
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const std::vector<Quad> first = draw_quads(dev, view, vm);
        CHECK(quad_tex(first, 28, 44));
        CHECK(quad_tex(first, 32, 48) == nullptr);
        const std::vector<Quad> second = draw_quads(dev, view, vm);
        CHECK(quad_tex(second, 28, 44));
        CHECK(quad_tex(second, 32, 48) == nullptr);

        write_solid_png(form_png, 32, 48, 220, 140, 20);
        const std::vector<Quad> cached = draw_quads(dev, view, vm);
        CHECK(quad_tex(cached, 28, 44));
        CHECK(quad_tex(cached, 32, 48) == nullptr);
        for (const Quad& q : cached) {
            const bool base = q.r == 20 && q.g == 180 && q.b == 40;
            const bool shared = q.r == 20 && q.g == 40 && q.b == 220;
            const bool form = q.r == 220 && q.g == 140 && q.b == 20;
            CHECK_FALSE(base);
            CHECK_FALSE(shared);
            CHECK_FALSE(form);
        }
    }
    {
        CaptureDevice fresh_dev;
        SliceView fresh(fresh_dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const std::vector<Quad> loaded_qs = draw_quads(fresh_dev, fresh, vm);
        const Quad* loaded = medium_body(loaded_qs);
        CHECK(loaded->r == 220);
        CHECK(loaded->g == 140);
        CHECK(loaded->b == 20);
    }

    std::filesystem::remove_all(root, ec);
}

// Two form-kit misses on one view use separate cache keys. Adding one kit later
// does not make the other miss resolve, and neither miss is retried.
TEST_CASE("two cached form misses on one view stay separate") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-two-form-miss-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    write_solid_png(root / "frames" / "medium" / "se" / "mon_medium_se_idle_00.png", 32, 48, 20, 40, 220);
    write_solid_png(root / "srd" / "werewolf" / "medium" / "se" / "mon_werewolf_medium_se_idle_00.png", 32, 48, 20, 180, 40);
    write_medium_idle_clips(root);

    const std::string root_s = root.string();
    const std::string clips_s = (root / "clips.json").string();
    const ViewModel wolf = scene(standin_medium("srd51.monster.werewolf", "hybrid"));
    const ViewModel rat = scene(standin_medium("srd51.monster.wererat", "hybrid"));

    {
        CaptureDevice dev;
        SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const std::vector<Quad> wolf_qs = draw_quads(dev, view, wolf);
        const Quad* wolf_body = medium_body(wolf_qs);
        CHECK(wolf_body->r == 20);
        CHECK(wolf_body->g == 180);
        CHECK(wolf_body->b == 40);
        const std::vector<Quad> rat_qs = draw_quads(dev, view, rat);
        const Quad* rat_body = medium_body(rat_qs);
        CHECK(rat_body->r == 20);
        CHECK(rat_body->g == 40);
        CHECK(rat_body->b == 220);

        write_solid_png(root / "srd" / "werewolf-hybrid-form" / "medium" / "se" /
                            "mon_werewolf-hybrid-form_medium_se_idle_00.png",
                        32, 48, 220, 30, 30);
        const std::vector<Quad> wolf_cached = draw_quads(dev, view, wolf);
        const Quad* wolf_still = medium_body(wolf_cached);
        CHECK(wolf_still->r == 20);
        CHECK(wolf_still->g == 180);
        CHECK(wolf_still->b == 40);
        const std::vector<Quad> rat_cached = draw_quads(dev, view, rat);
        const Quad* rat_still = medium_body(rat_cached);
        CHECK(rat_still->r == 20);
        CHECK(rat_still->g == 40);
        CHECK(rat_still->b == 220);
    }
    {
        CaptureDevice fresh_dev;
        SliceView fresh(fresh_dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
        const std::vector<Quad> wolf_qs = draw_quads(fresh_dev, fresh, wolf);
        const Quad* wolf_form = medium_body(wolf_qs);
        CHECK(wolf_form->r == 220);
        CHECK(wolf_form->g == 30);
        CHECK(wolf_form->b == 30);
        const std::vector<Quad> rat_qs = draw_quads(fresh_dev, fresh, rat);
        const Quad* rat_shared = medium_body(rat_qs);
        CHECK(rat_shared->r == 20);
        CHECK(rat_shared->g == 40);
        CHECK(rat_shared->b == 220);
    }

    std::filesystem::remove_all(root, ec);
}

// A large form kit is the 48x64 canvas, feet pivot (24, 63).
TEST_CASE("paperdoll large form kit draws the 48x64 canvas") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-paperdoll-large-form-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    write_solid_png(root / "srd" / "werebear-hybrid-form" / "large" / "se" /
                        "mon_werebear-hybrid-form_large_se_idle_00.png",
                    48, 64, 180, 90, 20);
    {
        std::ofstream clips(root / "clips.json");
        clips << R"({
  "kits": [{
    "id": "standin.large",
    "kind": "standin",
    "bin": "large",
    "clips": [{"id": "idle", "frames": 1, "fps": 6, "mode": "loop"}]
  }]
})";
    }

    CaptureDevice dev;
    const std::string root_s = root.string();
    const std::string clips_s = (root / "clips.json").string();
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);
    ActorView bear;
    bear.id = 1;
    bear.name = "BEAR";
    bear.tile = {3, 3};
    bear.hp = bear.hp_max = 34;
    bear.visual_kind = "paperdoll";
    bear.kit = "paperdoll";
    bear.content_id = "srd51.monster.werebear";
    bear.form_id = "hybrid";
    bear.body_size = BodySize::Large;
    bear.footprint = 1;
    const ViewModel vm = scene(bear);
    const FootprintGeom fp = footprint_geom(bear.tile, 1, 64.f, 32.f);
    const Vec2f centre = view.tile_center_px(fp.centre_iso.x, fp.centre_iso.y);
    const std::vector<Quad> qs = draw_quads(dev, view, vm);
    const Quad* form_body = quad_tex(qs, 48, 64);
    REQUIRE(form_body);
    CHECK(form_body->r == 180);
    CHECK(form_body->g == 90);
    CHECK(form_body->b == 20);
    CHECK(std::fabs(form_body->w() - 48.f) < 0.01f);
    CHECK(std::fabs(form_body->h() - 64.f) < 0.01f);
    CHECK(form_body->x0 + 24.f == doctest::Approx(centre.x));
    CHECK(form_body->y0 + 63.f == doctest::Approx(centre.y));
    CHECK(quad_tex(qs, 28, 44) == nullptr);

    std::filesystem::remove_all(root, ec);
}

// A paperdoll form kit hides equipment overlays. The same gear still draws on
// the paperdoll pawn when no form kit is worn.
TEST_CASE("paperdoll form kit skips equipment overlays") {
    const auto root = std::filesystem::temp_directory_path() / ("isoforge-paperdoll-form-equip-" + form_test_suffix());
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    write_solid_png(root / "srd" / "wererat-hybrid-form" / "medium" / "se" /
                        "mon_wererat-hybrid-form_medium_se_idle_00.png",
                    32, 48, 220, 140, 20);
    write_medium_idle_clips(root);

    const std::string root_s = root.string();
    const std::string clips_s = (root / "clips.json").string();
    CaptureDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT, root_s, clips_s);

    ActorView doll = paperdoll_rat("", BodySize::Medium);
    doll.equipment.push_back(sword());
    const std::vector<Quad> pawn_qs = draw_quads(dev, view, scene(doll));
    CHECK(quad_tex(pawn_qs, 28, 44));
    CHECK(count_sized(pawn_qs, 3.f, 16.f) == 1);

    ActorView shaped = paperdoll_rat("hybrid", BodySize::Medium);
    shaped.equipment.push_back(sword());
    const std::vector<Quad> form_qs = draw_quads(dev, view, scene(shaped));
    const Quad* form = quad_tex(form_qs, 32, 48);
    REQUIRE(form);
    CHECK(form->r == 220);
    CHECK(form->g == 140);
    CHECK(form->b == 20);
    CHECK(count_sized(form_qs, 3.f, 16.f) == 0);
    CHECK(quad_tex(form_qs, 28, 44) == nullptr);

    std::filesystem::remove_all(root, ec);
}
