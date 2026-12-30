#include "slice_view.hpp"

#include "aoe_overlay.hpp"
#include "breath_overlay.hpp"
#include "daylight_radius.hpp"
#include "equip_visuals.hpp"
#include "footprint_visuals.hpp"
#include "iso2d/altitude.hpp"
#include "iso2d/jump_hop.hpp"
#include "iso2d/zone_look.hpp"
#include "assets/clip_registry.hpp"
#include "presentation/equip_art.hpp"
#include "presentation/standin.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace slice {

using namespace eng;
using namespace eng::render;

namespace {
#include "font_data.inl"

constexpr int kTileW = 64, kTileH = 32, kWallH = 40, kElevPx = 8;
static_assert(iso2d::kAltPxPer5Ft == kElevPx);   // one 5 ft step, on the floor and in the air
constexpr int kPawnW = 28, kPawnH = 44;
constexpr int kCellW = 6, kCellH = 8, kAtlasCols = 16;

struct Image {
    uint32_t w, h;
    std::vector<std::byte> px;
    Image(uint32_t w_, uint32_t h_) : w(w_), h(h_), px(size_t(w_) * h_ * 4) {}
    void put(uint32_t x, uint32_t y, float r, float g, float b, float a = 1.f) {
        auto* p = &px[(size_t(y) * w + x) * 4];
        auto c = [](float v) { return std::byte(uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f)); };
        p[0] = c(r); p[1] = c(g); p[2] = c(b); p[3] = c(a);
    }
};

float diamond(float px, float py, float oy) {
    return std::fabs(px + 0.5f - kTileW / 2.f) / (kTileW / 2.f) + std::fabs(py + 0.5f - oy - kTileH / 2.f) / (kTileH / 2.f);
}
uint32_t hash2(uint32_t x, uint32_t y) {   // presentation-only speckle
    uint32_t h = x * 374761393u + y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

Image floor_tile(float r, float g, float b, float speckle) {
    Image im(kTileW, kTileH);
    for (uint32_t y = 0; y < im.h; ++y)
        for (uint32_t x = 0; x < im.w; ++x) {
            const float d = diamond(float(x), float(y), 0);
            if (d > 1.f) continue;
            float s = d > 0.9f ? 0.7f : 1.f;
            if (speckle > 0 && (hash2(x, y) & 15) == 0) s *= 1.f - speckle;
            im.put(x, y, r * s, g * s, b * s);
        }
    return im;
}

Image block(int height, float r, float g, float b) {
    Image im(kTileW, uint32_t(kTileH + height));
    for (uint32_t y = 0; y < im.h; ++y)
        for (uint32_t x = 0; x < im.w; ++x) {
            const float cx = std::fabs(x + 0.5f - kTileW / 2.f) / (kTileW / 2.f);
            const float top_lower = kTileH / 2.f + (kTileH / 2.f) * (1.f - cx);
            const float d = diamond(float(x), float(y), 0);
            float s = 0;
            if (d <= 1.f) s = d > 0.9f ? 0.85f : 1.f;
            else if (cx <= 1.f && y + 0.5f >= top_lower && y + 0.5f < top_lower + height) {
                s = x < kTileW / 2 ? 0.55f : 0.72f;
                if (((y + (x < kTileW / 2 ? x / 2 : (kTileW - x) / 2)) % 10) == 0) s *= 0.8f;   // brick courses
            } else continue;
            im.put(x, y, r * s, g * s, b * s);
        }
    return im;
}

Image ring() {
    Image im(kTileW, kTileH);
    for (uint32_t y = 0; y < im.h; ++y)
        for (uint32_t x = 0; x < im.w; ++x) {
            const float d = diamond(float(x), float(y), 0);
            if (d <= 0.95f && d >= 0.72f) im.put(x, y, 1, 1, 1, 0.9f);
        }
    return im;
}

// White pawn (tinted per team): base disc, body, head. Anchor at the feet.
Image pawn() {
    Image im(kPawnW, kPawnH);
    const float cx = kPawnW / 2.f;
    for (uint32_t y = 0; y < im.h; ++y)
        for (uint32_t x = 0; x < im.w; ++x) {
            const float fx = x + 0.5f - cx, fy = y + 0.5f;
            const float head = std::hypot(fx, fy - 9.f);
            const float bodyw = 5.f + (fy - 16.f) * 0.32f;
            const bool body = fy >= 15.f && fy <= kPawnH - 5.f && std::fabs(fx) <= bodyw;
            const bool base = std::hypot(fx / 13.f, (fy - (kPawnH - 5.f)) / 4.5f) <= 1.f;
            float s = 0;
            if (head <= 7.f) s = 1.f - 0.25f * std::max(0.f, fx / 7.f);
            else if (body) s = 0.9f - 0.3f * std::max(0.f, fx / bodyw);
            else if (base) s = 0.6f;
            else continue;
            const bool edge = head > 6.f && head <= 7.f;
            im.put(x, y, edge ? s * 0.6f : s, edge ? s * 0.6f : s, edge ? s * 0.6f : s);
        }
    return im;
}

Image font_atlas() {
    const uint32_t n = uint32_t(std::size(kGlyphs));
    const uint32_t rows = (n + kAtlasCols - 1) / kAtlasCols;
    Image im(kAtlasCols * kCellW, rows * kCellH);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t ox = (i % kAtlasCols) * kCellW, oy = (i / kAtlasCols) * kCellH;
        for (uint32_t r = 0; r < 7; ++r)
            for (uint32_t c = 0; c < 5; ++c)
                if (kGlyphs[i].rows[r] & (0x10 >> c)) im.put(ox + c, oy + r, 1, 1, 1);
    }
    return im;
}

Color mul(Color a, Color b) { return {a.r * b.r, a.g * b.g, a.b * b.b, a.a * b.a}; }


constexpr float kGlowMaxScale = 1.5f;   // glow sprite size cap, in tiles

int floor_mod32(int v) { return ((v % 32) + 32) % 32; }

#ifndef SLICE_STANDIN_ROOT
#define SLICE_STANDIN_ROOT ""
#endif
#ifndef SLICE_CLIP_FILE
#define SLICE_CLIP_FILE ""
#endif
#ifndef SLICE_EQUIP_ART_ROOT
#define SLICE_EQUIP_ART_ROOT ""
#endif

const char* facing_name(Facing f) {
    switch (f) {
    case Facing::SouthWest: return "sw";
    case Facing::NorthEast: return "ne";
    case Facing::NorthWest: return "nw";
    default: return "se";
    }
}

Color tint_for(const ActorView& a) {
    Color c = a.is_pc ? Color::rgba8(90, 150, 255) : Color::rgba8(110, 200, 80);
    if (a.dead) c = Color::rgba8(90, 90, 90, 200);
    else if (a.down) c = Color::rgba8(150, 120, 120, 230);
    // Invisible tokens that are still drawn (fog-Visible to fog_team, or same-team) ghost out.
    if (a.invisible && !a.dead) c.a *= 0.38f;
    return c;
}
} // namespace

struct SliceView::Textures {
    IRenderDevice& dev;
    TextureId raised_block, floor, rubble, raised, door, water, unknown, wall, ring, pawn, white, font;
    uint32_t font_w = 0, font_h = 0;
    explicit Textures(IRenderDevice& d) : dev(d) {
        auto make = [&](const Image& im, const char* name) {
            TextureDesc td{};
            td.w = im.w; td.h = im.h; td.fmt = Format::RGBA8_UNORM; td.filter = Filter::Nearest; td.debug_name = name;
            return dev.create_texture(td, im.px);
        };
        floor = make(floor_tile(0.52f, 0.52f, 0.56f, 0.25f), "floor");
        rubble = make(floor_tile(0.50f, 0.42f, 0.33f, 0.6f), "rubble");
        raised = make(floor_tile(0.68f, 0.66f, 0.62f, 0.15f), "raised");
        raised_block = make(block(kElevPx, 0.68f, 0.66f, 0.62f), "raised_block");
        door = make(floor_tile(0.60f, 0.40f, 0.22f, 0.3f), "door");
        water = make(floor_tile(0.25f, 0.45f, 0.75f, 0.1f), "water");
        unknown = make(floor_tile(0.8f, 0.2f, 0.8f, 0.f), "unknown");
        wall = make(block(kWallH, 0.62f, 0.58f, 0.52f), "wall");
        ring = make(::slice::ring(), "ring");
        pawn = make(::slice::pawn(), "pawn");
        Image w(1, 1); w.put(0, 0, 1, 1, 1);
        white = make(w, "white");
        Image f = font_atlas(); font_w = f.w; font_h = f.h;
        font = make(f, "font");
    }
    ~Textures() {
        for (TextureId t : {raised_block, floor, rubble, raised, door, water, unknown, wall, ring, pawn, white, font}) dev.destroy(t);
    }
    TextureId ground(TileKind k) const {
        switch (k) {
        case TileKind::Floor: return floor;
        case TileKind::Rubble: return rubble;
        case TileKind::Raised: return raised;
        case TileKind::Door: return door;
        case TileKind::Water: return water;
        default: return unknown;
        }
    }
};

struct SliceView::StandinCache {
    IRenderDevice& dev;
    std::filesystem::path root;
    assets::ClipFile clips;
    bool clips_ok = false;
    struct Bin {
        presentation::MonsterStandinKit kit;
        std::vector<TextureId> tex;
    };
    // nullopt: this bin was looked up and is not on disk. Map nodes stay put, so a Bin* is stable.
    // A per-monster key is "{content_id}|{bin}", or "{content_id}|{form_id}|{bin}" while a
    // Shapechanger form kit is in use. shared_fallback remembers a monster whose
    // srd/{slug}/{bin} directory is missing, so the next frame uses the shared bin kit.
    // A missing form kit is cached as nullopt on that form key. Neither miss is retried:
    // this view's stand-in root is fixed for its lifetime, and a retry would re-stat the
    // tree every frame. Art that lands later is picked up by constructing a new SliceView.
    // Map nodes stay put, so a Bin* already handed out stays valid.
    // mutable: a const focus / label query fills the same cache the draw uses.
    mutable std::map<std::string, std::optional<Bin>, std::less<>> bins;
    mutable std::set<std::string, std::less<>> shared_fallback;
    std::map<uint32_t, Vec2i> tiles;
    // body_for records the tile here. prepare publishes it after the label pass, so a
    // draws_standin call in that pass still sees the tile the body compared against.
    mutable std::map<uint32_t, Vec2i> pending_tiles;

    explicit StandinCache(IRenderDevice& d, std::filesystem::path standin_root, std::filesystem::path clip_file)
        : dev(d), root(std::move(standin_root)) {
        if (!clip_file.empty() && !assets::load_clip_file(clip_file, clips))
            clips_ok = true;
    }
    ~StandinCache() {
        for (auto& slot : bins)
            if (slot.second)
                for (TextureId t : slot.second->tex) dev.destroy(t);
    }
    StandinCache(const StandinCache&) = delete;
    StandinCache& operator=(const StandinCache&) = delete;

    const assets::ClipRegistry* registry(std::string_view bin) const {
        if (!clips_ok) return nullptr;
        const std::string id = std::string("standin.") + std::string(bin);
        for (const assets::ClipRegistry& k : clips.kits)
            if (k.id == id) return &k;
        return nullptr;
    }

    // True when body_for draws a stand-in canvas. Same bin, kit_for, and clip as that draw,
    // including the idle-to-walk remap. An empty bin is medium. A missing kit, or a clip the
    // kit does not load, is false, and the pawn grows instead.
    // Does not publish the walk-tile map. Pose existence does not depend on t: every frame of
    // a loaded clip is in the kit, so t 0 answers the same yes/no as the draw's clock.
    bool draws_standin(const ActorView& a) const {
        return resolve_body(a, 0.0, false).has_value();
    }

    // Label and camera follow the body this frame draws: canvas height at scale 1 when the
    // stand-in draws, pawn height at pawn_scale when it falls back to the grown pawn.
    LabelBodyAnchor label_anchor(const ActorView& a, float pawn_h, float pawn_scale) const {
        if (!draws_standin(a)) return label_body_anchor(false, 0.f, pawn_h, pawn_scale);
        const std::string bin = draw_bin(a);
        return label_body_anchor(true, float(presentation::standin_canvas(bin).h), pawn_h, pawn_scale);
    }

    Bin* load_bin(const std::string& key, const std::filesystem::path& kit_root, const std::string& bin_name,
                  std::string_view slug) const {
        const auto [it, inserted] = bins.try_emplace(key, std::nullopt);
        if (!inserted) return it->second ? &*it->second : nullptr;
        const assets::ClipRegistry* reg = registry(bin_name);
        if (kit_root.empty() || !reg) return nullptr;
        std::vector<presentation::KitClip> specs;
        for (const assets::Clip& c : reg->clips) {
            if (c.frames < 1 || c.fps < 1) continue;
            presentation::ClipMode mode = presentation::ClipMode::Loop;
            if (c.mode == "once") mode = presentation::ClipMode::Once;
            else if (c.mode == "hold_last") mode = presentation::ClipMode::HoldLast;
            else if (!c.mode.empty() && c.mode != "loop") continue;
            specs.push_back({c.id, c.frames, c.fps, mode});
        }
        auto kit = presentation::MonsterStandinKit::load(kit_root, bin_name, specs, slug);
        if (!kit) return nullptr;
        Bin loaded;
        loaded.kit = std::move(*kit);
        loaded.tex.reserve(loaded.kit.frame_count());
        for (size_t i = 0; i < loaded.kit.frame_count(); ++i) {
            const presentation::StandinFrameView fr = loaded.kit.frame_at(i);
            TextureDesc td{};
            td.w = fr.image->w;
            td.h = fr.image->h;
            td.fmt = Format::RGBA8_UNORM;
            td.filter = Filter::Nearest;
            td.debug_name = "standin";
            const auto px = std::span<const uint8_t>(fr.image->rgba.data(), fr.image->rgba.size());
            loaded.tex.push_back(dev.create_texture(td, std::as_bytes(px)));
        }
        it->second = std::move(loaded);
        return &*it->second;
    }

    Bin* bin_for(const std::string& name) const { return load_bin(name, root, name, {}); }

    // Live size bin. Paperdoll actors publish an empty standin_bin; the form's size
    // is ActorView::body_size, copied from Combatant::size after the form change.
    static const char* bin_of_size(BodySize size) {
        switch (size) {
        case BodySize::Tiny: return "tiny";
        case BodySize::Small: return "small";
        case BodySize::Medium: return "medium";
        case BodySize::Large: return "large";
        case BodySize::Huge: return "huge";
        case BodySize::Gargantuan: return "gargantuan";
        }
        return "medium";
    }

    std::string draw_bin(const ActorView& a) const {
        if (a.visual_kind == "paperdoll") return bin_of_size(a.body_size);
        return a.standin_bin.empty() ? std::string("medium") : a.standin_bin;
    }

    // Form kit only. resolve_standin_kit falls back to the base creature kit; a slug
    // that is not shape_form_art_dir is a miss. A paperdoll with no form kit stays a
    // paperdoll and must not pick up that fallback or the shared bin.
    Bin* form_kit_only(std::string_view monster_id, const std::string& bin_name, std::string_view form_id) const {
        if (monster_id.empty() || form_id.empty()) return nullptr;
        const std::string form_dir = presentation::shape_form_art_dir(monster_id, form_id);
        if (form_dir.empty()) return nullptr;
        const std::string form_key = std::string(monster_id) + "|" + std::string(form_id) + "|" + bin_name;
        if (const auto it = bins.find(form_key); it != bins.end())
            return it->second ? &*it->second : nullptr;
        const presentation::StandinKitLoc loc =
            presentation::resolve_standin_kit(root, monster_id, bin_name, form_id);
        if (loc.per_monster && loc.slug == form_dir)
            return load_bin(form_key, loc.root, bin_name, loc.slug);
        // Cached miss. See the StandinCache comment: no retry for this view.
        bins.try_emplace(form_key, std::nullopt);
        return nullptr;
    }

    // Shapechanger form kit when srd/{creature}-{form}-form/{bin} exists, else the
    // per-monster kit when srd/{slug}/{bin} exists, otherwise the shared bin kit.
    // The per-monster kit loads se/sw/ne/nw files. It does not mirror se/ne.
    Bin* kit_for(std::string_view monster_id, const std::string& bin_name, std::string_view form_id) const {
        if (monster_id.empty()) return bin_for(bin_name);
        if (!form_id.empty()) {
            const std::string form_dir = presentation::shape_form_art_dir(monster_id, form_id);
            if (!form_dir.empty()) {
                const std::string form_key = std::string(monster_id) + "|" + std::string(form_id) + "|" + bin_name;
                if (const auto it = bins.find(form_key); it != bins.end()) {
                    if (it->second) return &*it->second;
                } else {
                    const presentation::StandinKitLoc loc =
                        presentation::resolve_standin_kit(root, monster_id, bin_name, form_id);
                    if (loc.per_monster && loc.slug == form_dir)
                        return load_bin(form_key, loc.root, bin_name, loc.slug);
                    // Cached miss. See the StandinCache comment: no retry for this view.
                    bins.try_emplace(form_key, std::nullopt);
                }
            }
        }
        const std::string specific = std::string(monster_id) + "|" + bin_name;
        if (shared_fallback.find(specific) != shared_fallback.end()) return bin_for(bin_name);
        if (const auto it = bins.find(specific); it != bins.end()) return it->second ? &*it->second : nullptr;
        const presentation::StandinKitLoc loc = presentation::resolve_standin_kit(root, monster_id, bin_name);
        if (!loc.per_monster) {
            shared_fallback.insert(specific);
            return bin_for(bin_name);
        }
        return load_bin(specific, loc.root, bin_name, loc.slug);
    }

    struct Body {
        TextureId tex{};
        uint32_t w = 0, h = 0;
        int pivot_x = 0, pivot_y = 0;
    };

    // Last published tile. pending_tiles is this frame's draw and is not visible yet, so the
    // label's draws_standin observes the same move body_for did.
    bool tile_moved(const ActorView& a) const {
        const auto prev = tiles.find(a.id);
        return prev != tiles.end() && prev->second != a.tile;
    }

    void publish_walk_tiles() {
        for (const auto& [id, tile] : pending_tiles) tiles[id] = tile;
        pending_tiles.clear();
    }

    // Authored se/sw/ne/nw frames, uv 0..1. Bin-kit west frames are flip+1px on disk.
    // A per-monster kit's west frames are the authored files, not a runtime mirror.
    // A UV swap would miss the bin kit's 1px shift.
    // size_short is stored by Core and not applied. Aliases come only from ClipRegistry::resolve.
    // `commit` records the tile for the next frame. draws_standin passes false.
    // A paperdoll stays on this path only while form_id is set and the form kit directory
    // exists at the live size bin. True form, and a form with no kit, return nullopt so
    // the pawn draw is unchanged. form_id is the published current_shape_id.
    std::optional<Body> resolve_body(const ActorView& a, double t, bool commit) const {
        const bool paperdoll_form = a.visual_kind == "paperdoll" && !a.form_id.empty();
        if (a.visual_kind != "standin" && !paperdoll_form) return std::nullopt;
        const std::string name = draw_bin(a);
        const assets::ClipRegistry* reg = registry(name);
        Bin* bin = paperdoll_form ? form_kit_only(a.content_id, name, a.form_id)
                                  : kit_for(a.content_id, name, a.form_id);
        if (!reg || !bin) return std::nullopt;
        std::string clip = a.clip.empty() ? std::string("idle") : a.clip;
        if (a.dead) clip = "death";
        const bool moved = tile_moved(a);
        if (commit) pending_tiles[a.id] = a.tile;
        // A hop is not a walk. The tile already reads as the landing; the body arcs there.
        if (clip == "idle" && moved && !a.hop.active) clip = "walk";
        const std::optional<std::string> resolved = reg->resolve(clip);
        if (!resolved) return std::nullopt;
        const presentation::StandinPose pose = bin->kit.pose(facing_name(a.facing), *resolved, t);
        if (pose.frame < 0 || size_t(pose.frame) >= bin->tex.size()) return std::nullopt;
        const presentation::StandinFrameView fr = bin->kit.frame_at(size_t(pose.frame));
        if (!fr.image) return std::nullopt;
        return Body{bin->tex[size_t(pose.frame)], fr.image->w, fr.image->h, fr.pivot_x, fr.pivot_y};
    }

    std::optional<Body> body_for(const ActorView& a, double t) { return resolve_body(a, t, true); }
};

struct SliceView::EquipArt {
    IRenderDevice& dev;
    presentation::EquipArtTable table;
    std::vector<TextureId> authored, mirrored;
    std::map<std::string, BodyAttach, std::less<>> attach;

    const BodyAttach& body_attach(const ActorView& a) {
        const std::string bin(attach_table_bin(a));
        const std::string key = a.visual_kind + "|" + a.content_id + "|" + bin;
        const auto [it, inserted] = attach.try_emplace(key);
        if (inserted) it->second = load_body_attach(SLICE_STANDIN_ROOT, a.content_id, bin, a.visual_kind);
        return it->second;
    }

    explicit EquipArt(IRenderDevice& d, std::string_view root) : dev(d) {
        table = presentation::EquipArtTable::load(std::filesystem::path{root});
        authored.resize(table.size());
        mirrored.resize(table.size());
        for (size_t i = 0; i < table.size(); ++i) {
            const presentation::EquipArtSprite* sprite = table.sprite_at(i);
            if (!sprite) continue;
            authored[i] = upload(sprite->image, "equip");
            const presentation::ImageRgba west = presentation::mirror_sprite_around_pivot(sprite->image, sprite->pivot_x);
            mirrored[i] = upload(west, "equip-west");
        }
    }
    ~EquipArt() {
        for (TextureId t : authored) if (t.valid()) dev.destroy(t);
        for (TextureId t : mirrored) if (t.valid()) dev.destroy(t);
    }
    EquipArt(const EquipArt&) = delete;
    EquipArt& operator=(const EquipArt&) = delete;

    TextureId upload(const presentation::ImageRgba& image, const char* name) {
        if (image.empty()) return {};
        TextureDesc td{};
        td.w = image.w;
        td.h = image.h;
        td.fmt = Format::RGBA8_UNORM;
        td.filter = Filter::Nearest;
        td.debug_name = name;
        const auto px = std::span<const uint8_t>(image.rgba.data(), image.rgba.size());
        return dev.create_texture(td, std::as_bytes(px));
    }
};

SliceView::SliceView(IRenderDevice& dev) : SliceView(dev, SLICE_EQUIP_ART_ROOT) {}

SliceView::SliceView(IRenderDevice& dev, std::string_view equip_kit_root)
    : SliceView(dev, equip_kit_root, SLICE_STANDIN_ROOT, SLICE_CLIP_FILE) {}

SliceView::SliceView(IRenderDevice& dev, std::string_view equip_kit_root, std::string_view standin_root,
                     std::string_view clip_file)
    : world_(dev, 8192), ui_(dev, 8192), lights_(dev), fogs_(dev), tex_(std::make_unique<Textures>(dev)),
      standins_(std::make_unique<StandinCache>(dev, std::filesystem::path{standin_root}, std::filesystem::path{clip_file})),
      equip_art_(std::make_unique<EquipArt>(dev, equip_kit_root)) {}

// Mirrors the LightFrame into per-chunk R8 light and fog maps. The tracked set (sampled + blocked
// chunks) is reconciled against the snapshot (robust to skipped frames). Blocked chunks are kept
// but never updated: they hold last frame's light and fog. Light uploads are shrunk to the texels
// that really changed; fog maps refresh on dirty_vis_chunks, new chunks, gaps or a team / on-off change.
void SliceView::sync_lights(const LightView& L) {
    const int fog_key = L.fog ? int(L.fog_team) : 256;
    if (!L.present || (L.frame == light_frame_ && fog_key == fog_key_)) return;
    const bool gap = light_frame_ != 0 && L.frame != light_frame_ + 1;   // missed frames: re-check every chunk
    const bool refog = gap || fog_key != fog_key_;
    light_frame_ = L.frame;
    fog_key_ = fog_key;
    auto same = [](const auto& a, const iso2d::LightChunkKey& k) { return a.cx == k.x && a.cy == k.y && a.level == k.level; };
    auto listed = [&](const auto& v, const iso2d::LightChunkKey& k) {
        for (const auto& c : v) if (same(c, k)) return true;
        return false;
    };
    std::vector<iso2d::LightChunkKey> add, rem;
    for (const auto& k : lights_.keys()) if (!listed(L.chunks, k) && !listed(L.blocked, k)) rem.push_back(k);
    for (const auto& c : L.chunks)
        if (!lights_.texture({c.cx, c.cy, c.level}).valid()) add.push_back({c.cx, c.cy, c.level});
    lights_.on_stream_delta(add, rem);
    fogs_.on_stream_delta(add, rem);
    for (const LightChunkView& c : L.chunks) {
        const iso2d::LightChunkKey k{c.cx, c.cy, c.level};
        const bool fresh = std::find(add.begin(), add.end(), k) != add.end();
        if (fresh || refog || listed(L.vis_dirty, k)) {
            if (c.has_fog) fogs_.update(k, c.seen_now, c.explored);
            else { std::array<uint8_t, iso2d::kLightTiles> all; all.fill(iso2d::fog_texel::kSeen); fogs_.update(k, all); }
        }
        bool dirty = gap || fresh;
        for (const LightDirtyView& d : L.dirty) if (same(d.chunk, k)) dirty = true;
        if (!dirty) continue;
        int x0 = 32, y0 = 32, x1 = -1, y1 = -1;
        const uint8_t* cur = lights_.texels(k);   // resolved once per chunk (was a map lookup per texel)
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                if (fresh || (cur ? cur[y * 32 + x] : 0) != c.samples[size_t(y * 32 + x)]) {
                    x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
        const RectI r = x1 < 0 ? RectI{} : RectI{x0, y0, x1 - x0 + 1, y1 - y0 + 1};
        lights_.update(k, std::span<const uint8_t, iso2d::kLightTiles>(c.samples), r);
    }
}

// Per-tile light tint + fog (Visible when there is no LightFrame). Reads the retained maps, so a
// blocked chunk shows what it showed last frame; an untracked tile is unseen.
Color SliceView::tile_tint(const LightView& L, Vec2i t, iso2d::Fog* fog_out) const {
    if (!L.present) { if (fog_out) *fog_out = iso2d::Fog::Visible; return {1, 1, 1, 1}; }
    const int32_t cx = t.x >= 0 ? t.x / 32 : -((-t.x + 31) / 32), cy = t.y >= 0 ? t.y / 32 : -((-t.y + 31) / 32);
    int16_t level = 0;
    for (const auto& c : L.chunks) if (c.cx == cx && c.cy == cy) level = c.level;
    for (const auto& c : L.blocked) if (c.cx == cx && c.cy == cy) level = c.level;
    const iso2d::LightChunkKey k{cx, cy, level};
    const Vec2i local{floor_mod32(t.x), floor_mod32(t.y)};
    const iso2d::Fog f = fogs_.fog(k, local);
    if (fog_out) *fog_out = f;
    return iso2d::light_tint(lights_.sample(k, local), f);
}

// Per-frame fast path for tile_tint: resolves each chunk's level and light / fog texels once (tile_tint scans the
// chunk lists and does two map lookups per tile). Same result as tile_tint for every tile; chunks it hasn't seen
// fall back to tile_tint itself.
struct SliceView::TintLookup {
    using Entry = TintEntry;
    const SliceView& v;
    const LightView& L;
    std::vector<Entry>& entries;
    const Entry* last = nullptr;
    TintLookup(const SliceView& view, const LightView& lv, std::vector<Entry>& scratch) : v(view), L(lv), entries(scratch) {
        entries.clear();
        if (!L.present) return;
        auto add = [&](int32_t cx, int32_t cy) {
            for (const Entry& e : entries) if (e.cx == cx && e.cy == cy) return;
            int16_t level = 0;   // same resolution as tile_tint: last match in chunks, then blocked
            for (const auto& c : L.chunks) if (c.cx == cx && c.cy == cy) level = c.level;
            for (const auto& c : L.blocked) if (c.cx == cx && c.cy == cy) level = c.level;
            const iso2d::LightChunkKey k{cx, cy, level};
            entries.push_back({cx, cy, v.lights_.texels(k), v.fogs_.texels(k)});
        };
        for (const auto& c : L.chunks) add(c.cx, c.cy);
        for (const auto& c : L.blocked) add(c.cx, c.cy);
    }
    Color operator()(Vec2i t, iso2d::Fog* fog_out = nullptr, uint8_t* packed_out = nullptr) {
        if (!L.present) {
            if (packed_out) *packed_out = 0;
            return v.tile_tint(L, t, fog_out);
        }
        const int32_t cx = t.x >= 0 ? t.x / 32 : -((-t.x + 31) / 32), cy = t.y >= 0 ? t.y / 32 : -((-t.y + 31) / 32);
        if (!last || last->cx != cx || last->cy != cy) {
            last = nullptr;
            for (const Entry& e : entries) if (e.cx == cx && e.cy == cy) { last = &e; break; }
            if (!last) {
                if (packed_out) *packed_out = 0;
                return v.tile_tint(L, t, fog_out);
            }
        }
        const int i = floor_mod32(t.y) * 32 + floor_mod32(t.x);
        const iso2d::Fog f = last->fog ? iso2d::fog_of_texel(last->fog[i]) : iso2d::Fog::Unexplored;
        const uint8_t packed = last->light ? last->light[i] : uint8_t(0);
        if (fog_out) *fog_out = f;
        if (packed_out) *packed_out = packed;
        return iso2d::light_tint(packed, f);
    }
};

SliceView::~SliceView() = default;

Vec2f SliceView::tile_center_px(float x, float y) const {
    const Vec2f p = world_.projection().to_screen(x, y);
    return {p.x, p.y + kTileH / 2.f};
}

int SliceView::advance_altitude(const ActorView& actor, uint32_t frame_ms) {
    AltTween* tween = nullptr;
    for (AltTween& t : alt_tween_)
        if (t.id == actor.id) { tween = &t; break; }
    if (!tween) {
        alt_tween_.push_back({actor.id, actor.alt_ft, actor.alt_ft, frame_ms});
        return actor.alt_ft;   // first sight snaps; a creature already aloft does not rise from 0
    }
    auto elapsed = [&](uint32_t start) {
        return frame_ms >= start ? frame_ms - start : iso2d::kAltTweenMs;
    };
    if (tween->to_ft != actor.alt_ft) {
        tween->from_ft = iso2d::altitude_displayed_ft(tween->from_ft, tween->to_ft, elapsed(tween->start_ms));
        tween->to_ft = actor.alt_ft;
        tween->start_ms = frame_ms;
    }
    return iso2d::altitude_displayed_ft(tween->from_ft, tween->to_ft, elapsed(tween->start_ms));
}

SliceView::HopFrame SliceView::advance_hop(const ActorView& actor, uint32_t frame_ms) {
    HopFrame f;
    f.x = float(actor.tile.x);
    f.y = float(actor.tile.y);
    if (!actor.hop.active || actor.hop.path.empty()) return f;
    HopTween* tween = nullptr;
    for (HopTween& t : hop_tween_)
        if (t.id == actor.id) { tween = &t; break; }
    if (!tween) {
        hop_tween_.push_back({actor.id, actor.hop.stamp, frame_ms});
        tween = &hop_tween_.back();
    } else if (tween->stamp != actor.hop.stamp) {
        tween->stamp = actor.hop.stamp;
        tween->start_ms = frame_ms;
    }
    const uint32_t elapsed = frame_ms >= tween->start_ms ? frame_ms - tween->start_ms : iso2d::kAltTweenMs;
    const iso2d::JumpHopSample s = iso2d::jump_hop_sample(actor.hop.path, actor.hop.arc_ft, elapsed);
    f.x = s.tile_x;
    f.y = s.tile_y;
    f.lift_ft = s.lift_ft;
    return f;
}

Vec2i SliceView::tile_at_screen(Vec2f screen_px, const iso2d::Camera& cam) const {
    // tile_center_px(tx, ty) is to_screen(tx + 0.5, ty + 0.5). Floor of that iso point is the tile.
    const Vec2f world = cam.screen_to_world(screen_px);
    const Vec2f iso = world_.projection().to_iso(world.x, world.y);
    return {int32_t(std::floor(iso.x)), int32_t(std::floor(iso.y))};
}

Vec2f SliceView::actors_focus_px(const ViewModel& vm) const {
    if (vm.actors.empty()) return tile_center_px(15.5f, 15.5f);
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (const ActorView& a : vm.actors) {
        const FootprintGeom fp = footprint_geom(a.tile, a.footprint, float(kTileW), float(kTileH));
        const Vec2f c = tile_center_px(fp.centre_iso.x, fp.centre_iso.y);
        const LabelBodyAnchor la = standins_->label_anchor(a, float(kPawnH), fp.pawn_scale);
        include_actor_bounds(x0, y0, x1, y1, c, fp, la.body_h, la.scale);
        // This actor's body top only. Subtracting from the running min would stack one lift
        // per flyer and also pull a grounded neighbour's top up with them. x and y1 stay.
        const float own_top = c.y - la.body_h * la.scale;
        y0 = std::min(y0, own_top - float(iso2d::altitude_lift_px(a.alt_ft)));
    }
    return {(x0 + x1) * 0.5f, (y0 + y1) * 0.5f};
}

void SliceView::rect(Vec2f px, Vec2f size, Color c, int32_t layer) {
    iso2d::Sprite s{tex_->white, size.x, size.y, 0, 0};
    s.tint = c;
    ui_.draw_px(s, px, layer, ui_seq_++);
}

void SliceView::text(std::string_view str, Vec2f px, float scale, Color c, int32_t layer) {
    float x = px.x;
    for (char ch : str) {
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
        int idx = -1;
        for (size_t i = 0; i < std::size(kGlyphs); ++i)
            if (kGlyphs[i].c == ch) { idx = int(i); break; }
        if (idx >= 0) {
            const float u0 = float((idx % kAtlasCols) * kCellW) / float(tex_->font_w);
            const float v0 = float((idx / kAtlasCols) * kCellH) / float(tex_->font_h);
            iso2d::Sprite s{tex_->font, 5 * scale, 7 * scale, 0, 0,
                            u0, v0, u0 + 5.f / float(tex_->font_w), v0 + 7.f / float(tex_->font_h)};
            s.tint = c;
            // Same y for the whole string: keep glyph order stable via the sequence key.
            ui_.draw_px(s, {x, px.y}, layer, ui_seq_++);
        }
        x += kCellW * scale;
    }
}

void SliceView::prepare(const ViewModel& vm, const iso2d::Camera& cam, uint32_t sw, uint32_t sh) {
    world_.begin();
    ui_.begin();
    ui_seq_ = 0;
    sync_lights(vm.light);
    const LightView& L = vm.light;
    TintLookup tint(*this, L, tint_entries_);
    auto visible = [&](const ActorView& a) {
        // Any footprint tile the shown team can see (or their own team) keeps the token.
        // Side 1 checks the anchor once, the same tile as before.
        const int n = footprint_side(a.footprint);
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                iso2d::Fog f;
                tint({a.tile.x + x, a.tile.y + y}, &f);
                if (f == iso2d::Fog::Visible || (L.fog && a.team == L.fog_team)) return true;
            }
        return false;
    };

    // ---- world: tiles ----
    for (const TileView& t : vm.tiles) {
        const Vec2f iso{float(t.tile.x), float(t.tile.y)};
        const float lift = float(t.elevation * kElevPx);
        const uint32_t key = uint32_t(t.tile.y * 32 + t.tile.x);
        if (t.kind == TileKind::Wall || t.layer >= 2) {
            iso2d::Sprite s{tex_->wall, float(kTileW), float(kTileH + kWallH), kTileW / 2.f, float(kWallH) + lift};
            s.tint = tint(t.tile);
            world_.draw(s, iso, 1, key, 0);
        } else if (t.elevation > 0 && t.layer == 0) {
            // Raised ground: a short block so the step has visible sides.
            iso2d::Sprite s{tex_->raised_block, float(kTileW), float(kTileH + kElevPx), kTileW / 2.f, lift};
            s.h = float(kTileH) + lift;   // stretch the side faces for multi-step elevation
            s.tint = tint(t.tile);
            world_.draw(s, iso, 0, key, t.layer);
        } else {
            iso2d::Sprite s{tex_->ground(t.kind), float(kTileW), float(kTileH), kTileW / 2.f, lift};
            s.tint = tint(t.tile);
            world_.draw(s, iso, 0, key, t.layer);
        }
    }
    // Persistent spell zones, then the generic heavy-obscurement haze for a tile no known heavy
    // look covers. Same depth slot as the old haze: layer 0, entity key = tile.y * 32 + tile.x, z = 1.
    // Non-visible tiles stay bare (no current zone, no invented fog of war).
    if (!vm.zones.empty() || L.present) {
        for (const TileView& t : vm.tiles) {
            if (t.kind == TileKind::Wall || t.layer >= 2) continue;
            iso2d::Fog f = iso2d::Fog::Visible;
            uint8_t packed = 0;
            if (L.present) tint(t.tile, &f, &packed);
            if (f != iso2d::Fog::Visible) continue;
            const Vec2f iso{float(t.tile.x), float(t.tile.y)};
            const float lift = float(t.elevation * kElevPx);
            const uint32_t key = uint32_t(t.tile.y * 32 + t.tile.x);
            bool heavy_look = false;
            for (const ZoneOverlayView& z : vm.zones) {
                if (std::find(z.tiles.begin(), z.tiles.end(), t.tile) == z.tiles.end()) continue;
                const iso2d::ZoneLook* look = iso2d::zone_look_for(z.content_id);
                if (!look) continue;
                iso2d::Sprite fill{tex_->ground(t.kind), float(kTileW), float(kTileH), kTileW / 2.f, lift};
                fill.tint = iso2d::zone_fill_tint(*look, t.tile.x, t.tile.y, vm.anim_phase);
                world_.draw(fill, iso, iso2d::kZoneOverlayLayer, key, iso2d::kZoneOverlayZ);
                if (iso2d::zone_tile_is_edge(z.tiles, t.tile) && iso2d::zone_draws_edge(*look, t.tile)) {
                    iso2d::Sprite rim{tex_->ring, float(kTileW), float(kTileH), kTileW / 2.f, lift};
                    rim.tint = iso2d::zone_edge_tint(*look, t.tile.x, t.tile.y);
                    world_.draw(rim, iso, iso2d::kZoneOverlayLayer, key, iso2d::kZoneOverlayZ);
                }
                if (look->obscure == iso2d::ZoneObscure::Heavy) heavy_look = true;
            }
            if (L.present && !heavy_look && (packed & iso2d::light_bits::kObscuredHeavy) != 0) {
                iso2d::Sprite haze{tex_->ground(t.kind), float(kTileW), float(kTileH), kTileW / 2.f, lift};
                haze.tint = {0.55f, 0.65f, 0.90f, 0.30f};
                world_.draw(haze, iso, iso2d::kZoneOverlayLayer, key, iso2d::kZoneOverlayZ);
            }
        }
    }
    // Daylight bright radius and dim band. Reads published LightView sources only.
    // No-op when no Daylight source is lit, so existing overlay goldens stay put.
    paint_daylight_radius(DaylightRadiusGfx{world_, tex_->floor, tex_->ring, kTileW, kTileH, kElevPx}, vm);
    // Feet shown this frame. The tween starts when alt_ft changes. First sight snaps, so a
    // creature already aloft does not rise from 0. Drop a tween whose actor left the view.
    std::erase_if(alt_tween_, [&](const AltTween& t) {
        for (const ActorView& a : vm.actors)
            if (a.id == t.id) return false;
        return true;
    });
    std::vector<int> shown_ft;
    shown_ft.reserve(vm.actors.size());
    for (const ActorView& a : vm.actors) shown_ft.push_back(advance_altitude(a, vm.frame_ms));
    // Hop sample for this frame. Inactive (an ordinary move) is the actor's tile and 0 ft,
    // so the draws below match a snap. A jump's shadow follows this ground point.
    std::vector<HopFrame> hop_at;
    hop_at.reserve(vm.actors.size());
    for (const ActorView& a : vm.actors) hop_at.push_back(advance_hop(a, vm.frame_ms));
    // Ground shadow: one floor diamond per footprint tile, above the floor and the zone overlay
    // (same depth slot, submitted after them) and under layer-1 tokens. None at altitude 0
    // and none at the ends of a hop. It uses the tile's elevation lift. The token's own draw
    // does not, so on a raised tile the shadow sits on the floor while the sprite's extra lift
    // is only the altitude (plus the hop arc) above that draw. During a hop the diamonds slide
    // along the logged path; they are not lifted with the body.
    {
        auto floor_elev = [&](Vec2i t) {
            const TileView* found = nullptr;
            for (const TileView& tv : vm.tiles) {
                if (tv.tile != t || tv.kind == TileKind::Wall || tv.layer >= 2) continue;
                if (!found || tv.layer < found->layer) found = &tv;
            }
            return found ? int(found->elevation) : 0;
        };
        for (size_t ai = 0; ai < vm.actors.size(); ++ai) {
            const ActorView& a = vm.actors[ai];
            const int shadow_ft = shown_ft[ai] + hop_at[ai].lift_ft;
            if (shadow_ft <= 0 || !visible(a)) continue;
            const int n = footprint_side(a.footprint);
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x) {
                    const float hx = hop_at[ai].x + float(x);
                    const float hy = hop_at[ai].y + float(y);
                    const Vec2i t{int(std::floor(hx)), int(std::floor(hy))};
                    const float floor_lift = float(floor_elev(t) * kElevPx);
                    const iso2d::AltitudeShadowSprite shadow =
                        iso2d::altitude_shadow_sprite(shadow_ft, float(kTileW), float(kTileH), floor_lift);
                    if (!shadow.draw) continue;
                    iso2d::Sprite s{tex_->floor, shadow.w, shadow.h, shadow.anchor_x, shadow.anchor_y};
                    s.tint = {0.04f, 0.05f, 0.07f, shadow.alpha};
                    world_.draw(s, {hx, hy}, iso2d::kZoneOverlayLayer, iso2d::zone_overlay_key(t.x, t.y),
                                iso2d::kZoneOverlayZ);
                }
        }
    }
    // ---- world: actors (placeholder pawns), current-turn ring ----
    if (L.present) {   // glows under lit sources (presentation; entity-anchored ones follow the drawn token)
        for (const auto& [id, st] : L.visuals) {   // content visual wins; defaults stay the fallback
            const iso2d::GlowStyle* cur = palette_.override_for(id);
            const bool same = cur && cur->color.r == st.color.r && cur->color.g == st.color.g && cur->color.b == st.color.b &&
                              cur->color.a == st.color.a && cur->intensity == st.intensity && cur->flicker == st.flicker;
            if (!same)
                palette_.set_override(id, st);   // only on change: no per-frame string copies / map inserts
        }
        std::vector<iso2d::GlowSource>& glows = glows_;
        glows_from(L, palette_, glows);
        std::vector<iso2d::GlowAnchor>& anchors = anchors_;
        anchors.clear();
        for (size_t ai = 0; ai < vm.actors.size(); ++ai) {
            const ActorView& a = vm.actors[ai];
            const FootprintGeom fp = footprint_geom(a.tile, a.footprint, float(kTileW), float(kTileH));
            const Vec2f off{hop_at[ai].x - float(a.tile.x), hop_at[ai].y - float(a.tile.y)};
            anchors.push_back({a.id, {fp.centre_iso.x + off.x, fp.centre_iso.y + off.y}});   // side 1: the anchor tile, as before
        }
        iso2d::follow_anchors(glows, anchors);
        for (const iso2d::GlowSource& gs : glows) {
            iso2d::Fog gf;
            tint({int(std::floor(gs.tile.x)), int(std::floor(gs.tile.y))}, &gf);
            if (gf != iso2d::Fog::Visible) continue;   // no glow where the shown team sees nothing now
            // Token-local halo: grows with the source radius but stays capped, so it never paints
            // over tiles the sim's light map leaves Dark (the light map carries the actual area).
            const float k = std::clamp(gs.radius_tiles / 4.f, 1.f, kGlowMaxScale);
            iso2d::Sprite g{tex_->ring, kTileW * k, kTileH * k, kTileW * k / 2.f, kTileH * (k - 1.f) / 2.f};
            g.tint = iso2d::glow_tint(gs);
            // Entity halos sit on the footprint centre but sort as the front tile, so the creature's
            // own front floors (same layer) do not cover them. Side 1: bias 0, iso is the tile.
            Vec2f glow_iso = gs.tile;
            if (gs.anchor == iso2d::GlowAnchorKind::Entity)
                for (size_t ai = 0; ai < vm.actors.size(); ++ai)
                    if (vm.actors[ai].id == gs.anchor_id) {
                        const ActorView& a = vm.actors[ai];
                        const FootprintGeom fp = footprint_geom(a.tile, a.footprint, float(kTileW), float(kTileH));
                        const Vec2f off{hop_at[ai].x - float(a.tile.x), hop_at[ai].y - float(a.tile.y)};
                        glow_iso = {fp.sort_iso.x + off.x, fp.sort_iso.y + off.y};
                        g.anchor_y += fp.centre_anchor_y;
                        break;
                    }
            world_.draw(g, glow_iso, 0, gs.key, 8);
        }
    }
    for (size_t ai = 0; ai < vm.actors.size(); ++ai) {
        const ActorView& a = vm.actors[ai];
        if (!visible(a)) continue;
        // Drawn on the front tile; centre_anchor_y slides art up onto the footprint centre.
        // Ground rings sort there too. The volume sorts at centre_iso (the 1x1 reference).
        // Side 1: the two points are the tile and the slide is 0, so the draw matches before.
        // Altitude subtracts height_tiles inside make_sort_key and adds lift to the body anchor.
        // A hop adds its own arc on top of that, through the same px-per-foot scale, and slides
        // the ground point along the logged path. The selection ring, the base ring, and the
        // unseen-target mark stay on that ground point. An ordinary move has no hop, so iso is
        // the tile and the lift is altitude only.
        const int shown = shown_ft[ai];
        const int hop_ft = hop_at[ai].lift_ft;
        const float lift = float(iso2d::altitude_lift_px(shown) + iso2d::altitude_lift_px(hop_ft));
        const float height_tiles = iso2d::altitude_sort_tiles(shown) + iso2d::altitude_sort_tiles(hop_ft);
        const FootprintGeom fp = footprint_geom(a.tile, a.footprint, float(kTileW), float(kTileH));
        const Vec2f hop_off{hop_at[ai].x - float(a.tile.x), hop_at[ai].y - float(a.tile.y)};
        const Vec2f iso{fp.sort_iso.x + hop_off.x, fp.sort_iso.y + hop_off.y};
        const Vec2f centre = actor_sort_iso(fp);
        const Vec2f actor_sort{centre.x + hop_off.x, centre.y + hop_off.y};
        auto footprint_ring = [&](Color c, int32_t layer, int32_t z, Vec2f sort) {
            iso2d::Sprite r{tex_->ring, fp.ring_w, fp.ring_h, fp.ring_anchor_x, fp.ring_anchor_y};
            r.tint = c;
            world_.draw(r, iso, sort, layer, a.id, z);
        };
        // Current-turn selection, or a dim base ring for a multi-tile creature that is not
        // selected. Either one covers the whole NxN diamond. A 1x1 that is not current draws none.
        if (a.current) footprint_ring(Color::rgba8(255, 220, 60), 0, 9, iso);
        else if (fp.n > 1) footprint_ring(Color::rgba8(236, 238, 244, 180), 0, 9, iso);
        // Loaded stand-in art is the canvas, drawn 1:1. Enlarge, Transform, and squeeze change
        // the footprint (and the rings) and not this size: grow stays false for as long as the
        // kit is the body. The centre slide still puts the feet on the footprint centre;
        // grow_lift is only the pawn's. A missing kit leaves standin empty and the pawn grows.
        const std::optional<StandinCache::Body> standin = standins_->body_for(a, present_s_);
        const bool grow_body = !standin;
        // Body size and unscaled anchor, before the pip. The pip uses this anchor; the body
        // draw stays below the pip so z order is unchanged.
        float pw = float(kPawnW), ph = float(kPawnH), pax = kPawnW / 2.f;
        float body_pay = pawn_body_anchor_y(float(kPawnH), float(kTileH));
        TextureId body_tex = tex_->pawn;
        if (standin) {
            pw = float(standin->w);
            ph = float(standin->h);
            pax = float(standin->pivot_x);
            body_pay = standin_body_anchor_y(float(standin->pivot_y), float(kTileH));
            body_tex = standin->tex;
        }
        // Unseen target: a small slate-cyan diamond on the ground. It is not the full-tile current-turn
        // ring (gold, z 9) and not a Faerie Fire outline (full-tile purple on the actor). Alpha stays
        // well above the Invisible ghost (~0.38): this is a mark, not a fade of the token.
        if (!a.seen_by_viewer) {
            constexpr float k = 0.62f;
            float w = float(kTileW) * k, h = float(kTileH) * k, ax = kTileW * k / 2.f, ay = 0.f;
            place_on_footprint(w, h, ax, ay, fp, false);
            iso2d::Sprite u{tex_->ring, w, h, ax, ay};
            u.tint = Color::rgba8(64, 176, 196, 220);
            world_.draw(u, iso, 0, a.id, 4);
        }
        // Unseen attacker: a coral pip beside the head. They can affect the viewer while the viewer
        // cannot see them. A pip, not a ring, so it does not stack with the outline. One z above
        // kZOutline keeps the pip in front of that ring. ay follows the unscaled body anchor
        // (pawn stays 26). ax stays -8. Same grow as the body: 1:1 when the stand-in canvas is drawn.
        if (a.unseen_attacker) {
            float w = 5.f, h = 9.f, ax = -8.f, ay = unseen_attacker_pip_ay(body_pay);
            place_on_footprint(w, h, ax, ay, fp, grow_body);
            ay += lift;
            iso2d::Sprite pip{tex_->white, w, h, ax, ay};
            pip.tint = Color::rgba8(232, 84, 58, 235);
            world_.draw(pip, iso, actor_sort, 1, a.id, kZOutline + 1, height_tiles);
        }
        // Pawn feet at the footprint centre; drawn on the wall layer so walls in front occlude it.
        // A stand-in uses its feet pivot instead, and keeps the construction palette (light tint only).
        iso2d::Fog af;
        const Vec2i lit{int(std::lround(hop_at[ai].x)) + (fp.centre_tile.x - a.tile.x),
                        int(std::lround(hop_at[ai].y)) + (fp.centre_tile.y - a.tile.y)};
        const Color at = tint(lit, &af);
        Color lit_by = af == iso2d::Fog::Visible ? at : iso2d::light_tint(0, iso2d::Fog::Visible);
        if (L.present) lit_by = mul(lit_by, {1.6f, 1.6f, 1.6f, 1.f});   // tokens stay readable in dim light
        if (a.invisible && !a.dead) lit_by.a *= 0.38f;   // ghost equipment with the body
        float pay = body_pay;
        place_on_footprint(pw, ph, pax, pay, fp, grow_body);
        pay += lift;
        iso2d::Sprite p{body_tex, pw, ph, pax, pay};
        if (standin) {
            p.tint = lit_by;   // authored west frames, uv 0..1 (flip+1px is in the pixels, not a uv swap)
        } else {
            // Own-team tokens in remembered/unseen tiles still draw, lit as Dark (presentation).
            p.tint = mul(tint_for(a), af == iso2d::Fog::Visible ? at : iso2d::light_tint(0, iso2d::Fog::Visible));
            if (L.present) p.tint = mul(p.tint, {1.6f, 1.6f, 1.6f, 1.f});
        }
        // A paperdoll form kit is the whole body. Worn gear stays on the paperdoll
        // pawn, and is not layered over the form canvas.
        const bool paperdoll_form_kit = standin && a.visual_kind == "paperdoll";
        if (a.equipment.empty() || paperdoll_form_kit) {
            world_.draw(p, iso, actor_sort, 1, a.id, kZBody, height_tiles);
        } else {
            // Equipment layers (equip_visuals.hpp): fixed z around the body inside the actor's sort key.
            for (const EquipLayer& l : equip_layers(a, equip_art_->body_attach(a), &equip_art_->table)) {
                if (l.part == EquipPart::Body) { world_.draw(p, iso, actor_sort, 1, a.id, kZBody, height_tiles); continue; }
                const EquipArtChoice art = equip_art_choice(&equip_art_->table, *l.item, l.part, a.facing, equip_size_bin(a));
                if (art.sprite && art.sprite->key < equip_art_->authored.size()) {
                    const TextureId tex = art.mirror_x ? equip_art_->mirrored[art.sprite->key] : equip_art_->authored[art.sprite->key];
                    if (tex.valid()) {
                        const eng::Vec2f anchor = equip_sprite_anchor(art.sprite->pivot_x, art.sprite->pivot_y, l.at);
                        float w = float(art.sprite->image.w), h = float(art.sprite->image.h), ax = anchor.x, ay = anchor.y;
                        place_on_footprint(w, h, ax, ay, fp, grow_body);
                        ay += lift;
                        iso2d::Sprite s{tex, w, h, ax, ay};
                        s.tint = lit_by;
                        world_.draw(s, iso, actor_sort, 1, a.id, l.z, height_tiles);
                        continue;
                    }
                }
                for (const EquipQuad& q : equip_quads(*l.item, l.part, l.at)) {
                    float w = q.size.x, h = q.size.y, ax = q.size.x / 2.f - q.at.x, ay = q.size.y - q.at.y;
                    // Same scale as the body. Bottom-centre sits on the token anchor + q.at.
                    place_on_footprint(w, h, ax, ay, fp, grow_body);
                    ay += lift;
                    iso2d::Sprite s{tex_->white, w, h, ax, ay};
                    s.tint = q.emissive ? q.color : mul(q.color, lit_by);
                    if (a.invisible && !a.dead && q.emissive) s.tint.a *= 0.38f;
                    world_.draw(s, iso, actor_sort, 1, a.id, l.z, height_tiles);
                }
            }
        }
        // Faerie Fire outline: after body / equip so the ring sits on top of the token.
        // The same diamond as the base ring, so it covers the whole footprint.
        if (a.outlined && !a.dead)
            footprint_ring(Color::rgba8(200, 120, 255, a.invisible ? 140 : 220), 1, kZOutline, actor_sort);
    }
    // Area-spell preview. Own z slots (aoe_overlay.hpp); not the zone loop and not draw_cover.
    paint_area_overlay(AreaOverlayGfx{world_, tex_->floor, tex_->ring, kTileW, kTileH, kElevPx}, vm);
    // Breath bursts. Own z (5 fill, 6 rim). Alpha blend only; the batch pipeline is not changed.
    paint_breath_overlay(BreathOverlayGfx{world_, tex_->floor, tex_->ring, tex_->white, kTileW, kTileH, kElevPx}, vm);
    world_.prepare(cam);

    // ---- overlay (screen px) ----
    const Color white{1, 1, 1, 1}, dim = Color::rgba8(170, 175, 190), gold = Color::rgba8(255, 220, 60);
    // HP bars + names above each actor.
    for (size_t ai = 0; ai < vm.actors.size(); ++ai) {
        const ActorView& a = vm.actors[ai];
        if (!visible(a)) continue;
        const FootprintGeom fp = footprint_geom(a.tile, a.footprint, float(kTileW), float(kTileH));
        const LabelBodyAnchor la = standins_->label_anchor(a, float(kPawnH), fp.pawn_scale);
        const Vec2f hop_off{hop_at[ai].x - float(a.tile.x), hop_at[ai].y - float(a.tile.y)};
        Vec2f head_w = footprint_head_px(tile_center_px(fp.centre_iso.x + hop_off.x, fp.centre_iso.y + hop_off.y),
                                         la.body_h, la.scale);
        head_w.y -= float(iso2d::altitude_lift_px(shown_ft[ai]) + iso2d::altitude_lift_px(hop_at[ai].lift_ft));
        const Vec2f head = cam.world_to_screen(head_w);
        const float bw = 40.f * fp.pawn_scale, bh = 5.f;   // bar stays footprint-wide
        const Vec2f bp{head.x - bw / 2.f, head.y - 12.f};
        rect({bp.x - 1, bp.y - 1}, {bw + 2, bh + 2}, Color::rgba8(0, 0, 0, 200), 10);
        const float frac = a.hp_max > 0 ? std::clamp(float(a.hp) / float(a.hp_max), 0.f, 1.f) : 0.f;
        const Color hc = frac > 0.5f ? Color::rgba8(80, 210, 90) : frac > 0.25f ? Color::rgba8(230, 190, 60) : Color::rgba8(220, 60, 50);
        rect(bp, {bw * frac, bh}, hc, 11);
        const float nw = float(a.name.size() * kCellW);
        text(a.name, {head.x - nw / 2.f, bp.y - 10.f}, 1.f, a.current ? gold : white);
    }
    // Top-left panel: turn + HP.
    const float s2 = 2.f;
    const float panel_h = 30.f + 20.f * float(vm.actors.size());
    rect({8, 8}, {300, panel_h}, Color::rgba8(10, 12, 18, 200), 5);
    if (vm.sim_live) {
        std::string head = "ROUND " + std::to_string(vm.round) + "  " + (vm.ended ? std::string("ENDED") : "TURN: " + vm.turn);
        text(head, {16, 16}, s2, gold);
    } else {
        text("STATIC CHUNK VIEW", {16, 16}, s2, gold);
    }
    float y = 40.f;
    if (!vm.pending.empty()) {
        text(vm.pending, {320, 16}, s2, Color::rgba8(255, 140, 60));
    }
    for (const ActorView& a : vm.actors) {
        if (!visible(a)) continue;
        std::string line = (a.current ? "> " : "  ") + a.name + " HP " + std::to_string(a.hp) + "/" + std::to_string(a.hp_max);
        if (a.dead) line += " DEAD";
        else if (a.down) line += " DOWN";
        text(line, {16, y}, s2, a.current ? white : dim);
        y += 20.f;
    }
    // Top-right: debug panel (e.g. the debug equip view). Nothing is drawn while it is empty.
    if (!vm.debug_panel.empty()) {
        const float pw = 420.f, px = float(sw) - pw - 8.f, plh = 14.f;
        rect({px, 8}, {pw, plh * float(vm.debug_panel.size()) + 12.f}, Color::rgba8(10, 12, 18, 220), 5);
        float py = 14.f;
        for (const std::string& l : vm.debug_panel) {
            text(l, {px + 8.f, py}, 1.5f, !l.empty() && l[0] == '>' ? gold : white);
            py += plh;
        }
    }
    // Bottom-left: combat log + help.
    const float lh = 12.f;
    float ly = float(sh) - 24.f - lh * float(vm.log.size());
    if (!vm.log.empty()) rect({8, ly - 6}, {380, lh * float(vm.log.size()) + 8}, Color::rgba8(10, 12, 18, 170), 5);
    for (const std::string& l : vm.log) { text(l, {16, ly}, 1.5f, dim); ly += lh; }
    const std::string help = vm.status.empty() ? std::string("SPACE: STEP  A: AUTO  ARROWS: PAN  WHEEL/+/-: ZOOM  ESC: QUIT") : vm.status;
    text(help, {16, float(sh) - 16.f}, 1.f, dim);
    draw_cover(vm, cam);
    if (const std::string cap = area_caption_line(vm); !cap.empty()) {
        const float cap_panel_h = 30.f + 20.f * float(vm.actors.size());
        float cap_y = 12.f + cap_panel_h;
        if (vm.cover.present || !vm.cover.note.empty()) cap_y += 16.f;
        const Color col = vm.area.present ? area_fill_tint(vm.area.shape, vm.area.pulse_ms) : Color::rgba8(170, 176, 188);
        const Color ink = col.a > 0.f ? Color{col.r, col.g, col.b, 1.f} : Color::rgba8(170, 176, 188);
        text(cap, {16.f, cap_y}, 1.5f, ink, 32);
    }

    ui_.prepare({{0, 0}, sw, sh, 1.f});
    // After every draws_standin in this frame (focus is a separate call and does not commit).
    standins_->publish_walk_tiles();
}

namespace {
Color cover_color(CoverLevel level) {
    switch (level) {
    case CoverLevel::Half: return Color::rgba8(70, 210, 255, 230);
    case CoverLevel::ThreeQuarters: return Color::rgba8(255, 170, 40, 235);
    case CoverLevel::Total: return Color::rgba8(255, 64, 72, 240);
    case CoverLevel::None: break;
    }
    return Color::rgba8(170, 176, 188, 190);
}
float cover_thickness(CoverLevel level) {
    switch (level) {
    case CoverLevel::Half: return 4.f;
    case CoverLevel::ThreeQuarters: return 6.f;
    case CoverLevel::Total: return 8.f;
    case CoverLevel::None: break;
    }
    return 3.f;
}
const char* cover_plate(CoverLevel level) {
    switch (level) {
    case CoverLevel::Half: return "1/2";
    case CoverLevel::ThreeQuarters: return "3/4";
    case CoverLevel::Total: return "TOTAL";
    case CoverLevel::None: break;
    }
    return "NONE";
}
const char* cover_bonus_label(CoverLevel level) {
    switch (level) {
    case CoverLevel::Half: return " +2";
    case CoverLevel::ThreeQuarters: return " +5";
    case CoverLevel::None:
    case CoverLevel::Total: break;
    }
    return "";
}
} // namespace

void SliceView::draw_cover(const ViewModel& vm, const iso2d::Camera& cam) {
    const CoverDebugView& c = vm.cover;
    if (!c.present && c.note.empty()) return;
    auto name_of = [&](uint32_t id) -> std::string {
        for (const ActorView& a : vm.actors)
            if (a.id == id) return a.name;
        return "?";
    };
    // Under the turn panel so the badge on the map and this line don't fight the HP bars.
    const float panel_h = 30.f + 20.f * float(vm.actors.size());
    if (!c.present) {
        text(c.note, {16.f, 12.f + panel_h}, 1.5f, Color::rgba8(170, 176, 188), 32);
        return;
    }
    auto center = [&](Vec2i anchor, int n) {
        const float o = float(std::max(n, 1) - 1) * 0.5f;
        return cam.world_to_screen(tile_center_px(float(anchor.x) + o, float(anchor.y) + o));
    };
    // Screen px, not a world sprite: a polyline in the iso sort would slip behind walls.
    const Vec2f a = center(c.origin, c.origin_n);
    const Vec2f b = center(c.target_tile, c.target_n);
    const Color col = cover_color(c.level);
    const float thick = cover_thickness(c.level);
    const bool dashed = c.level == CoverLevel::None;
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float len = std::hypot(dx, dy);
    auto stroke = [&](Vec2f p, Vec2f q, float w, bool dash) {
        const float sx = q.x - p.x, sy = q.y - p.y;
        const float sl = std::hypot(sx, sy);
        if (sl < 1.f) {
            rect({p.x - w * 0.5f, p.y - w * 0.5f}, {w, w}, col, 30);
            return;
        }
        const int n = std::max(1, int(std::ceil(sl / 6.f)));
        for (int i = 0; i <= n; ++i) {
            if (dash && (i % 2) == 1) continue;
            const float t = float(i) / float(n);
            rect({p.x + sx * t - w * 0.5f, p.y + sy * t - w * 0.5f}, {w, w}, col, 30);
        }
    };
    stroke(a, b, thick, dashed);
    const float px = len >= 1.f ? -dy / len : 0.f;
    const float py = len >= 1.f ? dx / len : -1.f;
    const float ux = len >= 1.f ? dx / len : 1.f;
    const float uy = len >= 1.f ? dy / len : 0.f;
    const Vec2f mid{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
    auto tick = [&](Vec2f at, float half) {
        stroke({at.x - px * half, at.y - py * half}, {at.x + px * half, at.y + py * half}, 3.f, false);
    };
    if (c.level == CoverLevel::Half) tick(mid, 8.f);
    if (c.level == CoverLevel::ThreeQuarters) {
        tick({mid.x - ux * 6.f, mid.y - uy * 6.f}, 9.f);
        tick({mid.x + ux * 6.f, mid.y + uy * 6.f}, 9.f);
    }
    if (c.level == CoverLevel::Total) {
        // A second bar plus a cross, so total cover is not only a redder line.
        stroke({a.x + px * 4.f, a.y + py * 4.f}, {b.x + px * 4.f, b.y + py * 4.f}, thick, false);
        tick(mid, 10.f);
        stroke({mid.x - ux * 10.f, mid.y - uy * 10.f}, {mid.x + ux * 10.f, mid.y + uy * 10.f}, 3.f, false);
    }
    const float cap = 8.f;
    const Color cap_a = c.aim ? Color::rgba8(255, 255, 255, 235) : Color::rgba8(255, 220, 60, 235);
    rect({a.x - cap * 0.5f, a.y - cap * 0.5f}, {cap, cap}, cap_a, 31);
    rect({b.x - cap * 0.5f, b.y - cap * 0.5f}, {cap, cap}, col, 31);
    const char* plate = cover_plate(c.level);
    const float scale = 2.f;
    const float tw = float(std::char_traits<char>::length(plate)) * kCellW * scale;
    const float th = 7.f * scale;
    const Vec2f plate_at{mid.x - tw * 0.5f, mid.y - 18.f - th};
    rect({plate_at.x - 4.f, plate_at.y - 3.f}, {tw + 8.f, th + 6.f}, Color::rgba8(10, 12, 18, 220), 31);
    text(plate, plate_at, scale, col, 32);

    std::string cap_line = c.aim ? "AIM " : "";
    cap_line += name_of(c.attacker);
    cap_line += " > ";
    cap_line += name_of(c.target);
    cap_line += "  ";
    cap_line += plate;
    cap_line += cover_bonus_label(c.level);
    if (!c.note.empty()) { cap_line += "  "; cap_line += c.note; }
    cap_line += "   F4 CLOSE  TAB TARGET  N ATTACKER  M AIM";
    text(cap_line, {16.f, 12.f + panel_h}, 1.5f, col, 32);
}

void SliceView::submit(ICommandList& cl) {
    world_.submit(cl);
    ui_.submit(cl);
}

} // namespace slice

namespace slice {
constexpr float kDimOnlyGlow = 0.5f;
std::vector<eng::iso2d::GlowSource> glows_from(const LightView& L, const eng::iso2d::GlowPalette& palette) {
    std::vector<eng::iso2d::GlowSource> out;
    glows_from(L, palette, out);
    return out;
}

void glows_from(const LightView& L, const eng::iso2d::GlowPalette& palette, std::vector<eng::iso2d::GlowSource>& out) {
    out.clear();
    if (!L.present) return;
    for (const LightSourceView& ls : L.sources) {
        if (!ls.lit) continue;
        if (ls.bright_ft == 0 && ls.dim_ft == 0) continue;   // lit but emitting nothing (a state with no light)
        eng::iso2d::GlowSource g;
        g.key = ls.sort_key();
        if (ls.carrier == 1) {
            g.anchor = eng::iso2d::GlowAnchorKind::Entity;
            g.anchor_id = ls.carrier_id;
        }
        g.tile = {float(ls.tile.x), float(ls.tile.y)};
        g.radius_tiles = eng::iso2d::glow_radius_tiles(ls.bright_ft, ls.dim_ft);
        const eng::iso2d::GlowStyle st = palette.style_for(ls.preset, ls.magical);
        g.color = st.color;
        g.intensity = st.intensity;
        if (ls.bright_ft == 0) g.intensity *= kDimOnlyGlow;   // dim-only (hooded lantern 0/5): small, faint glow
        out.push_back(g);
    }
}
} // namespace slice
