#pragma once
// View-only renderer for the vertical slice: ViewModel -> iso2d sprites (+ screen-space
// overlay). Holds only GPU resources and presentation constants, never game state.
#include <memory>
#include <string_view>
#include <vector>

#include "iso2d/light_glow.hpp"
#include "iso2d/light_map.hpp"
#include "light_glows.hpp"
#include "iso2d/sprite_batch.hpp"
#include "render/device.hpp"
#include "view_model.hpp"

namespace slice {

class SliceView {
public:
    // Loads the shipped equipment kit (SLICE_EQUIP_ART_ROOT).
    explicit SliceView(eng::render::IRenderDevice&);
    // Loads `equip_kit_root` instead. Tests pass the empty kit or the H4 fixture.
    explicit SliceView(eng::render::IRenderDevice&, std::string_view equip_kit_root);
    // Same, with a stand-in root and clip registry. Tests pass a fixture kit.
    // The two-argument constructor keeps the shipped stand-in root and clip file.
    explicit SliceView(eng::render::IRenderDevice&, std::string_view equip_kit_root,
                       std::string_view standin_root, std::string_view clip_file);
    ~SliceView();

    // World px of the centre of tile (x, y) at elevation 0.
    eng::Vec2f tile_center_px(float x, float y) const;
    // Tile under a viewport pixel. Inverse of tile_center_px for that tile's centre.
    eng::Vec2i tile_at_screen(eng::Vec2f screen_px, const eng::iso2d::Camera& cam) const;
    // World px centre of the combatants' screen-space bounding box (tile diamonds + sprite
    // height), or of the whole map when there are no actors. Presentation only.
    eng::Vec2f actors_focus_px(const ViewModel&) const;

    // Presentation clock for stand-in clips (seconds). Tests leave this at 0 (frame 0).
    void set_present_time(double seconds) { present_s_ = seconds; }

    // Builds and uploads this frame's sprites. Call outside a render pass.
    void prepare(const ViewModel&, const eng::iso2d::Camera& world_cam, uint32_t screen_w, uint32_t screen_h);
    // Records draws inside the current pass (world first, then overlay).
    void submit(eng::render::ICommandList&);

    uint32_t world_sprites() const { return world_.sprite_count(); }
    uint32_t ui_sprites() const { return ui_.sprite_count(); }
    // Submission order after prepare(). Tests read the altitude lift and the ground shadow.
    std::vector<eng::iso2d::PlacedSprite> world_placed() const { return world_.placed(); }
    std::vector<eng::iso2d::PlacedSprite> ui_placed() const { return ui_.placed(); }
    const eng::iso2d::LightMaps& light_maps() const { return lights_; }
    const eng::iso2d::FogMaps& fog_maps() const { return fogs_; }
    // Tint + fog state of a world tile from the retained light / fog maps (held for blocked chunks).
    eng::Color tile_tint(const LightView&, eng::Vec2i tile, eng::iso2d::Fog* fog_out = nullptr) const;
    uint32_t batches() const { return world_.batch_count() + ui_.batch_count(); }

private:
    void text(std::string_view s, eng::Vec2f px, float scale, eng::Color c, int32_t layer = 20);
    void rect(eng::Vec2f px, eng::Vec2f size, eng::Color c, int32_t layer = 10);
    // Screen-space cover debug line + badge. No-op unless ViewModel::cover.present (or a note).
    void draw_cover(const ViewModel&, const eng::iso2d::Camera&);

    void sync_lights(const LightView&);
    // Feet shown this frame. The first time an actor is seen, the altitude snaps. A later
    // change tweens on ViewModel::frame_ms. An actor that leaves the view drops its tween,
    // so the next time that actor is seen the altitude snaps. Presentation only.
    int advance_altitude(const ActorView& actor, uint32_t frame_ms);
    // Anchor tile and arc feet for this frame. An inactive hop returns the actor's tile
    // and 0, so an ordinary move snaps. A new stamp starts at frame_ms (elapsed 0 is
    // the take-off). Presentation only.
    struct HopFrame {
        float x = 0.f;
        float y = 0.f;
        int lift_ft = 0;
    };
    HopFrame advance_hop(const ActorView& actor, uint32_t frame_ms);

    struct AltTween {
        uint32_t id = 0;
        int from_ft = 0;
        int to_ft = 0;
        uint32_t start_ms = 0;
    };
    std::vector<AltTween> alt_tween_;
    struct HopTween {
        uint32_t id = 0;
        uint32_t stamp = 0;
        uint32_t start_ms = 0;
    };
    std::vector<HopTween> hop_tween_;

    eng::iso2d::SpriteBatch world_, ui_;
    eng::iso2d::LightMaps lights_;
    eng::iso2d::GlowPalette palette_;   // light preset -> glow colour / intensity (presentation only)
    eng::iso2d::FogMaps fogs_;
    uint64_t light_frame_ = 0;
    int fog_key_ = -1;   // (fog on, team) last uploaded; a change refreshes every fog map
    struct Textures;
    std::unique_ptr<Textures> tex_;
    struct StandinCache;
    std::unique_ptr<StandinCache> standins_;
    struct EquipArt;
    std::unique_ptr<EquipArt> equip_art_;
    double present_s_ = 0;
    struct TintLookup;
    struct TintEntry { int32_t cx, cy; const uint8_t* light; const uint8_t* fog; };
    // Per-frame scratch, reused so a steady frame does no heap allocation on the glow path.
    std::vector<eng::iso2d::GlowSource> glows_;
    std::vector<eng::iso2d::GlowAnchor> anchors_;
    std::vector<TintEntry> tint_entries_;
    uint32_t ui_seq_ = 0;
};

} // namespace slice
