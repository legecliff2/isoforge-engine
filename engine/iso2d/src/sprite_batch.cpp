#include "iso2d/sprite_batch.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <span>
#include <cstdio>   // debug-build split log

namespace eng::iso2d {

using namespace eng::render;

namespace {
template <class T> std::span<const std::byte> bytes(const std::vector<T>& v) {
    return std::as_bytes(std::span<const T>(v));
}
// == lround(clamp(f) * 255.f) for every float (the product is formed in float exactly as before; adding 0.5 in double
// is exact for values < 2^24, so truncation rounds half away from zero like lround), without the libm call.
uint8_t to8(float f) { return uint8_t(int(double(std::clamp(f, 0.f, 1.f) * 255.f) + 0.5)); }
// Order-preserving maps to unsigned: int32 by flipping the sign bit, float by the usual sign-magnitude flip.
// -0.f is folded into +0.f so keys that compare equal as floats stay equal (and fall to the index tie-break).
uint32_t ord_i32(int32_t v) { return uint32_t(v) ^ 0x80000000u; }
uint32_t ord_f32(float f) {
    if (f == 0.f) f = 0.f;
    uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return (u & 0x80000000u) ? ~u : (u | 0x80000000u);
}
} // namespace

SpriteBatch::SpriteBatch(IRenderDevice& dev, uint32_t max_sprites) : dev_(dev), max_sprites_(max_sprites) {
    vbo_ = dev_.create_buffer({uint32_t(max_sprites * 4 * sizeof(SpriteVertex)), BufferDesc::Vertex, true});
    ibo_ = dev_.create_buffer({uint32_t(max_sprites * 6 * sizeof(uint32_t)), BufferDesc::Index, false});
    pipeline_ = dev_.create_pipeline({kSpriteShader, Blend::Alpha, false});
    std::vector<uint32_t> idx(size_t(max_sprites) * 6);
    for (uint32_t q = 0; q < max_sprites; ++q) {
        const uint32_t b = q * 4;
        const uint32_t quad[6] = {b, b + 1, b + 2, b + 2, b + 3, b};
        std::copy(std::begin(quad), std::end(quad), idx.begin() + q * 6);
    }
    dev_.update_buffer(ibo_, 0, bytes(idx));
}

SpriteBatch::~SpriteBatch() {
    dev_.destroy(vbo_);
    for (BufferId b : extra_vbos_) dev_.destroy(b);
    dev_.destroy(ibo_);
    dev_.destroy(pipeline_);
}

void SpriteBatch::begin() {
    items_.clear();
    order_.clear();
    runs_.clear();
}

void SpriteBatch::draw(const Sprite& s, Vec2f iso_pos, int32_t layer, uint32_t sort_key, int32_t z, float height_tiles) {
    draw(s, iso_pos, iso_pos, layer, sort_key, z, height_tiles);
}

void SpriteBatch::draw(const Sprite& s, Vec2f draw_iso, Vec2f sort_iso, int32_t layer, uint32_t sort_key, int32_t z,
                       float height_tiles) {
    items_.push_back({s, draw_iso, make_sort_key(sort_iso, layer, z, sort_key, height_tiles)});
}

std::vector<PlacedSprite> SpriteBatch::placed() const {
    std::vector<PlacedSprite> out;
    out.reserve(items_.size());
    for (const Item& it : items_) {
        const Vec2f p = it.px ? it.iso : proj_.to_screen(it.iso.x, it.iso.y);
        PlacedSprite s;
        s.key = it.key;
        s.top_left = {p.x - it.sprite.anchor_x, p.y - it.sprite.anchor_y};
        s.w = it.sprite.w;
        s.h = it.sprite.h;
        s.tint = it.sprite.tint;
        s.texture = it.sprite.texture;
        out.push_back(s);
    }
    return out;
}

void SpriteBatch::draw_px(const Sprite& s, Vec2f px, int32_t layer, uint32_t sort_key, int32_t z) {
    items_.push_back({s, px, SortKey{layer, px.y, z, sort_key}, true});
}

void SpriteBatch::prepare(const Camera& cam) {
    // Total order on SortKey, stable on submission order for exact duplicates (index is the last tie-break).
    packed_.resize(items_.size());
    for (uint32_t i = 0; i < items_.size(); ++i) {
        const SortKey& k = items_[i].key;
        packed_[i] = {uint64_t(ord_i32(k.layer)) << 32 | ord_f32(k.depth), uint64_t(ord_i32(k.z)) << 32 | k.entity_id, i};
    }
    // stable_sort (merge sort) on the packed records: submission is mostly in depth order already (tiles row by row),
    // which merge sort handles with predictable branches; equal keys keep submission order as before.
    std::stable_sort(packed_.begin(), packed_.end(),
                     [](const Packed& a, const Packed& b) { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; });
    order_.resize(items_.size());
    for (size_t i = 0; i < packed_.size(); ++i) order_[i] = packed_[i].index;

    verts_.resize(items_.size() * 4);
    runs_.clear();
    SpriteVertex* out = verts_.data();
    for (uint32_t i : order_) {
        const Item& it = items_[i];
        const Sprite& s = it.sprite;
        const Vec2f p = it.px ? it.iso : proj_.to_screen(it.iso.x, it.iso.y);
        const float x0 = p.x - s.anchor_x, y0 = p.y - s.anchor_y, x1 = x0 + s.w, y1 = y0 + s.h;
        const uint8_t r = to8(s.tint.r), g = to8(s.tint.g), b = to8(s.tint.b), a = to8(s.tint.a);
        float u[4], v[4];
        sprite_corner_uv(s.u0, s.v0, s.u1, s.v1, u, v);
        out[0] = {x0, y0, u[0], v[0], r, g, b, a};
        out[1] = {x1, y0, u[1], v[1], r, g, b, a};
        out[2] = {x1, y1, u[2], v[2], r, g, b, a};
        out[3] = {x0, y1, u[3], v[3], r, g, b, a};
        const uint32_t q = uint32_t((out - verts_.data()) / 4);
        out += 4;
        if (runs_.empty() || !(runs_.back().texture == s.texture)) runs_.push_back({s.texture, q, 1});
        else ++runs_.back().quads;
    }
    // Upload page by page (max_sprites_ quads each); extra pages are created on first need and reused.
    const size_t quads = verts_.size() / 4;
    pages_used_ = uint32_t((quads + max_sprites_ - 1) / max_sprites_);
    while (extra_vbos_.size() + 1 < pages_used_) {
        extra_vbos_.push_back(dev_.create_buffer({uint32_t(max_sprites_ * 4 * sizeof(SpriteVertex)), BufferDesc::Vertex, true}));
#ifndef NDEBUG   // once per new page, not per frame
        std::fprintf(stderr, "iso2d::SpriteBatch: %zu sprites > page of %u; batch now splits into %zu pages\n", quads,
                     max_sprites_, extra_vbos_.size() + 1);
#endif
    }
    for (uint32_t p = 0; p < pages_used_; ++p) {
        const size_t q0 = size_t(p) * max_sprites_, n = std::min<size_t>(max_sprites_, quads - q0);
        dev_.update_buffer(p == 0 ? vbo_ : extra_vbos_[p - 1], 0,
                           std::as_bytes(std::span<const SpriteVertex>(verts_.data() + q0 * 4, n * 4)));
    }
    if (pages_used_ > 1) ++split_frames_;

    const float w = float(cam.viewport_w), h = float(cam.viewport_h);
    const float z = cam.zoom > 0.f ? cam.zoom : 1.f;
    uniforms_.scale[0] = 2.f * z / w;
    uniforms_.scale[1] = -2.f * z / h;
    uniforms_.offset[0] = -1.f - 2.f * z * cam.position.x / w;
    uniforms_.offset[1] = 1.f + 2.f * z * cam.position.y / h;
}

void SpriteBatch::submit(ICommandList& cl) {
    if (runs_.empty()) return;
    cl.set_pipeline(pipeline_);
    cl.bind_vertex_buffer(vbo_, 0);
    cl.bind_index_buffer(ibo_, 0);
    cl.push_uniforms(kSpriteUniformSlot, std::as_bytes(std::span(&uniforms_, 1)));
    uint32_t bound = 0;   // page whose vertex buffer is bound
    for (const Run& r : runs_) {
        cl.bind_texture(kSpriteTextureSlot, r.texture);
        // In sorted order; a run crossing a page boundary is drawn as one piece per page.
        for (uint32_t q = r.first_quad, end = r.first_quad + r.quads; q < end;) {
            const uint32_t page = q / max_sprites_, local = q % max_sprites_;
            const uint32_t n = std::min(end - q, max_sprites_ - local);
            if (page != bound) { cl.bind_vertex_buffer(page == 0 ? vbo_ : extra_vbos_[page - 1], 0); bound = page; }
            cl.draw_indexed(n * 6, local * 6, 0);
            q += n;
        }
    }
}

} // namespace eng::iso2d
