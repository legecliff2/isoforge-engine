#pragma once
#include <cstdint>
#include <vector>
#include "base/math.hpp"
#include "base/present_math.hpp"
#include "iso2d/iso.hpp"
#include "render/device.hpp"
#include "render/sprite.hpp"

namespace eng::iso2d {

struct Sprite {
    render::TextureId texture;
    float w = 0.f, h = 0.f;              // size in px
    float anchor_x = 0.f, anchor_y = 0.f; // px from the sprite's top-left placed on the iso point
    float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
    Color tint{1.f, 1.f, 1.f, 1.f};
};

// Quad corner order used by SpriteBatch: 0 top-left, 1 top-right, 2 bottom-right, 3 bottom-left.
// The left edge samples u0 and the right edge samples u1. An H-flip is u0/u1 swapped (u0 > u1).
// The sprite shader copies uv through; it does not mirror on its own.
inline void sprite_corner_uv(float u0, float v0, float u1, float v1, float u[4], float v[4]) noexcept {
    u[0] = u0; v[0] = v0;
    u[1] = u1; v[1] = v0;
    u[2] = u1; v[2] = v1;
    u[3] = u0; v[3] = v1;
}

struct Camera {
    Vec2f position;          // world px at the top-left of the viewport
    uint32_t viewport_w = 1280, viewport_h = 720;
    float zoom = 1.f;        // screen px per world px

    Vec2f world_to_screen(Vec2f w) const { return {(w.x - position.x) * zoom, (w.y - position.y) * zoom}; }
    Vec2f screen_to_world(Vec2f s) const { return {s.x / zoom + position.x, s.y / zoom + position.y}; }
};

// One submitted sprite after prepare(), in submission order (not sorted order).
struct PlacedSprite {
    SortKey key;
    Vec2f top_left{};
    float w = 0.f, h = 0.f;
    Color tint{};
    render::TextureId texture{};
};

// Collects sprites, depth-sorts them, and emits one draw per run of equal texture.
// Never drops a sprite: `max_sprites` is the size of one vertex page. When a frame holds more, prepare()
// allocates extra pages and submit() flushes the globally sorted sequence page by page (a texture run that
// crosses a page boundary becomes two draws), so the draw order is exactly the unsplit order.
// Usage per frame: begin() → draw()* → prepare(camera) [before begin_pass] → submit(cl) [inside pass].
class SpriteBatch {
public:
    explicit SpriteBatch(render::IRenderDevice&, uint32_t max_sprites = 16384);
    ~SpriteBatch();
    SpriteBatch(const SpriteBatch&) = delete;
    SpriteBatch& operator=(const SpriteBatch&) = delete;

    void begin();
    // Projects `iso_pos` and sorts by it. `height_tiles` is subtracted inside make_sort_key.
    void draw(const Sprite&, Vec2f iso_pos, int32_t layer, uint32_t sort_key, int32_t z = 0, float height_tiles = 0.f);
    // Projects `draw_iso`. Depth is sort_iso.x + sort_iso.y - height_tiles, so the sprite can
    // sit on one point and sort as another. The same point for both, with height_tiles 0, is
    // identical to the one-position draw, including a 1x1 token. height_tiles does not move
    // `draw_iso`; the pixel lift is the sprite anchor (altitude.hpp).
    void draw(const Sprite&, Vec2f draw_iso, Vec2f sort_iso, int32_t layer, uint32_t sort_key, int32_t z = 0,
              float height_tiles = 0.f);
    // Places the sprite's anchor at a pixel position (no iso projection), e.g. for UI drawn
    // with an identity camera. Sort key = (layer, px.y, z, sort_key).
    void draw_px(const Sprite&, Vec2f px, int32_t layer, uint32_t sort_key, int32_t z = 0);
    void prepare(const Camera&);           // sorts + uploads; must be outside a render pass
    void submit(render::ICommandList&);    // records draws inside the current pass

    const IsoProjection& projection() const { return proj_; }
    void set_projection(IsoProjection p) { proj_ = p; }

    uint32_t sprite_count() const { return uint32_t(items_.size()); }
    uint32_t batch_count() const { return uint32_t(runs_.size()); }   // texture runs (page splits not counted)
    uint32_t page_count() const { return pages_used_; }                // vertex pages this frame (>1 = split)
    uint64_t split_frames() const { return split_frames_; }            // prepare() calls that needed >1 page
    // Draw order after prepare(): indices into submission order (for tests/debug).
    const std::vector<uint32_t>& order() const { return order_; }
    // Submission order after prepare(). Tests read the lift from top_left.
    std::vector<PlacedSprite> placed() const;

private:
    struct Item { Sprite sprite; Vec2f iso; SortKey key; bool px = false; };
    struct Run  { render::TextureId texture; uint32_t first_quad, quads; };

    render::IRenderDevice& dev_;
    IsoProjection proj_;
    uint32_t max_sprites_;
    render::BufferId vbo_, ibo_;
    std::vector<render::BufferId> extra_vbos_;   // pages 1.. (created on first overflow, kept for later frames)
    uint32_t pages_used_ = 0;
    uint64_t split_frames_ = 0;
    render::PipelineId pipeline_;
    // Sort record: SortKey packed into order-preserving integers plus the submission index, sorted stably, so the
    // order is exactly what stable_sort on SortKey gave, with two integer compares and no indirection per step.
    struct Packed { uint64_t hi, lo; uint32_t index; };
    std::vector<Item> items_;
    std::vector<Packed> packed_;
    std::vector<uint32_t> order_;
    std::vector<render::SpriteVertex> verts_;
    std::vector<Run> runs_;
    render::SpriteUniforms uniforms_{};
};

} // namespace eng::iso2d
