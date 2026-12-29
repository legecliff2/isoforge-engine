#pragma once
#include <map>
#include "iso2d/breath_look.hpp"
#include "iso2d/light_glow.hpp"
// Plain-data snapshot of what the vertical slice shows. The renderer (SliceView) only ever
// sees this: no sim/world/rules types, no game state lives on the render side.
#include <array>
#include <cstdlib>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/math.hpp"

namespace slice {

enum class TileKind : uint8_t { Floor, Wall, Rubble, Raised, Door, Water, Unknown };

struct TileView {
    eng::Vec2i tile;
    uint8_t    layer = 0;      // chunk layer: 0 ground, 1 detail, 2 walls, 3 roof
    uint8_t    elevation = 0;
    TileKind   kind = TileKind::Unknown;
};

// ---- Equipment visuals: a plain-data copy of what the sim's loadout shows on a creature (sim::Combat::loadout). ----
// Where an item is drawn on its holder's sprite. MainHand / OffHand: the item is held in that hand (a two-handed item is
// listed once, MainHand). Back: a carried weapon or shield slung on the back, or carried rear gear (backpack, quiver,
// crossbow bolt case). Hip: a belt pouch or a component pouch. Neck: a holy-symbol amulet. Worn armor is not drawn.
// equipment_visuals picks Back, Hip, and Neck from the content id; item@2 has no wear-slot field.
enum class AttachSlot : uint8_t { Back, MainHand, OffHand, Hip, Neck };
enum class EquipKind : uint8_t { Weapon, Shield, Light, Other };
struct EquipVisual {
    uint32_t    item = 0;            // item instance id (stable; tie-break inside a slot)
    AttachSlot  slot = AttachSlot::MainHand;
    EquipKind   kind = EquipKind::Other;
    uint8_t     hands = 1;           // 2: two-handed (held in both hands, drawn at the main hand)
    bool        versatile = false;   // weapon property or versatile_damage; presentation copy, not a sim field
    bool        lit = false;         // kHeldLit (lights / a torch)
    uint8_t     light_state = 0;     // rules5e::light_state_index
    uint16_t    bright_ft = 0, dim_ft = 0;   // rules5e::light_radii now (0 / 0 while unlit): the same numbers the glow uses
    std::string content_id;          // "srd51.item.longsword": picks placeholder art (render side)
};
// Presentation facing of a sprite (iso screen directions). East facings hold the main hand on the camera side.
// Art authors 8 facings. M0 keeps these 4. SouthWest and NorthWest are the west mirror.
enum class Facing : uint8_t { SouthEast, SouthWest, NorthEast, NorthWest };

// One recovered jump, already landed in the sim. `path` is take-off, then each crossed
// tile, then the landing. A high jump is that one tile. `arc_ft` is the visual peak
// (a long jump uses the fixed altitude-scale arc; a high jump uses the logged feet).
// `active` is set only while this hop is still the actor's latest logged request.
// The renderer reads it and never writes the sim.
struct JumpHopView {
    bool active = false;
    bool high = false;
    int arc_ft = 0;
    uint32_t stamp = 0;
    std::vector<eng::Vec2i> path;
};

// SRD size category copied onto the view. The numeric order matches rules5e::Size and
// sim::CreatureSize (Tiny 0 through Gargantuan 5). Presentation only; never written back into sim.
enum class BodySize : uint8_t { Tiny, Small, Medium, Large, Huge, Gargantuan };

// Tile step -> the 4 iso facings. +x is screen down-right (SouthEast), +y is screen down-left
// (SouthWest). Equal |dx| and |dy| follow x. A zero step returns nullopt (the caller keeps the last facing).
// Presentation only: nothing here is written into sim.
inline std::optional<Facing> facing_from_delta(int dx, int dy) {
    if (dx == 0 && dy == 0) return std::nullopt;
    if (std::abs(dx) >= std::abs(dy)) return dx > 0 ? Facing::SouthEast : Facing::NorthWest;
    return dy > 0 ? Facing::SouthWest : Facing::NorthEast;
}

struct ActorView {
    uint32_t    id = 0;        // stable id (sort key tie-break)
    std::string name;          // "FIGHTER", "GOBLIN"
    eng::Vec2i  tile;          // footprint anchor: min-x / min-y tile (the only tile when footprint == 1)
    int         footprint = 1; // side in tiles (1 Medium or smaller, 2 Large, 3 Huge, 4 Gargantuan+)
    int         hp = 0, hp_max = 0;
    uint8_t     team = 0;
    bool        is_pc = false;
    bool        current = false;
    bool        down = false;  // 0 HP / unconscious
    bool        dead = false;
    bool        outlined = false;   // Faerie Fire / ModStat::Outlined (presentation ring)
    bool        invisible = false;  // Condition::Invisible (ghost when still drawn)
    Facing      facing = Facing::SouthEast;
    // Core M0 visual{kind,kit,standin_bin,art_root,size_short}. Copied from the archetype.
    // kit is visual.kit, else presentation.sprite, else "paperdoll" or "standin.<standin_bin>".
    // Not written into sim.
    // size_short is stored. Plates and scale stay off while kSizeShortRuntime is false.
    // clip is the clip-clock request (Render). There is no hard_land field: that name
    // is only a registry alias.
    std::string visual_kind;   // "paperdoll", "standin", or "unbinned"
    std::string kit;
    std::string standin_bin;   // tiny | small | medium | large | huge | gargantuan; empty for paperdoll and unbinned
    std::string art_root;      // pack-relative; empty when the stat block names none
    // Archetype id ("srd51.monster.wolf"). Copied from the archetype the session already
    // reads for the display name. Empty when that archetype is missing. Stand-in art
    // looks up srd/{slug}/{bin} from this id, then the shared bin kit. Not a sim field.
    std::string content_id;
    // Active Shapechanger Shape::id ("hybrid"). Empty in the true form, and for Wild
    // Shape, Polymorph, and Change Shape MERGE. Stand-in art tries
    // srd/{creature}-{form}-form/{bin} from this id, then the base creature kit.
    // Copied from live combatant state each frame. Not a sim field.
    std::string form_id;
    bool        size_short = false;   // authored; plates and scale are not applied in M0
    // Live SRD size. A fight copies Combatant::size (a form change included). A static
    // spawn copies the archetype size. Small maps to the short paperdoll body when the
    // short-body hook is on. Medium and every other category keep the medium table.
    BodySize    body_size = BodySize::Medium;
    std::string clip;
    std::vector<EquipVisual> equipment;   // held + slung items, slot order then instance order (empty: nothing drawn)
    // Visible figure (CONTENT_CONVENTIONS §52). Body art stays the true form: kit / visual_kind /
    // standin_bin / name are not replaced. covered_equipment lists instance ids the illusion covered
    // at activation; equip_layers does not draw those true items. illusion_discerned is this camera
    // viewer's persistent record and does not change the figure.
    bool illusory_figure = false;
    uint8_t figure_shape = 0;             // rules5e::FigureShape, 1 = humanoid shape
    uint8_t figure_size = 0;              // rules5e::Size copied at activation
    uint32_t covered_armor_def = 0;       // worn armor def at activation; armor has no instance and is not a quad
    std::vector<uint32_t> covered_equipment;
    bool illusion_discerned = false;
    // Sight cues for the fog-team camera combatant (presentation only; never written back into sim).
    // Defaults match an empty EncounterHooks::sight_facts: everyone sees everyone, so no cue is drawn.
    // seen_by_viewer false = unseen target (attacking-visible: !can_see, or hidden from the viewer).
    // sees_viewer false = this actor cannot see the camera combatant.
    // unseen_attacker = a hostile conscious creature that perceives the viewer while the viewer cannot see them.
    bool seen_by_viewer = true;
    bool sees_viewer = true;
    bool unseen_attacker = false;
    // Feet above this creature's floor (Combatant::alt_ft). 0 is the ground. Negative is below
    // the floor (swim or burrow) and draws no lift. The renderer reads it and never writes it back.
    int alt_ft = 0;
    // Latest jump hop, when it is still this actor's last logged request. Empty path: snap.
    JumpHopView hop;
};

// Debug cover readout. Numeric values match rules5e::Cover so the session can copy
// Combat::cover_between without translating. SliceView never includes rules or sim.
enum class CoverLevel : uint8_t { None = 0, Half = 1, ThreeQuarters = 2, Total = 3 };

// One attacker→target probe (or an aim-tile→target probe). present=false: overlay off, nothing drawn.
// The line is screen-space, so it does not enter the iso depth sort.
struct CoverDebugView {
    bool present = false;
    bool aim = false;                  // origin is a 1-tile aim point, not the attacker's footprint
    uint32_t attacker = 0;
    uint32_t target = 0;
    eng::Vec2i origin{};               // footprint anchor, or the aim tile
    int origin_n = 1;                  // footprint side (1 = Medium). Aim uses 1.
    eng::Vec2i target_tile{};
    int target_n = 1;
    CoverLevel level = CoverLevel::None;
    std::string note;                  // "NO AIM" / "NO PAIR" when the overlay is up but the query is not
};

// Player area-spell aim (presentation). Not a persistent zone and not the cover overlay.
// present=false and note empty: nothing is drawn. `tiles` is the shape's tile set from
// Combat::area_preview. `tiles_pending` is a view flag (the API has none); fill clears it.
// The draw path paints whatever list it is given. `hits` is one creature each (a multi-tile
// body is one entry).
// pulse_ms is the frame clock in milliseconds, never a sim step or round.
enum class AreaPreviewShape : uint8_t { None, Cone, Cube, Cylinder, Line, Sphere };
enum class AreaHitSide : uint8_t { Ally, Enemy };

struct AreaHitView {
    uint32_t id = 0;
    AreaHitSide side = AreaHitSide::Enemy;
};

struct AreaPreviewView {
    bool present = false;
    bool tiles_pending = false;        // view-only; fill_area_tiles clears it after area_preview
    AreaPreviewShape shape = AreaPreviewShape::None;
    uint32_t caster = 0;
    uint32_t spell_id = 0;
    std::string spell_label;           // short content name, underscores as spaces ("burning hands")
    eng::Vec2i aim{};
    std::vector<eng::Vec2i> tiles;
    std::vector<AreaHitView> hits;
    uint32_t pulse_ms = 0;
    std::string note;                  // aim rejected, or "NO AREA SPELL" / "NOT YOUR TURN"
};

// ---- Light (LIGHTING.md §10): a plain-data copy of the sim's published sim::LightFrame. ----
// Samples are packed bytes (iso2d::pack_light layout: bits 0-1 level Dark|Dim|Bright,
// bits 2-5 sim LightFlags). Render never computes gameplay light; it only shades these.
struct LightChunkView {
    int32_t cx = 0, cy = 0;
    int16_t level = 0;
    std::array<uint8_t, 32 * 32>  samples{};
    // Fog for the shown team (sim::TileMask layout: bit = y * 32 + x, word = bit / 64, LSB-first).
    // has_fog=false -> all visible (fog off, or the frame has no visibility). With fog on, a chunk
    // the team has no entry for carries all-zero masks (entirely unseen).
    bool has_fog = false;
    std::array<uint64_t, 16> seen_now{}, explored{};
    bool seen(int lx, int ly) const { return !has_fog || (seen_now[size_t((ly * 32 + lx) / 64)] >> ((ly * 32 + lx) % 64)) & 1u; }
    bool known(int lx, int ly) const { return !has_fog || (explored[size_t((ly * 32 + lx) / 64)] >> ((ly * 32 + lx) % 64)) & 1u; }
};
struct LightChunkRef { int32_t cx = 0, cy = 0; int16_t level = 0; };
struct LightDirtyView { LightChunkRef chunk; eng::RectI rect; };   // chunk-local tiles
struct LightSourceView {
    // sim::LightId, flattened: stable and unique across kinds (static: chunk + index; attached: sim id).
    bool        attached = false;  // false = static (chunk) source
    int32_t     cx = 0, cy = 0;    // static only
    int16_t     level = 0;         // static only
    uint32_t    index = 0;
    uint32_t sort_key() const { return (attached ? 0x80000000u : 0u) ^ index ^ uint32_t(cx * 73856093) ^ uint32_t(cy * 19349663); }
    eng::Vec2i  tile;              // world tile
    uint8_t     carrier = 0;       // 0 tile, 1 creature, 2 item
    uint32_t    carrier_id = 0;    // so the glow can follow the token's drawn position
    uint16_t    bright_ft = 0, dim_ft = 0;
    bool        lit = true, magical = false, sunlight = false;
    std::string preset;            // content key -> render-side visual (colour, flicker)
};
struct LightView {
    bool present = false;          // false: no LightFrame (old content / sim without light): unlit view
    uint64_t frame = 0;            // sim step the frame belongs to
    std::vector<LightChunkView>  chunks;    // resident visible chunks
    std::vector<LightChunkRef>   added, removed;   // tracked-set change vs the previous frame (sim added/removed_chunks)
    std::vector<LightChunkRef>   blocked;   // tracked but unsampled (halo pending/failed): render holds last light + fog
    std::vector<LightDirtyView>  dirty;     // sim dirty_rects (bounding rect of changed samples per chunk)
    std::vector<LightChunkRef>   vis_dirty; // sim dirty_vis_chunks: masks changed for some team
    std::vector<LightSourceView> sources;
    bool        fog = false;       // fog of war shown (option on and the frame carries visibility)
    uint8_t     fog_team = 0;      // team whose masks are shown (game option)
    // Content `visual` blocks (item@1 / light presets), converted to render floats at load, keyed by
    // light preset (an item's `light.preset`, == a source's preset). Presentation only: not part of the LightFrame or any hash.
    std::map<std::string, eng::iso2d::GlowStyle, std::less<>> visuals;
    const LightChunkView* chunk_of_tile(eng::Vec2i t) const {
        const int32_t cx = t.x >= 0 ? t.x / 32 : -((-t.x + 31) / 32), cy = t.y >= 0 ? t.y / 32 : -((-t.y + 31) / 32);
        for (const auto& c : chunks) if (c.cx == cx && c.cy == cy) return &c;
        return nullptr;
    }
};

// One committed area breath. Tiles are Combat::area_preview at the aim; empty means draw nothing.
// look_key is the spell content id. The overlay resolves colours through iso2d::resolve_breath_look.
// start_ms and ViewModel::frame_ms are the frame clock, never a sim step.
enum class BreathShape : uint8_t { Cone, Line };

struct BreathBurstView {
    std::string look_key;
    BreathShape shape = BreathShape::Cone;
    std::optional<eng::iso2d::BreathDamage> damage;
    eng::Vec2i origin{};
    int footprint = 1;
    eng::Vec2i aim{};
    std::vector<eng::Vec2i> tiles;
    uint32_t start_ms = 0;
};

// One live spell zone, as the renderer should draw it. `content_id` selects the iso2d look
// ("srd51.spell.fog_cloud"); `spell_id` is the rules id that rode with it (spell_id_of). Tiles are
// the world tiles Combat::zone_tiles reported. Unknown content ids draw nothing.
// Gust of Wind (§87) also copies the stored blast ray, the caster footprint, and the spell's
// length and width. Those fields stay 0 on every other zone. Presentation only; never written
// back into sim.
struct ZoneOverlayView {
    uint32_t zone_id = 0;
    uint32_t spell_id = 0;
    std::string content_id;
    std::vector<eng::Vec2i> tiles;
    int8_t dir_x = 0, dir_y = 0;
    uint32_t owner = 0;
    eng::Vec2i owner_tile{};
    int owner_footprint = 1;
    uint16_t length_ft = 0, width_ft = 0;
};

struct ViewModel {
    std::vector<TileView>    tiles;   // static: from the chunk
    std::vector<ActorView>   actors;
    bool        sim_live = false;     // false = static chunk view (no encounter)
    int         round = 0;
    std::string turn;                 // current actor name
    bool        ended = false;
    std::string pending;              // reaction prompt while a request is paused (not a fact)
    std::string status;               // e.g. "SPACE: STEP  A: AUTO"
    std::vector<std::string> log;     // newest last
    LightView   light;
    // Persistent spell zones (presentation). anim_phase is the light-frame step; animated looks read it.
    uint32_t    anim_phase = 0;
    std::vector<ZoneOverlayView> zones;
    // Debug overlay panel (debug equip view, F3): pre-formatted lines, drawn top-right; empty = no panel.
    std::vector<std::string> debug_panel;
    // Debug cover overlay (F4). Empty (present=false) draws nothing.
    CoverDebugView cover;
    // Player area-spell preview (F5). Empty (present=false, note empty) draws nothing.
    AreaPreviewView area;
    // Frame clock in milliseconds. Breath bursts age against it. The altitude tween reads it.
    // Not a sim step. The area preview keeps its own pulse_ms and does not read this.
    uint32_t frame_ms = 0;
    std::vector<BreathBurstView> breaths;
};

} // namespace slice
