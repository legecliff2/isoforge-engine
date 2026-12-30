#include "sim/combat.hpp"
#include "sim/light_driver.hpp"
#include "sim/trace.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>

#include "assets/schema_registry.hpp"
#include "base/canonical_hash.hpp"
#include "rules5e/conditions.hpp"
#include "rules5e/equipment.hpp"

namespace eng::sim {

using rules5e::ActionKind;
using rules5e::ActionRequest;

std::optional<std::string> spawn_team_name(const world::EntitySpawn& sp, const Archetype& a, std::string* error) {
    std::string name = a.schema_type == "character" ? "party" : "monsters";
    if (!sp.overrides_json.empty()) {
        const assets::Json ov = assets::Json::parse(sp.overrides_json, nullptr, false);
        if (ov.is_object()) {
            if (auto t = ov.find("team"); t != ov.end()) {
                bool ok = t->is_string() && !t->get_ref<const std::string&>().empty();
                if (ok) {
                    const auto& v = t->get_ref<const std::string&>();
                    ok = v[0] >= 'a' && v[0] <= 'z';
                    for (char ch : v) ok = ok && ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_');
                    if (ok) name = v;
                }
                if (!ok) {
                    if (error) *error = "spawn overrides.team must match ^[a-z][a-z0-9_]*$";
                    return std::nullopt;
                }
            }
        }
    }
    return name;
}

// Shapechange B2/B3: drop attacks, multiattacks and triggers the true form or a shape does not list.
// An omitted list (limit false) keeps every id. AttackIs predicates are remapped onto the kept attacks.
void subset_form_block(std::vector<rules5e::Attack>& attacks, std::vector<rules5e::AttackSequence>& multiattacks,
                       std::vector<rules5e::Trigger>& triggers, bool limit_actions, const std::vector<std::string>& blocked_actions,
                       bool limit_traits, const std::vector<std::string>& blocked_traits) {
    if (!limit_actions && !limit_traits) return;
    auto listed = [](const std::vector<std::string>& ids, std::string_view id) {
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    };
    auto owner_blocked = [&](uint32_t owner) {
        if (owner == 0) return false;
        if (limit_actions)
            for (const auto& id : blocked_actions)
                if (rules5e::spell_id_of(id) == owner) return true;
        if (limit_traits)
            for (const auto& id : blocked_traits)
                if (rules5e::spell_id_of(id) == owner) return true;
        return false;
    };
    if (limit_actions && !blocked_actions.empty()) {
        std::vector<rules5e::Attack> kept;
        std::vector<int> remap(attacks.size(), -1);
        for (std::size_t i = 0; i < attacks.size(); ++i) {
            if (listed(blocked_actions, attacks[i].id)) continue;
            remap[i] = static_cast<int>(kept.size());
            kept.push_back(attacks[i]);
        }
        std::vector<rules5e::AttackSequence> seqs;
        for (const auto& m : multiattacks) {
            if (listed(blocked_actions, m.id)) continue;
            rules5e::AttackSequence q = m;
            q.attacks.clear();
            bool ok = true;
            for (uint8_t ai : m.attacks) {
                if (ai >= remap.size() || remap[ai] < 0) { ok = false; break; }
                q.attacks.push_back(static_cast<uint8_t>(remap[ai]));
            }
            if (ok) seqs.push_back(std::move(q));
        }
        attacks = std::move(kept);
        multiattacks = std::move(seqs);
        for (auto& t : triggers)
            for (auto& p : t.when)
                if (p.kind == rules5e::PredicateKind::AttackIs && p.a >= 0 && static_cast<std::size_t>(p.a) < remap.size() &&
                    remap[static_cast<std::size_t>(p.a)] >= 0)
                    p.a = static_cast<int16_t>(remap[static_cast<std::size_t>(p.a)]);
    }
    if (limit_actions || limit_traits) {
        std::vector<rules5e::Trigger> kept;
        for (const auto& t : triggers)
            if (!owner_blocked(t.owner_id)) kept.push_back(t);
        triggers = std::move(kept);
    }
}

void apply_true_form(rules5e::Combatant& k, const Archetype& a) {
    for (const auto& [fid, ff] : a.form_features) {
        (void)fid;
        if (ff.kind != static_cast<uint8_t>(rules5e::FormKind::Shapechanger)) continue;
        if (ff.sub_kind == Archetype::FormSubKind::ChangeShapeMerge ||
            ff.sub_kind == Archetype::FormSubKind::ChangeShapeReplace)
            continue;   // MERGE and REPLACE have no true-form subset
        subset_form_block(k.attacks, k.multiattacks, k.triggers, ff.limit_true_actions, ff.true_blocked_actions,
                          ff.limit_true_traits, ff.true_blocked_traits);
    }
}

// Tiles a Grappled entry still holds across. The Grapple action (via_attack 0xFF) is 5 ft. B11 Whelm records
// 0xFE, which is not an attack index, so it is 5 ft as well. An extended rider (restrains, exclusive, max_grapples,
// instead_of_damage, no_damage) records the attack, and that attack's reach is the grappling effect's reach
// (SRD: the grapple ends when the creature leaves that reach).
int grapple_reach_tiles(const rules5e::EncounterState& s, const rules5e::SourcedCondition& sc) {
    if (sc.via_attack == 0xFF || sc.via_attack == rules5e::kWhelmGrapple) return 1;
    const rules5e::Combatant* g = rules5e::find(s, sc.source);
    if (!g || sc.via_attack >= g->attacks.size()) return 1;
    const int ft = int(g->attacks[sc.via_attack].reach_or_range_ft);
    return std::max(1, ft / 5);
}

std::optional<Combat> Combat::create(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content,
                                     uint64_t seed, std::string* error) {
    return create(reg, chunk, content, seed, CombatOptions{}, error);
}

std::optional<Combat> Combat::create(ecs::Registry& reg, std::span<const world::Chunk* const> chunks_in,
                                     const ContentLibrary& content, uint64_t seed, std::string* error) {
    return create(reg, chunks_in, content, seed, CombatOptions{}, error);
}

std::optional<Combat> Combat::create(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content,
                                     uint64_t seed, CombatOptions options, std::string* error) {
    // Single-chunk combat keeps the v0 chunk-local frame (local == world tile), whatever the
    // chunk's coord: goldens and existing callers are unchanged.
    world::Chunk local = chunk;
    local.coord.x = 0;
    local.coord.y = 0;
    const world::Chunk* one[] = {&local};
    auto c = create(reg, std::span<const world::Chunk* const>(one), content, seed, options, error);
    if (c) c->frame_offset_ = world::ChunkCoord{chunk.coord.x, chunk.coord.y, 0};
    return c;
}

std::optional<Combat> Combat::create(ecs::Registry& reg, std::span<const world::Chunk* const> chunks_in,
                                     const ContentLibrary& content, uint64_t seed, CombatOptions options, std::string* error) {
    // Canonical chunk order (coord), so callers' order (streamer, threads) cannot matter.
    std::vector<const world::Chunk*> chunks(chunks_in.begin(), chunks_in.end());
    std::sort(chunks.begin(), chunks.end(), [](const world::Chunk* a, const world::Chunk* b) { return a->coord < b->coord; });
    Grid grid{std::span<const world::Chunk* const>(chunks)};
    if (!grid.ok()) { if (error) *error = grid.error(); return std::nullopt; }
    struct WSpawn { const world::EntitySpawn* sp; Vec2i tile; };
    std::vector<WSpawn> spawns;
    for (const world::Chunk* ch : chunks)
        for (const auto& sp : ch->spawns) spawns.push_back({&sp, Grid::to_world(ch->coord, sp.tile)});
    Combat c(reg, std::move(grid), options);
    for (const world::Chunk* ch : chunks) c.frame_chunks_.push_back(ch->coord);
    c.seed_ = seed;
    c.content_ = &content;   // R-G12: forms resolve against the library (archetype pointers already live as long)
    for (const auto& [aid, arch] : content.all())   // Polymorph's choices: rated beasts, byte order of ids
        if (arch.schema_type == "monster" && arch.cr_x8 >= 0 && arch.base.creature_type == rules5e::CreatureType::Beast)
            c.beasts_.push_back(&arch);
    // Team names -> ids by byte order of the distinct names (spawn-order independent).
    std::vector<std::string> spawn_teams;
    for (const auto& ws : spawns) {
        const auto& sp = *ws.sp;
        const Archetype* a = content.find(sp.archetype);
        if (!a) continue;
        auto t = spawn_team_name(sp, *a, error);
        if (!t) return std::nullopt;
        spawn_teams.push_back(*t);
    }
    c.team_names_ = spawn_teams;
    std::sort(c.team_names_.begin(), c.team_names_.end());
    c.team_names_.erase(std::unique(c.team_names_.begin(), c.team_names_.end()), c.team_names_.end());
    if (c.team_names_.size() > 255) { if (error) *error = "too many teams"; return std::nullopt; }
    std::vector<rules5e::Combatant> cs;
    struct Placed { Vec2i anchor; int n; };
    std::vector<Placed> placed;   // footprints so far, for the overlap check (multi-tile spawns only)
    std::size_t ti = 0;
    for (const auto& ws : spawns) {
        const auto& sp = *ws.sp;
        const Archetype* a = content.find(sp.archetype);
        if (!a) continue;   // non-combatant spawn
        const std::string& team_name = spawn_teams[ti++];
        if (sp.stable_id == 0) { if (error) *error = "spawn stable_id 0 is reserved"; return std::nullopt; }
        if (reg.find(sp.stable_id)) { if (error) *error = "duplicate spawn stable_id"; return std::nullopt; }
        const int fp = a->footprint;
        for (const Placed& o : placed)   // 1x1 vs 1x1 overlap stays unchecked (v0 behaviour)
            if ((fp > 1 || o.n > 1) && rect_distance(ws.tile, fp, o.anchor, o.n) == 0) {
                if (error) *error = "spawn footprint overlaps another spawn";
                return std::nullopt;
            }
        if (fp > 1)
            for (int dy = 0; dy < fp; ++dy)
                for (int dx = 0; dx < fp; ++dx)
                    if (!c.grid_.walkable({ws.tile.x + dx, ws.tile.y + dy})) {
                        if (error) *error = "spawn footprint is not on walkable ground";
                        return std::nullopt;
                    }
        placed.push_back({ws.tile, fp});
        rules5e::Combatant k = a->base;
        apply_true_form(k, *a);   // B2: the true form's action and trait subset; the archetype keeps the full block
        k.id = sp.stable_id;
        k.team = uint8_t(std::lower_bound(c.team_names_.begin(), c.team_names_.end(), team_name) - c.team_names_.begin());
        bool start_ablaze = false;
        if (!sp.overrides_json.empty()) {   // B18: the amulet wearer. Not an item. Replay reads the same spawn override.
            const assets::Json ov = assets::Json::parse(sp.overrides_json, nullptr, false);
            if (ov.is_object()) {
                if (auto az = ov.find("ablaze"); az != ov.end()) {
                    if (!az->is_boolean()) {
                        if (error) *error = "spawn overrides.ablaze must be a boolean";
                        return std::nullopt;
                    }
                    if (az->get<bool>()) {
                        if (!a->creature_light.toggle) {
                            if (error) *error = "spawn overrides.ablaze needs ignited_illumination";
                            return std::nullopt;
                        }
                        start_ablaze = true;
                    }
                }
                if (auto w = ov.find("bound_wearer"); w != ov.end()) {
                    if (k.bound.radius_ft == 0) {
                        if (error) *error = "spawn overrides.bound_wearer needs the bound trait";
                        return std::nullopt;
                    }
                    if (!w->is_number_integer()) {
                        if (error) *error = "spawn overrides.bound_wearer must be a combatant id";
                        return std::nullopt;
                    }
                    const int64_t n = w->get<int64_t>();
                    if (n < 1 || n > 4294967295LL) {
                        if (error) *error = "spawn overrides.bound_wearer must be a combatant id";
                        return std::nullopt;
                    }
                    if (rules5e::CombatantId(n) == k.id) {
                        if (error) *error = "spawn overrides.bound_wearer cannot be the guardian";
                        return std::nullopt;
                    }
                    k.bound.wearer = rules5e::CombatantId(n);
                }
            }
        }
        const ecs::Entity e = reg.create(sp.stable_id);
        reg.emplace(e, Health{k.hp, k.hp_max});
        reg.emplace(e, Team{k.team});
        reg.emplace(e, TilePos{ws.tile.x, ws.tile.y});
        if (fp > 1) reg.emplace(e, Footprint{uint8_t(fp)});
        reg.emplace(e, CombatantLink{k.id});
        Slot made{k.id, e, a};
        made.ablaze = start_ablaze;
        c.slots_.push_back(made);
        if (!a->equipment.empty()) c.equipment_[k.id] = a->equipment;
        cs.push_back(std::move(k));
    }
    for (const auto& one : cs) {
        if (one.bound.wearer == 0) continue;
        bool found = false;
        for (const auto& other : cs) found = found || other.id == one.bound.wearer;
        if (!found) {
            if (error) *error = "spawn overrides.bound_wearer is not a combatant in this fight";
            return std::nullopt;
        }
    }
    std::vector<rules5e::Event> opening;
    if (!content.spells()->all().empty()) c.spells_ = content.spells();
    c.state_ = rules5e::begin_encounter(std::move(cs), seed, &opening);
    // R-G12 summons (7.2r, §3.0): seed rules' summon counter above every spawn id of every chunk (combatant or not). A seeded
    // counter alone never folds (has_summon_state), so this hashes as before.
    {
        uint32_t top = 0;
        for (const auto& ws : spawns) top = std::max<uint32_t>(top, ws.sp->stable_id);
        c.summon_ids_exhausted_ = top == UINT32_MAX;
        c.state_.next_summon_id = c.summon_ids_exhausted_ ? UINT32_MAX : top + 1;
    }
    c.created_count_ = c.slots_.size();
    // Limited-use features live in the rules state (hashed, rebuilt by replay).
    for (const auto& sl : c.slots_)
        for (const auto& f : sl.archetype->active)
            if (f.uses > 0)
                rules5e::register_feature(c.state_, sl.id, f.feature_id, f.uses,
                                          f.recharge == Recharge::ShortRest  ? rules5e::FeatureRecharge::ShortRest
                                          : f.recharge == Recharge::LongRest ? rules5e::FeatureRecharge::LongRest
                                                                             : rules5e::FeatureRecharge::None);
    // resources[] pools (row 13): registered first so features and save actions can spend from them (pools fold under 0xA3).
    for (const auto& sl : c.slots_)
        for (const auto& r : sl.archetype->resources)
            rules5e::register_pool(c.state_, sl.id, r.pool_id, r.max, r.start,
                                   r.recharge == uint8_t(rules5e::FeatureRecharge::ShortRest)  ? rules5e::FeatureRecharge::ShortRest
                                   : r.recharge == uint8_t(rules5e::FeatureRecharge::LongRest) ? rules5e::FeatureRecharge::LongRest
                                                                                              : rules5e::FeatureRecharge::None);
    // Save actions (monster@4 / character@4): recharge and per-day / per-rest usage rows, only for creatures
    // that have one (digest-neutral for every other combat).
    for (const auto& sl : c.slots_)
        for (const auto& sa : sl.archetype->save_actions) {
            if (sa.usage_kind == 3 && !rules5e::find_pool(c.state_, sl.id, sa.pool_id))
                rules5e::register_pool(c.state_, sl.id, sa.pool_id, sa.pool_max, sa.pool_start,
                                       sa.pool_recharge == Recharge::ShortRest  ? rules5e::FeatureRecharge::ShortRest
                                       : sa.pool_recharge == Recharge::LongRest ? rules5e::FeatureRecharge::LongRest
                                                                                : rules5e::FeatureRecharge::None);
            else if (sa.usage_kind == 1 && !sa.recharge_follower)
                rules5e::register_action_use(c.state_, sl.id, sa.usage_key != 0 ? sa.usage_key : sa.spell_id, false);
            else if (sa.usage_kind == 2)
                rules5e::register_feature(c.state_, sl.id, sa.spell_id, sa.uses,
                                          sa.recharge == Recharge::ShortRest ? rules5e::FeatureRecharge::ShortRest
                                                                             : rules5e::FeatureRecharge::LongRest);
        }
    // EC deferred monsters: on_event triggers with usage recharge N-6 get an ActionUse row (owner, trigger id), only for creatures
    // that have one (action_uses folds under 0xA1 only when non-empty, so every other combat hashes as before).
    for (const auto& sl : c.slots_)
        for (const auto& tr : sl.archetype->base.triggers)
            if (tr.recharge_min != 0) rules5e::register_action_use(c.state_, sl.id, tr.id, false);
    // batch 3 ghast Stench (Lich ruling): creature-sourced auras exist from the start of combat, in spawn order (ZoneCreated
    // events; nothing for archetypes without an aura trait, so every other combat hashes as before).
    c.state_.hooks.spells = c.spells_;   // add_feature_aura reads the def; install_hooks sets the same pointer later
    // TODO(deferred, docs/SRD_COMBAT_COVERAGE.md "Auras on summoned creatures"): only creatures present at Combat::create get
    // their aura. A creature summoned mid-combat (spawn_summon) never gets it; no supported summon target has an aura trait
    // today (content/packs has no creature-summoning spell and no "aura" trait), so nothing is lost yet.
    for (const auto& sl : c.slots_)
        for (uint32_t id : sl.archetype->aura_spell_ids) rules5e::add_feature_aura(c.state_, sl.id, id, &opening);
    c.apply_rules_events(opening);
    // v6: where each multi-tile creature stands, once, in spawn order (nothing for 1x1-only combats).
    for (const auto& sl : c.slots_)
        if (sl.archetype->footprint > 1) {
            SimEvent se;
            se.kind = SimEvent::Kind::Footprint;
            se.actor = sl.id;
            se.tile = c.pos(sl.id);
            se.rules.a = sl.archetype->footprint;
            c.events_.push_back(se);
        }
    if (c.options_.equipment) c.setup_equipment(content);   // EQUIPMENT.md 9: nothing at all with the option off
    return c;
}

const Combat::Slot* Combat::slot(CombatantId id) const {
    for (const auto& s : slots_) if (s.id == id) return &s;
    return nullptr;
}
ecs::Entity Combat::entity(CombatantId id) const { const Slot* s = slot(id); return s ? s->entity : ecs::kNullEntity; }
const Archetype* Combat::archetype(CombatantId id) const { const Slot* s = slot(id); return s ? s->archetype : nullptr; }
Vec2i Combat::pos(CombatantId id) const {
    const Slot* s = slot(id);
    if (!s) return {};
    // A legendary move's reaction window and the zone check after a kept step see the tile the
    // walk is on, not the origin the token still occupies.
    if (legendary_pos_ && id == legendary_mover_ && !s->gone) return *legendary_pos_;
    if (s->gone) return s->last;   // R-G12: where it stood when it ended
    const TilePos* p = reg_->get<TilePos>(s->entity);
    return p ? Vec2i{p->x, p->y} : Vec2i{};
}
std::optional<uint8_t> Combat::multiattack_option(CombatantId id, std::string_view option_id) const {
    const auto* c = rules5e::find(state_, id);
    if (!c) return std::nullopt;
    for (std::size_t i = 0; i < c->multiattacks.size() && i < 255; ++i)
        if (c->multiattacks[i].id == option_id && c->multiattacks[i].after_action == 0) return uint8_t(i + 1);
    return std::nullopt;
}

bool Combat::hostile(CombatantId a, CombatantId b) const {
    const auto* ca = rules5e::find(state_, a);
    const auto* cb = rules5e::find(state_, b);
    return ca && cb && rules5e::side_of(state_, *ca) != rules5e::side_of(state_, *cb);
}
const rules5e::SpellDef* Combat::spell_def(uint32_t id) const { return spells_ ? spells_->find(id) : nullptr; }

namespace {
using rules5e::AreaShape;
int64_t i64(int v) { return v; }

// One template for area_targets and area_preview. The renderer must call area_preview, not copy this.
struct AreaTemplate {
    const Grid* grid = nullptr;
    AreaShape shape = AreaShape::None;
    bool self_origin = false;
    bool directional = false;
    Combat::Spot cs{};
    Vec2i aim{};
    Vec2i c2{};
    Vec2i a2{};
    int size = 0;    // cone/line length, cube side, sphere/cylinder radius, in tiles
    int width = 1;   // line width in tiles (at least 1)

    bool inside(Vec2i t) const {
        const Vec2i v2{2 * t.x - c2.x, 2 * t.y - c2.y};   // tile centre relative to the caster centre, doubled
        switch (shape) {
            case AreaShape::Cone: {
                const int64_t dot = i64(v2.x) * a2.x + i64(v2.y) * a2.y, cross = i64(v2.x) * a2.y - i64(v2.y) * a2.x;
                const int cheb = std::max(std::abs(v2.x), std::abs(v2.y));
                const int64_t cr = cross < 0 ? -cross : cross;
                // 5e cone: as wide as it is long, i.e. half angle atan(1/2): |cross| * 2 <= dot.
                return dot > 0 && cr * 2 <= dot && cheb <= 2 * size && cheb > 0;
            }
            case AreaShape::Line: {
                // SRD 5.1: a line starts at the caster's front edge. No tile of the caster's own footprint is inside.
                // Direction is taken from the cube centre tile (the lower of an even pair), so an even footprint can
                // aim on a cardinal. Cardinal bands use the cube centering rule: extra width goes toward +x / +y.
                if (t.x >= cs.p.x && t.x < cs.p.x + cs.n && t.y >= cs.p.y && t.y < cs.p.y + cs.n) return false;
                // Lower tile of an even pair: p + (n-1)/2. c2/2 truncates toward zero and picks the upper tile
                // when the anchor is negative.
                const int mid_x = cs.p.x + (cs.n - 1) / 2, mid_y = cs.p.y + (cs.n - 1) / 2;
                const int dx = aim.x - mid_x, dy = aim.y - mid_y;
                if (dx == 0 && dy == 0) return false;
                const int L = size, W = width;
                const int lo = -((W - 1) / 2), hi = W / 2;
                if (dy == 0) {
                    if (dx > 0) {
                        if (t.x < cs.p.x + cs.n || t.x >= cs.p.x + cs.n + L) return false;
                    } else if (t.x >= cs.p.x || t.x < cs.p.x - L) {
                        return false;
                    }
                    return t.y >= mid_y + lo && t.y <= mid_y + hi;
                }
                if (dx == 0) {
                    if (dy > 0) {
                        if (t.y < cs.p.y + cs.n || t.y >= cs.p.y + cs.n + L) return false;
                    } else if (t.y >= cs.p.y || t.y < cs.p.y - L) {
                        return false;
                    }
                    return t.x >= mid_x + lo && t.x <= mid_x + hi;
                }
                if (std::abs(dx) == std::abs(dy)) {
                    // Diagonal: L_k = frontCorner + k * d for k = 1..L. Extra width steps along (-dx_sign, 0):
                    // R_k = L_k + i * (-sx, 0) for i = 0..W-1.
                    const int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
                    const int fx = sx > 0 ? cs.p.x + cs.n - 1 : cs.p.x;
                    const int fy = sy > 0 ? cs.p.y + cs.n - 1 : cs.p.y;
                    for (int k = 1; k <= L; ++k) {
                        const int lx = fx + k * sx, ly = fy + k * sy;
                        for (int i = 0; i < W; ++i)
                            if (t.x == lx + i * (-sx) && t.y == ly) return true;
                    }
                    return false;
                }
                // Off-axis: integer projection from the front-edge exit of the ray that leaves the cube centre tile
                // toward the aim. Length is the authored L past that edge. Width is a half-open band of W tiles;
                // a tile exactly on the far boundary is kept only on the +x / +y side of the ray.
                const int Sx = 2 * mid_x + 1, Sy = 2 * mid_y + 1;
                const int minx = 2 * cs.p.x, maxx = 2 * (cs.p.x + cs.n);
                const int miny = 2 * cs.p.y, maxy = 2 * (cs.p.y + cs.n);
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
                if (dotn * dotn > 4 * int64_t(L) * L * aa * ud2) return false;
                const int64_t crossn = Vxn * dy - Vyn * dx;
                const int64_t lhs = crossn * crossn;
                const int64_t rhs = int64_t(W) * W * aa * ud2;
                if (lhs < rhs) return true;
                if (lhs > rhs) return false;
                int px = -dy, py = dx;
                if (px < 0 || (px == 0 && py < 0)) {
                    px = -px;
                    py = -py;
                }
                return Vxn * px + Vyn * py > 0;
            }
            case AreaShape::Cube: {
                if (!self_origin) {   // centred on the aim tile
                    const int lo = -((size - 1) / 2), hi = size / 2;
                    return t.x >= aim.x + lo && t.x <= aim.x + hi && t.y >= aim.y + lo && t.y <= aim.y + hi;
                }
                // Starts at the caster: the side-`size` square touching the caster's footprint on the side the aim
                // points to (dominant axis; a tie prefers x), centred across on the footprint's centre.
                const bool horiz = std::abs(a2.x) >= std::abs(a2.y);
                const int lo = -((size - 1) / 2), hi = size / 2;
                const int mid_x = (c2.x - 1 + 1) / 2, mid_y = (c2.y - 1 + 1) / 2;   // centre tile (lower of an even pair)
                if (horiz) {
                    const int x0 = a2.x > 0 ? cs.p.x + cs.n : cs.p.x - size;
                    return t.x >= x0 && t.x < x0 + size && t.y >= mid_y + lo && t.y <= mid_y + hi;
                }
                const int y0 = a2.y > 0 ? cs.p.y + cs.n : cs.p.y - size;
                return t.y >= y0 && t.y < y0 + size && t.x >= mid_x + lo && t.x <= mid_x + hi;
            }
            case AreaShape::Sphere:
            case AreaShape::Cylinder: {   // 2D: radius in tiles by Chebyshev distance (the sim's distance metric)
                if (self_origin) return rect_distance(cs.p, cs.n, t, 1) <= size;
                return std::max(std::abs(t.x - aim.x), std::abs(t.y - aim.y)) <= size;
            }
            default: return false;
        }
    }
    // Line of sight from the origin: the aim tile for a point origin, otherwise any caster footprint tile.
    bool origin_sees(Vec2i t) const {
        if (!self_origin && !directional) return grid->line_of_sight(aim, t);
        for (int y = 0; y < cs.n; ++y)
            for (int x = 0; x < cs.n; ++x)
                if (grid->line_of_sight({cs.p.x + x, cs.p.y + y}, t)) return true;
        return false;
    }
    bool member(Vec2i t) const { return inside(t) && origin_sees(t); }
    // A superset of member tiles: the footprint and the aim, each grown by the template's reach. member() is the test.
    void tile_box(int& x0, int& x1, int& y0, int& y1) const {
        const int pad = size + width + 2;
        const int ax0 = cs.p.x - pad, ax1 = cs.p.x + cs.n - 1 + pad;
        const int ay0 = cs.p.y - pad, ay1 = cs.p.y + cs.n - 1 + pad;
        const int bx0 = aim.x - pad, bx1 = aim.x + pad;
        const int by0 = aim.y - pad, by1 = aim.y + pad;
        x0 = ax0 < bx0 ? ax0 : bx0;
        x1 = ax1 > bx1 ? ax1 : bx1;
        y0 = ay0 < by0 ? ay0 : by0;
        y1 = ay1 > by1 ? ay1 : by1;
        // The scan keeps only in-bounds tiles, in this same row order. Intersecting the superset
        // with the loaded chunks' rectangle drops coordinates the scan would skip, and no others.
        if (!grid) return;
        int gx0 = 0, gy0 = 0, gx1 = -1, gy1 = -1;
        grid->world_bounds(gx0, gy0, gx1, gy1);
        if (x0 < gx0) x0 = gx0;
        if (y0 < gy0) y0 = gy0;
        if (x1 > gx1) x1 = gx1;
        if (y1 > gy1) y1 = gy1;
    }
};

// Aim rejections shared with area_targets. "spell has no area" and "bad caster" are checked by the callers, in that
// order, so a missing spell still wins over a bad id. Does not report "no creature in the area".
std::optional<AreaTemplate> make_area_template(const Grid& grid, Combat::Spot cs, const rules5e::SpellDef& def, Vec2i aim,
                                              std::string* error) {
    auto fail = [&](const char* m) -> std::optional<AreaTemplate> {
        if (error) *error = m;
        return std::nullopt;
    };
    if (!grid.in_bounds(aim)) return fail("aim tile out of bounds");
    AreaTemplate g;
    g.grid = &grid;
    g.shape = def.area;
    g.self_origin = def.range_ft == 0;
    g.directional = def.area == AreaShape::Cone || def.area == AreaShape::Line;
    g.cs = cs;
    g.aim = aim;
    g.size = int(def.area_size_ft) / kFeetPerTile;
    g.width = std::max(1, int(def.area_width_ft) / kFeetPerTile);
    // Doubled coordinates keep even footprints' centres integral.
    g.c2 = {2 * cs.p.x + cs.n - 1, 2 * cs.p.y + cs.n - 1};
    g.a2 = {2 * aim.x - g.c2.x, 2 * aim.y - g.c2.y};   // aim relative to the caster's centre
    if (!g.self_origin && !g.directional) {
        if (rect_distance(cs.p, cs.n, aim, 1) * kFeetPerTile > int(def.range_ft)) return fail("aim beyond range");
        bool seen = false;
        for (int y = 0; y < cs.n && !seen; ++y)
            for (int x = 0; x < cs.n && !seen; ++x) seen = grid.line_of_sight({cs.p.x + x, cs.p.y + y}, aim);
        if (!seen) return fail("aim not in line of sight");
    } else if (g.directional || def.area == AreaShape::Cube) {
        if (g.a2.x == 0 && g.a2.y == 0) return fail("aim must differ from the caster's tile");
        // A line aim on any tile of the caster's footprint has no direction past the front edge.
        if (def.area == AreaShape::Line && aim.x >= cs.p.x && aim.x < cs.p.x + cs.n && aim.y >= cs.p.y &&
            aim.y < cs.p.y + cs.n)
            return fail("aim must differ from the caster's tile");
    }
    return g;
}
} // namespace

std::vector<Vec2i> Combat::area_preview(CombatantId caster, const rules5e::SpellDef& def, Vec2i aim,
                                        std::string* error) const {
    auto fail = [&](const char* m) { if (error) *error = m; return std::vector<Vec2i>{}; };
    if (def.area == AreaShape::None) return fail("spell has no area");
    if (!rules5e::find(state_, caster)) return fail("bad caster");
    const auto tmpl = make_area_template(grid_, query_spot(caster), def, aim, error);
    if (!tmpl) return {};
    int x0 = 0, x1 = -1, y0 = 0, y1 = -1;
    tmpl->tile_box(x0, x1, y0, y1);
    std::vector<Vec2i> tiles;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const Vec2i t{x, y};
            if (grid_.in_bounds(t) && tmpl->member(t)) tiles.push_back(t);
        }
    return tiles;
}

std::vector<CombatantId> Combat::area_targets(CombatantId caster, const rules5e::SpellDef& def, Vec2i aim,
                                              std::string* error) const {
    auto fail = [&](const char* m) { if (error) *error = m; return std::vector<CombatantId>{}; };
    if (def.area == AreaShape::None) return fail("spell has no area");
    if (!rules5e::find(state_, caster)) return fail("bad caster");
    const auto tmpl = make_area_template(grid_, query_spot(caster), def, aim, error);
    if (!tmpl) return {};
    std::vector<CombatantId> out;
    for (const auto& sl : slots_) {
        const auto* c = rules5e::find(state_, sl.id);
        if (sl.id == caster || !c || c->dead || c->possessing != 0) continue;
        const Spot s = query_spot(sl.id);   // C-T T9 / E-C1: a carried creature fills its container's footprint
        bool hit = false;
        for (int y = 0; y < s.n && !hit; ++y)
            for (int x = 0; x < s.n && !hit; ++x)
                hit = tmpl->member({s.p.x + x, s.p.y + y});
        if (hit) out.push_back(sl.id);
    }
    if (out.empty()) return fail("no creature in the area");
    return out;
}

std::vector<CombatantId> Combat::within_targets(CombatantId caster, int feet, std::string* error) const {
    auto fail = [&](const char* m) { if (error) *error = m; return std::vector<CombatantId>{}; };
    if (!rules5e::find(state_, caster)) return fail("bad caster");
    std::vector<CombatantId> out;
    for (const auto& sl : slots_) {   // slot order, the same walk as area_targets
        const auto* c = rules5e::find(state_, sl.id);
        if (sl.id == caster || !c || c->dead || c->possessing != 0) continue;
        if (distance_tiles(caster, sl.id) * kFeetPerTile <= feet) out.push_back(sl.id);
    }
    if (out.empty()) return fail("no creature within range");
    return out;
}

bool Combat::spell_in_reach(const rules5e::SpellDef& def, CombatantId caster, CombatantId target) const {
    // C-D D1a: replay re-checks the logged list against the replayed positions. No sight gate.
    if (def.within_ft > 0) {
        if (caster == target || !rules5e::find(state_, target)) return false;
        return distance_tiles(caster, target) * kFeetPerTile <= int(def.within_ft);
    }
    if (def.requires_jumped_ft > 0 || rules5e::is_space_save(def)) {   // B8 landing / B10 Whirlwind / B11 Whelm: footprints overlap
        if (caster == target || !rules5e::find(state_, target)) return false;
        const Spot a = spot(caster), b = spot(target);
        return a.p.x < b.p.x + b.n && b.p.x < a.p.x + a.n && a.p.y < b.p.y + b.n && b.p.y < a.p.y + a.n;
    }
    if (derived_area_) return true;   // area_targets already applied range, origin and line of sight
    // B5 Reel: a pull of creatures grappled by the caster has no second range and no sight check. The grapple
    // gate is the constraint. The attack's reach, not this cast, is what ends the grapple.
    if (def.kind == rules5e::SpellEffectKind::ForcedMove && !def.is_spell &&
        (def.target_requires_any & rules5e::kTargetGateGrappledBySelf) != 0)
        return true;
    if (def.area != AreaShape::None && def.range_ft == 0) {   // self-origin template: anyone inside its extent in sight
        if (caster == target) return true;
        return distance_tiles(caster, target) * kFeetPerTile <= int(def.area_size_ft) && line_of_sight(caster, target);
    }
    if (def.range_ft == 0) return caster == target;   // self
    // EC spider follow-up: a long range (attack_effect Web) extends the legal range (disadvantage beyond range_ft)
    if (distance_tiles(caster, target) * kFeetPerTile > std::max<int>(def.range_ft, def.long_range_ft)) return false;
    return caster == target || line_of_sight(caster, target);
}

int Combat::footprint_size(CombatantId id) const {
    const Slot* s = slot(id);
    if (!s) return 1;
    // The loader sets Combatant::size from the stat block (Medium when size is inert, so it matches Archetype::footprint);
    // a transform sets the form's size and a revert restores it.
    // SRD Squeezing (feat/size-space): a squeezing creature occupies a space one size smaller.
    if (const auto* k = rules5e::find(state_, id)) {
        const int n = int(footprint_of(CreatureSize(uint8_t(k->size))));
        return k->squeezing ? std::max(1, n - 1) : n;
    }
    return int(s->archetype->footprint);
}

int Combat::natural_footprint(CombatantId id) const {
    const Slot* s = slot(id);
    if (!s) return 1;
    if (const auto* k = rules5e::find(state_, id)) return int(footprint_of(CreatureSize(uint8_t(k->size))));
    return int(s->archetype->footprint);
}

// SRD 5.1 Moving Around Other Creatures (feat/size-space): a creature may move through an ally's space, and through a
// hostile's space only when the hostile is at least two sizes larger or smaller. Swarms already ignore spaces (occupied_except).
// B9: Air Form / Water Form may enter a hostile's space at any size difference. The other creature does not gain that.
bool Combat::may_pass(CombatantId mover, CombatantId other) const {
    if (!hostile(mover, other)) return true;
    const auto* a = rules5e::find(state_, mover);
    if (a && a->enter_hostile_space) return true;
    const auto* b = rules5e::find(state_, other);
    return a && b && std::abs(int(a->size) - int(b->size)) >= 2;
}

// The living creature (other than `except`, swarms excluded like occupied_except) whose footprint covers `t`; 0 = none.
namespace { constexpr int kNoHeightFt = -0x7fffffff; }   // occupant_at: ignore vertical spans
CombatantId Combat::occupant_at(Vec2i t, CombatantId except) const { return occupant_at(t, except, kNoHeightFt); }
CombatantId Combat::occupant_at(Vec2i t, CombatantId except, int mover_abs_ft) const {
    const int mover_fp = mover_abs_ft != kNoHeightFt ? footprint_size(except) : 1;
    bool mover_swarm = false;
    for (const auto& s : slots_) if (s.id == except) mover_swarm = s.archetype->swarm;
    if (mover_swarm) return 0;
    for (const auto& s : slots_) {
        const auto* c = rules5e::find(state_, s.id);
        if (s.id == except || !c || c->dead || s.archetype->swarm) continue;
        if (swallow_container(s.id)) continue;   // C-T T9 / E-C1: a carried creature occupies no tile
        const Spot sp = spot(s.id);
        if (t.x >= sp.p.x && t.x < sp.p.x + sp.n && t.y >= sp.p.y && t.y < sp.p.y + sp.n) {
            // altitude PR2: a creature whose vertical span does not overlap the mover's is not in its way.
            if (mover_abs_ft != kNoHeightFt && !spans_overlap(mover_abs_ft, mover_fp, abs_height_ft(s.id), sp.n)) continue;
            return s.id;
        }
    }
    return 0;
}

// B9: true when stopping at `anchor` would end inside a creature this mover may not stop in. Air/Water Form may stop in a
// hostile. Anyone else may stop in no one. Swarms occupy no tiles (occupied_except). A vertical span that does not overlap
// is not in the way (altitude PR2, the same test as overlaps_other).
bool Combat::forbids_stop(CombatantId id, Vec2i anchor, int n) const {
    bool mover_swarm = false;
    for (const auto& s : slots_) if (s.id == id) mover_swarm = s.archetype->swarm;
    if (mover_swarm) return false;
    const auto* me = rules5e::find(state_, id);
    const bool form = me && me->enter_hostile_space;
    const int abs_ft = airborne(id) ? abs_height_ft(id)
                                    : grid_.footprint_ground_ft(anchor, n) + (burrowed(id) && me ? int(me->alt_ft) : 0);
    for (const auto& s : slots_) {
        const auto* c = rules5e::find(state_, s.id);
        if (s.id == id || !c || c->dead || s.archetype->swarm) continue;
        if (swallow_container(s.id)) continue;   // C-T T9 / E-C1: inside, so it does not forbid a stop
        const Spot sp = spot(s.id);
        if (rect_distance(anchor, n, sp.p, sp.n) != 0) continue;
        if (!spans_overlap(abs_ft, n, abs_height_ft(s.id), sp.n)) continue;
        if (form && hostile(id, s.id)) continue;
        return true;
    }
    return false;
}

// Does `id`'s footprint at `anchor` (side n) share a tile with another living creature's space?
bool Combat::overlaps_other(CombatantId id, Vec2i anchor, int n) const {
    // altitude PR2: at the height the mover would have there (an airborne flyer keeps its absolute height).
    const auto* c = rules5e::find(state_, id);
    const int abs_ft = airborne(id) ? abs_height_ft(id)
                                    : grid_.footprint_ground_ft(anchor, n) + (burrowed(id) && c ? int(c->alt_ft) : 0);
    for (int dy = 0; dy < n; ++dy)
        for (int dx = 0; dx < n; ++dx)
            if (occupant_at({anchor.x + dx, anchor.y + dy}, id, abs_ft)) return true;
    return false;
}

// One 5 ft step of the current mover (Step command), checked without side effects. Every tile the footprint newly enters
// must be walkable; an occupied one only when may_pass (and it is difficult terrain: 10 ft). The full footprint is tried
// first; a Large+ creature that does not fit squeezes into a space one size smaller (side n - 1: every foot costs one extra
// foot). A squeezing creature stops squeezing on the first step where its full footprint fits.
std::optional<std::string> Combat::plan_step(CombatantId mover, Vec2i to, StepPlan& plan, bool allow_squeeze,
                                             bool allow_occupied, bool jump_over, std::optional<Vec2i> from_at) const {
    const Vec2i from = from_at ? *from_at : pos(mover);
    if (chebyshev(from, to) != 1) return std::string("step must be to an adjacent tile");
    const int cur = footprint_size(mover), full = natural_footprint(mover);
    const auto* me = rules5e::find(state_, mover);
    const bool squeezing = me && me->squeezing;
    const MoveCaps caps = caps_of(mover);
    const bool air = airborne(mover);   // altitude PR2: flies over low obstacles and creatures below / above it
    const int air_abs = air ? abs_height_ft(mover) : -1;
    const bool under = !air && burrowed(mover);   // tunnels under walkable ground, below surface creatures
    const int depth = under ? int(me->alt_ft) : 0;
    auto fits = [&](int n, bool& through) -> std::optional<std::string> {
        through = false;
        const int abs_ft = air ? air_abs : grid_.footprint_ground_ft(to, n) + depth;
        for (int dy = 0; dy < n; ++dy)
            for (int dx = 0; dx < n; ++dx) {
                const Vec2i t{to.x + dx, to.y + dy};
                if (t.x >= from.x && t.x < from.x + cur && t.y >= from.y && t.y < from.y + cur) continue;
                // A checked long jump crosses open air only. A climbable wall, and any other
                // non-walkable tile, is refused. The named landing is refused later if it is not standable.
                if (jump_over && !grid_.walkable(t) && !grid_.open_air(t))
                    return std::string("tile not walkable");
                const bool crossed = jump_over && grid_.open_air(t);
                if (!crossed && !jump_over && (under ? !(grid_.walkable(t) && !grid_.water(t))
                                        : air ? !grid_.passable_over(t, caps, air_abs) : !grid_.enterable(t, caps)))
                    return std::string("tile not walkable");   // feat/move-modes
                if (const CombatantId o = occupant_at(t, mover, abs_ft)) {
                    // B8 (allow_occupied, jump_kind 0): a Deadly Leap may land in another creature's space.
                    // A checked jump uses may_pass: through a hostile only when it is two sizes larger or smaller.
                    if (!may_pass(mover, o) && !allow_occupied) return std::string("tile occupied");
                    through = true;
                }
            }
        return std::nullopt;
    };
    bool through = false;
    auto err = fits(full, through);
    plan.n = full;
    plan.squeeze = squeezing ? 2 : 0;
    if (err && full >= 2 && (allow_squeeze || squeezing)) {
        bool t2 = false;
        if (!fits(full - 1, t2)) {
            err.reset();
            through = t2;
            plan.n = full - 1;
            plan.squeeze = squeezing ? 0 : 1;
        }
    }
    if (err) return err;
    int cost = step_cost_ft(mover, from, to, plan.n, through || overlaps_other(mover, to, plan.n));
    if (plan.n < full) cost *= 2;                                                 // squeezing: +1 ft per ft
    plan.cost = cost;
    plan.ends_in_other = overlaps_other(mover, to, plan.n);
    return std::nullopt;
}

std::vector<Vec2i> Combat::footprint_tiles_at(CombatantId id, Vec2i anchor) const {
    const int n = footprint_size(id);
    std::vector<Vec2i> out;
    out.reserve(std::size_t(n * n));
    for (int dy = 0; dy < n; ++dy)
        for (int dx = 0; dx < n; ++dx) out.push_back({anchor.x + dx, anchor.y + dy});
    return out;
}

rules5e::CombatantId Combat::swallow_container(rules5e::CombatantId id) const {
    if (id == 0) return 0;
    // E-C1: the contain kind, not a monster id. Engulf (1) and swallow (2) are both carried.
    for (const auto& e : state_.effects)
        if ((e.contain == 1 || e.contain == 2) && e.target == id) return e.caster;
    return 0;
}
Combat::Spot Combat::query_spot(CombatantId id) const {
    if (const rules5e::CombatantId box = swallow_container(id); box != 0 && slot(box)) return spot(box);
    return spot(id);
}
int Combat::query_height(CombatantId id) const {
    if (const rules5e::CombatantId box = swallow_container(id); box != 0 && slot(box)) return abs_height_ft(box);
    return abs_height_ft(id);
}
void Combat::sync_swallowed() {
    // Stored anchor and alt_ft follow the container. A swallow effect remains on a corpse, so that
    // anchor keeps following. An engulf effect ends when the container dies; one still listed on a
    // dead container is not followed (no corpse retention, no corpse-exit). A kind-2 or kind-4 exit
    // has already ended the effect, so this does not pull a freed creature back.
    for (const auto& e : state_.effects) {
        if (e.contain != 1 && e.contain != 2) continue;
        const auto* box = rules5e::find(state_, e.caster);
        if (e.contain == 1 && (!box || box->dead)) continue;
        Slot* sl = nullptr;
        for (auto& s : slots_) if (s.id == e.target) sl = &s;
        if (!sl || sl->gone || !reg_->alive(sl->entity) || !slot(e.caster)) continue;
        const Vec2i anchor = pos(e.caster);
        const Vec2i cur = pos(e.target);
        if (cur.x != anchor.x || cur.y != anchor.y) {
            if (TilePos* tp = reg_->get<TilePos>(sl->entity)) { tp->x = anchor.x; tp->y = anchor.y; }
            else reg_->emplace(sl->entity, TilePos{anchor.x, anchor.y});
            SimEvent se;
            se.kind = SimEvent::Kind::TileMoved;
            se.actor = e.target;
            se.tile = anchor;
            events_.push_back(se);
        }
        set_altitude(e.target, box ? box->alt_ft : 0, kAltMove);
    }
}
void Combat::place_engulf_escape() {
    // Kind 5 only. The Strength check already succeeded and the contain == 1 effect is still in force.
    // Nearest free walkable tile within 1 tile (5 ft, the same 3D distance as kind 2) of the container's
    // footprint. Ties keep the first tile in row scan (y, then x). No tile: leave the effect, so the
    // creature stays engulfed and carried. The chosen tile is this search; nothing else in the step
    // moves occupants before it runs.
    if (state_.contain_exits.empty()) return;
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    grid_.world_bounds(x0, y0, x1, y1);
    for (const auto& ex : state_.contain_exits) {
        if (ex.kind != 5) continue;
        Slot* sl = nullptr;
        for (auto& s : slots_) if (s.id == ex.creature) sl = &s;
        if (!sl || sl->gone || !reg_->alive(sl->entity) || !slot(ex.container)) continue;
        const Spot anchor = spot(ex.container);
        const int box_h = abs_height_ft(ex.container);
        const int fp = std::max(1, footprint_size(ex.creature));
        const auto* who = rules5e::find(state_, ex.creature);
        const int alt = who ? int(who->alt_ft) : 0;
        const auto occ = occupied_except(ex.creature);
        auto free_at = [&](Vec2i p) {
            if (!grid_.footprint_walkable(p, fp)) return false;
            for (int dy = 0; dy < fp; ++dy)
                for (int dx = 0; dx < fp; ++dx)
                    if (std::find(occ.begin(), occ.end(), Vec2i{p.x + dx, p.y + dy}) != occ.end()) return false;
            return true;
        };
        auto dist_at = [&](Vec2i p) {
            const int h = grid_.footprint_ground_ft(p, fp) + alt;
            return rect_distance(p, fp, h, anchor.p, anchor.n, box_h);
        };
        std::optional<Vec2i> best;
        int best_d = 0;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const Vec2i p{x, y};
                const int d = dist_at(p);
                if (d > 1) continue;
                if (!free_at(p)) continue;
                if (!best || d < best_d) { best = p; best_d = d; }
            }
        if (!best) continue;
        std::vector<rules5e::Event> ended;
        if (!rules5e::end_engulf_escape(state_, ex.container, ex.creature, ended)) continue;
        for (const auto& ev : ended) push_rules_event(ev, nullptr);
        if (pos(ex.creature).x == best->x && pos(ex.creature).y == best->y) continue;
        if (TilePos* tp = reg_->get<TilePos>(sl->entity)) { tp->x = best->x; tp->y = best->y; }
        else reg_->emplace(sl->entity, TilePos{best->x, best->y});
        SimEvent se;
        se.kind = SimEvent::Kind::TileMoved;
        se.actor = ex.creature;
        se.tile = *best;
        events_.push_back(se);
    }
}
void Combat::place_regurgitated() {
    // C-T T7 / Q-T4. Kind 2 only, in contain_exits order. Nothing is logged: the tile is a pure
    // function of the board. Kind 1 stays where carry left it. Kind 4 is the logged exit tile.
    // Kind 5 is place_engulf_escape (5 ft, or the effect stays).
    if (state_.contain_exits.empty()) return;
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    grid_.world_bounds(x0, y0, x1, y1);
    for (const auto& ex : state_.contain_exits) {
        if (ex.kind != 2) continue;
        Slot* sl = nullptr;
        for (auto& s : slots_) if (s.id == ex.creature) sl = &s;
        if (!sl || sl->gone || !reg_->alive(sl->entity) || !slot(ex.container)) continue;
        const Spot anchor = spot(ex.container);
        const int box_h = abs_height_ft(ex.container);
        const int fp = std::max(1, footprint_size(ex.creature));
        const auto* who = rules5e::find(state_, ex.creature);
        const int alt = who ? int(who->alt_ft) : 0;
        const auto occ = occupied_except(ex.creature);
        auto free_at = [&](Vec2i p) {
            if (!grid_.footprint_walkable(p, fp)) return false;
            for (int dy = 0; dy < fp; ++dy)
                for (int dx = 0; dx < fp; ++dx)
                    if (std::find(occ.begin(), occ.end(), Vec2i{p.x + dx, p.y + dy}) != occ.end()) return false;
            return true;
        };
        auto dist_at = [&](Vec2i p) {
            const int h = grid_.footprint_ground_ft(p, fp) + alt;
            return rect_distance(p, fp, h, anchor.p, anchor.n, box_h);
        };
        // Row scan (y, then x). The first tile at the smallest 3D distance wins a tie.
        auto choose = [&](bool within_10) -> std::optional<Vec2i> {
            std::optional<Vec2i> best;
            int best_d = 0;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const Vec2i p{x, y};
                    const int d = dist_at(p);
                    if (within_10 && d > 2) continue;
                    if (!free_at(p)) continue;
                    if (!best || d < best_d) { best = p; best_d = d; }
                }
            return best;
        };
        std::optional<Vec2i> chosen = choose(true);
        if (!chosen) chosen = choose(false);
        if (!chosen) continue;   // no walkable tile anywhere: the contract is silent, so the creature stays
        if (pos(ex.creature).x == chosen->x && pos(ex.creature).y == chosen->y) continue;
        if (TilePos* tp = reg_->get<TilePos>(sl->entity)) { tp->x = chosen->x; tp->y = chosen->y; }
        else reg_->emplace(sl->entity, TilePos{chosen->x, chosen->y});
        SimEvent se;
        se.kind = SimEvent::Kind::TileMoved;
        se.actor = ex.creature;
        se.tile = *chosen;
        events_.push_back(se);
    }
}

int Combat::distance_tiles(CombatantId a, CombatantId b) const {
    // C-T T9 / E-C1: a carried creature is measured from its container's footprint and altitude.
    const Spot sa = query_spot(a), sb = query_spot(b);
    return rect_distance(sa.p, sa.n, query_height(a), sb.p, sb.n, query_height(b));   // altitude PR3: 3D
}


rules5e::Cover Combat::cover_between(Vec2i origin, int origin_n, Vec2i target, int target_n, CombatantId except_a,
                                      CombatantId except_b) const {
    return cover_between(origin, origin_n, grid_.footprint_ground_ft(origin, std::max(origin_n, 1)), target, target_n,
                         grid_.footprint_ground_ft(target, std::max(target_n, 1)), except_a, except_b);
}

rules5e::Cover Combat::cover_between(Vec2i origin, int origin_n, int origin_ft, Vec2i target, int target_n, int target_ft,
                                      CombatantId except_a, CombatantId except_b) const {
    using rules5e::Cover;
    if (origin_n < 1) origin_n = 1;
    if (target_n < 1) target_n = 1;
    const Spot os{origin, origin_n}, ts{target, target_n};
    // Creature tiles that give half cover (living, present, neither except_a nor except_b), sorted for lookup, each with
    // its vertical span [lo, hi) in ft (altitude PR5).
    std::vector<std::pair<std::pair<int, int>, std::pair<int, int>>> crowd;
    for (const auto& sl : slots_) {
        if (sl.gone || sl.id == except_a || sl.id == except_b) continue;
        if (const auto* ac = rules5e::find(state_, sl.id); ac && ac->possessing != 0) continue;
        const auto* c = rules5e::find(state_, sl.id);
        if (!c || c->dead) continue;
        if (swallow_container(sl.id)) continue;   // C-T T9 / E-C1: it does not stand in the way
        const Spot s = spot(sl.id);
        const int lo = abs_height_ft(sl.id), hi = lo + body_height_ft(s.n);
        for (int y = 0; y < s.n; ++y)
            for (int x = 0; x < s.n; ++x) crowd.push_back({{s.p.x + x, s.p.y + y}, {lo, hi}});
    }
    std::sort(crowd.begin(), crowd.end());
    auto inside = [](Spot s, Vec2i t) {
        return t.x >= s.p.x && t.x < s.p.x + s.n && t.y >= s.p.y && t.y < s.p.y + s.n;
    };
    // The current line, origin corner o to target corner t; heights at t' interpolated by doubled Manhattan distance.
    Vec2i lo_c{};
    int64_t len2 = 1;
    auto num_at = [&](Vec2i c) {   // line height at tile c, scaled by len2
        const int64_t ex = 2 * int64_t(c.x) + 1 - 2 * int64_t(lo_c.x), ey = 2 * int64_t(c.y) + 1 - 2 * int64_t(lo_c.y);
        const int64_t k = std::min(len2, (ex < 0 ? -ex : ex) + (ey < 0 ? -ey : ey));
        return int64_t(origin_ft) * (len2 - k) + int64_t(target_ft) * k;
    };
    auto wall = [&](Vec2i t) {
        if (inside(ts, t) || inside(os, t)) return false;
        const int top = grid_.sight_top_ft(t);
        return top > 0 && num_at(t) < int64_t(top) * len2;
    };
    auto body = [&](Vec2i t) {
        if (wall(t)) return true;
        if (inside(ts, t) || inside(os, t)) return false;
        const std::pair<int, int> key{t.x, t.y};
        auto it = std::lower_bound(crowd.begin(), crowd.end(), key,
                                   [](const auto& e, const std::pair<int, int>& k) { return e.first < k; });
        for (; it != crowd.end() && it->first == key; ++it) {
            const int64_t h = num_at(t);
            if (int64_t(it->second.first) * len2 <= h && h < int64_t(it->second.second) * len2) return true;
        }
        return false;
    };
    const int lines = (ts.n + 1) * (ts.n + 1);
    Cover best = Cover::Total;
    for (int oy = 0; oy <= os.n && best != Cover::None; ++oy)
        for (int ox = 0; ox <= os.n && best != Cover::None; ++ox) {
            const Vec2i o{os.p.x + ox, os.p.y + oy};
            int walls = 0, any = 0;
            for (int ty = 0; ty <= ts.n; ++ty)
                for (int tx = 0; tx <= ts.n; ++tx) {
                    const Vec2i t{ts.p.x + tx, ts.p.y + ty};
                    lo_c = o;
                    const int64_t ldx = int64_t(t.x) - o.x, ldy = int64_t(t.y) - o.y;
                    len2 = std::max<int64_t>(1, 2 * ((ldx < 0 ? -ldx : ldx) + (ldy < 0 ? -ldy : ldy)));
                    if (segment_blocked(o, t, wall)) {
                        ++walls;
                        ++any;
                    } else if (segment_blocked(o, t, body)) {
                        ++any;
                    }
                }
            const Cover c = walls == lines                       ? Cover::Total
                            : 4 * walls >= 3 * lines             ? Cover::ThreeQuarters
                            : any > 0                            ? Cover::Half
                                                                 : Cover::None;
            if (uint8_t(c) < uint8_t(best)) best = c;
        }
    return best;
}

rules5e::SightFacts Combat::sight_facts_of(CombatantId viewer, CombatantId subject) const {
    rules5e::SightFacts f;
    const auto* viewer_c = rules5e::find(state_, viewer);
    const auto* subject_c = rules5e::find(state_, subject);
    if (!viewer_c || !subject_c || viewer_c->possessing != 0 || subject_c->possessing != 0) {
        f.line_of_sight = false;
        f.audible = false;
        return f;
    }
    const Vec2i vp = pos(viewer), sp = pos(subject);
    const int dist = distance_tiles(viewer, subject);
    f.distance_ft = uint16_t(std::min(dist * kFeetPerTile, 65535));
    f.line_of_sight = line_of_sight(viewer, subject);   // altitude PR5: 3D LoS (absolute heights at both ends)
    if (const auto* t = rules5e::find(state_, subject)) {
        f.subject_invisible = t->has(rules5e::Condition::Invisible);
        // Tremorsense needs the subject in contact with a surface. An airborne flyer is not. Above the
        // ground, contact is on_climb_wall (climbable, and no walkable tile). On the ground, swimming,
        // or burrowed (alt_ft <= 0) it is. The viewer's own contact is not part of this fact. Eye height
        // is unchanged.
        if (airborne(subject))
            f.subject_grounded = false;
        else if (t->alt_ft > 0)
            f.subject_grounded = on_climb_wall(sp, footprint_size(subject));
    }
    f.audible = true;            // Silence deafens via rules (kZoneSilence); hearing is not a light fact

    // LightSample -> TileLight. sim::Light is Dark=0..Bright=2; rules5e::Light is Bright=0..Dark=2.
    auto to_tile = [](LightSample s) {
        rules5e::TileLight t;
        t.light = s.level == Light::Bright   ? rules5e::Light::Bright
                  : s.level == Light::Dim    ? rules5e::Light::Dim
                                             : rules5e::Light::Dark;
        t.magical_darkness = (s.flags & light_flags::kMagicalDark) != 0;
        t.sunlight = (s.flags & light_flags::kSunlight) != 0;
        t.obscured = (s.flags & light_flags::kObscuredHeavy) != 0   ? rules5e::Obscured::Heavy
                     : (s.flags & light_flags::kObscuredLight) != 0 ? rules5e::Obscured::Light
                                                                   : rules5e::Obscured::None;
        return t;
    };
    auto obscured_of = [](LightSample s) {
        return (s.flags & light_flags::kObscuredHeavy) != 0   ? rules5e::Obscured::Heavy
               : (s.flags & light_flags::kObscuredLight) != 0 ? rules5e::Obscured::Light
                                                             : rules5e::Obscured::None;
    };
    // Default without a driver: Bright / clear (legacy "everyone can see" lighting).
    LightSample bright{};
    bright.level = Light::Bright;
    auto sample_at = [&](Vec2i tile) -> LightSample {
        const LightDriver* d = light_.d;
        if (!d) return bright;
        const auto frame = d->latest();
        if (!frame) return bright;
        const int cs = world::kChunkSize;
        const int cx = tile.x >= 0 ? tile.x / cs : -((-tile.x + cs - 1) / cs);
        const int cy = tile.y >= 0 ? tile.y / cs : -((-tile.y + cs - 1) / cs);
        for (const auto& ch : frame->chunks)
            if (ch.coord.x == cx && ch.coord.y == cy) {
                const int lx = tile.x - cx * cs, ly = tile.y - cy * cs;
                return ch.samples[std::size_t(ly * cs + lx)];
            }
        return bright;
    };

    f.viewer = to_tile(sample_at(vp));
    f.subject = to_tile(sample_at(sp));

    // `between`: max zone obscurement on mid-tiles of the centre-to-centre supercover (same walk as Grid::line_of_sight).
    // `between_heavy_only_magical`: every Heavy mid-tile is also magical darkness, so Devil's Sight
    // can treat the line's heavy flag as the darkness itself. One non-magical Heavy tile (fog) clears it.
    rules5e::Obscured between = rules5e::Obscured::None;
    bool any_heavy = false, nonmagical_heavy = false;
    if (vp != sp) {
        const int dx = vp.x < sp.x ? sp.x - vp.x : vp.x - sp.x, dy = vp.y < sp.y ? sp.y - vp.y : vp.y - sp.y;
        const int sx = sp.x > vp.x ? 1 : -1, sy = sp.y > vp.y ? 1 : -1;
        int x = vp.x, y = vp.y, ix = 0, iy = 0;
        while (ix < dx || iy < dy) {
            const int64_t l = int64_t(1 + 2 * ix) * dy, r = int64_t(1 + 2 * iy) * dx;
            if (l == r) {
                x += sx;
                y += sy;
                ++ix;
                ++iy;
            } else if (l < r) {
                x += sx;
                ++ix;
            } else {
                y += sy;
                ++iy;
            }
            if (x == sp.x && y == sp.y) break;   // endpoint is subject.obscured, not between
            const LightSample sample = sample_at({x, y});
            const rules5e::Obscured o = obscured_of(sample);
            if (o == rules5e::Obscured::Heavy) {
                any_heavy = true;
                if ((sample.flags & light_flags::kMagicalDark) == 0) nonmagical_heavy = true;
            }
            if (uint8_t(o) > uint8_t(between)) between = o;
        }
    }
    f.between = between;
    f.between_heavy_only_magical = any_heavy && !nonmagical_heavy;
    return f;
}

rules5e::Cover Combat::cover_of(const rules5e::CoverQuery& q) const {
    using rules5e::Cover;
    if (!rules5e::find(state_, q.target) || q.source == q.target) return Cover::None;
    if (!q.has_origin && !rules5e::find(state_, q.source)) return Cover::None;
    const Spot ts = spot(q.target);
    const Spot os{q.has_origin ? Vec2i{q.origin_x, q.origin_y} : pos(q.source),
                  q.has_origin ? 1 : footprint_size(q.source)};
    // altitude PR5: absolute heights; a point origin (has_origin) sits on its tile's ground.
    const int ofz = q.has_origin ? grid_.ground_ft(os.p) : abs_height_ft(q.source);
    return cover_between(os.p, os.n, ofz, ts.p, ts.n, abs_height_ft(q.target), q.source, q.target);
}

bool Combat::los_spots(Spot a, Spot b) const {
    return los_spots(a, grid_.footprint_ground_ft(a.p, a.n), b, grid_.footprint_ground_ft(b.p, b.n));
}
bool Combat::los_spots(Spot a, int a_ft, Spot b, int b_ft) const {
    if (a.n == 1 && b.n == 1) return grid_.line_of_sight(a.p, b.p, a_ft, b_ft);   // v0 test (3D since altitude PR5)
    for (int ay = 0; ay < a.n; ++ay)
        for (int ax = 0; ax < a.n; ++ax)
            for (int by = 0; by < b.n; ++by)
                for (int bx = 0; bx < b.n; ++bx)
                    if (grid_.line_of_sight({a.p.x + ax, a.p.y + ay}, {b.p.x + bx, b.p.y + by}, a_ft, b_ft)) return true;
    return false;
}

bool Combat::ally_near(CombatantId attacker, Spot target) const {
    const auto* me = rules5e::find(state_, attacker);
    if (!me) return false;
    for (const auto& sl : slots_) {
        const auto* c = rules5e::find(state_, sl.id);
        if (sl.id == attacker || !c || c->dead || rules5e::side_of(state_, *c) != rules5e::side_of(state_, *me) ||
            !rules5e::is_conscious(*c) || rules5e::counts_as_incapacitated(*c) || c->possessing != 0)
            continue;
        const Spot as = spot(sl.id);
        if (rect_distance(as.p, as.n, target.p, target.n) <= 1) return true;
    }
    return false;
}

bool Combat::ally_near_target(CombatantId attacker, CombatantId target) const {
    return ally_near(attacker, spot(target));
}

bool Combat::line_of_sight(CombatantId a, CombatantId b) const {   // altitude PR5: absolute heights at both ends
    return los_spots(spot(a), abs_height_ft(a), spot(b), abs_height_ft(b));
}

std::vector<CombatantId> Combat::gaze_seen(CombatantId viewer) const {
    std::vector<CombatantId> out;
    const auto* v = rules5e::find(state_, viewer);
    if (!v || v->has(rules5e::Condition::Blinded)) return out;
    for (const auto& g : state_.combatants) {
        if (g.id == viewer || g.dead || g.gazes.empty() || g.has(rules5e::Condition::Invisible)) continue;
        int range_ft = 0;
        for (const auto& gz : g.gazes) range_ft = std::max(range_ft, int(gz.range_ft));
        if (distance_tiles(viewer, g.id) * kFeetPerTile > range_ft || !line_of_sight(viewer, g.id)) continue;
        out.push_back(g.id);
    }
    return out;
}

std::vector<Vec2i> Combat::occupied_except(CombatantId id) const {
    std::vector<Vec2i> out;
    bool mover_swarm = false;
    for (const auto& s : slots_) if (s.id == id) mover_swarm = s.archetype->swarm;
    for (const auto& s : slots_) {
        const auto* c = rules5e::find(state_, s.id);
        if (s.id == id || !c || c->dead || c->possessing != 0) continue;
        if (swallow_container(s.id)) continue;   // C-T T9 / E-C1: no tile of its own
        // EC swarm (SRD Swarm): a swarm can occupy another creature's space and vice versa, so a swarm mover sees no other
        // creature's tiles and a swarm's tiles block no one. Without swarms this is the old list.
        if (s.archetype->swarm || mover_swarm) continue;
        if (footprint_size(s.id) == 1) { out.push_back(pos(s.id)); continue; }
        for (Vec2i t : footprint_tiles(s.id)) out.push_back(t);
    }
    return out;
}

void Combat::apply_rules_events(const std::vector<rules5e::Event>& evs) {
    for (const auto& e : evs) {
        if (e.kind == rules5e::EventKind::TurnStarted) { ++turns_started_; falls_.clear(); }   // falls(): this turn only
        SimEvent se;
        se.kind = SimEvent::Kind::Rules;
        se.rules = e;
        events_.push_back(se);
    }
    sync_ecs();
}

void Combat::sync_ecs() {
    for (const auto& s : slots_)
        if (const auto* c = rules5e::find(state_, s.id); c && !s.gone)   // R-G12: a gone summon's entity is destroyed
            if (Health* h = reg_->get<Health>(s.entity)) { h->hp = c->hp; h->hp_max = c->hp_max; }
}

int Combat::melee_reach_tiles(CombatantId id) const {
    const auto* c = rules5e::find(state_, id);
    int best = 0;
    if (c)
        for (const auto& at : c->attacks)
            if (!at.ranged) best = std::max(best, reach_tiles(at.reach_or_range_ft));
    return best;
}

bool Combat::leaves_reach(CombatantId mover, Vec2i from, Vec2i to, int alt_delta_ft) const {
    // Facts only; rules5e decides eligibility (reaction used, incapacitated, policy, Disengage, Flyby).
    // altitude PR3: 3D distances, so rising (alt_delta_ft) out of reach counts too.
    const int zf = abs_height_at(mover, from), zt = abs_height_at(mover, to, alt_delta_ft);
    for (const auto& s : slots_) {
        if (s.id == mover || !hostile(s.id, mover)) continue;
        const auto* c = rules5e::find(state_, s.id);
        if (!c || c->dead) continue;
        const int reach = melee_reach_tiles(s.id);
        if (reach == 0) continue;
        // Nearest-tile distances between the footprints: the mover's before and after the step.
        // C-T T9 / E-C1: a carried reactor's reach is its container's footprint and altitude.
        const Spot rs = query_spot(s.id), f = spot_at(mover, from), t = spot_at(mover, to);
        const int zr = query_height(s.id);
        if (spot_distance(f, zf, rs, zr) <= reach && spot_distance(t, zt, rs, zr) > reach) return true;
    }
    return false;
}

void Combat::install_hooks() {
    // Re-bound before every rules call: Combat is movable, so hooks must not outlive `this`.
    // No decide_reaction: rules5e returns NeedsDecision and sim pauses (settle() is the adapter).
    state_.hooks.decide_reaction = nullptr;
    state_.hooks.poll_order = poll_order_;
    state_.hooks.spells = spells_;
    if (options_.equipment) {   // EQUIPMENT.md 9: only with the option; off = empty hooks = pre-equipment rules
        refresh_interactions(state_);
        state_.hooks.loadout_of = [](const rules5e::EncounterState& st, CombatantId id) -> const rules5e::LoadoutView* {
            const rules5e::Loadout* l = find_loadout(st, id);
            return l ? &l->view : nullptr;
        };
        std::shared_ptr<const ItemDefTable> items = items_;
        state_.hooks.item_def = [items](uint32_t def) -> const rules5e::ItemDef* { return items ? items->find(def) : nullptr; };
        item_events_.clear();
        state_.hooks.ground_item_def = [this](const rules5e::EncounterState& st, uint32_t instance) -> const rules5e::ItemDef* {
            for (const auto& g : st.ground_items)   // the state rules is checking (an AI lookahead copy included)
                if (g.item.instance == instance) return items_ ? items_->find(g.item.def) : nullptr;
            return nullptr;
        };
        state_.hooks.apply_equip = [this](rules5e::EncounterState& st, const rules5e::ActionRequest& req, uint8_t cost,
                                          std::vector<rules5e::Event>&) { apply_equip(st, req, cost); };
    }
    if (spells_) {
        state_.hooks.can_provide_components = [this](const rules5e::EncounterState&, const rules5e::Combatant& caster,
                                                     const rules5e::SpellDef& d) {
            return d.material_cost_cp == 0 || material_entry(caster.id, d) >= 0;
        };
        state_.hooks.spell_target_ok = [this](const rules5e::EncounterState&, const rules5e::Combatant& caster,
                                              const rules5e::SpellDef& d, const rules5e::Combatant& t) {
            return spell_in_reach(d, caster.id, t.id);
        };
        state_.hooks.targets_within = [this](const rules5e::EncounterState&, const std::vector<CombatantId>& ids, int feet) {
            for (std::size_t i = 0; i < ids.size(); ++i)
                for (std::size_t j = i + 1; j < ids.size(); ++j)
                    if (distance_tiles(ids[i], ids[j]) * kFeetPerTile > feet) return false;
            return true;
        };
        // Row 9b (area_save riders: Death Burst): the template centred on the source (its tile is used even when it is
        // dead). Sphere / cylinder around the source need no aim; cone / line / cube / point-origin templates aim at the
        // nearest other living creature (ties: lowest id), and catch nobody when there is none.
        state_.hooks.area_targets = [this](const rules5e::EncounterState& st, const rules5e::Combatant& source,
                                           const rules5e::SpellDef& d) {
            Vec2i aim = pos(source.id);
            const bool centred = d.range_ft == 0 && (d.area == AreaShape::Sphere || d.area == AreaShape::Cylinder);
            if (!centred) {
                const rules5e::Combatant* best = nullptr;
                int best_d = 0;
                for (const auto& o : st.combatants) {
                    if (o.id == source.id || o.dead) continue;
                    const int dist = distance_tiles(source.id, o.id);
                    if (!best || dist < best_d) { best = &o; best_d = dist; }
                }
                if (!best) return std::vector<CombatantId>{};
                aim = pos(best->id);
            }
            return area_targets(source.id, d, aim);
        };
        state_.hooks.can_see = [this](const rules5e::EncounterState&, const rules5e::Combatant& observer,
                                      const rules5e::Combatant& target) {
            return !observer.has(rules5e::Condition::Blinded) && line_of_sight(observer.id, target.id);
        };
    }
    // Row 13: what UseFeature spends / grants (usage.pool + cost, grant_action, heal_pool).
    // R-G9 (FORCED_MOVEMENT.md §3): forced moves and teleports resolve on sim's grid and commit at once. The shove push keeps
    // EC #104's placement in complete() (the hook only reports its 5 ft), and rules flags it (shove_forced_flag).
    // 7.2t cover: pure geometry over the current positions (replay recomputes it from the replayed board).
    state_.hooks.cover = [this](const rules5e::EncounterState&, const rules5e::CoverQuery& q) { return cover_of(q); };
    // 7.2x vision: per-pair SightFacts from light samples + LOS + zones + invisibility (derive_sight in rules).
    state_.hooks.sight_facts = [this](const rules5e::EncounterState&, const rules5e::Combatant& viewer,
                                      const rules5e::Combatant& subject) {
        rules5e::SightFacts f = sight_facts_of(viewer.id, subject.id);
        // Prefer the combatant rules passed (start-of-step during a step) for Invisible; outlined is cleared in rules.
        f.subject_invisible = subject.has(rules5e::Condition::Invisible);
        return f;
    };
    state_.hooks.forced_move = [this](const rules5e::EncounterState&, const rules5e::ForcedMoveQuery& q) { return resolve_forced(q); };
    state_.hooks.forced_move_order = [this](const rules5e::EncounterState&, std::span<const rules5e::ForcedMoveQuery> qs) {
        std::vector<std::size_t> idx(qs.size());
        for (std::size_t i = 0; i < idx.size(); ++i) idx[i] = i;
        std::vector<int> dist(qs.size());
        for (std::size_t i = 0; i < qs.size(); ++i) dist[i] = distance_tiles(qs[i].source, qs[i].mover);
        std::stable_sort(idx.begin(), idx.end(), [&](std::size_t x, std::size_t y) {
            if (dist[x] != dist[y]) return dist[x] > dist[y];   // farthest from the origin first
            return qs[x].mover < qs[y].mover;                   // ties: lower id
        });
        return idx;
    };
    // R-G11: zone membership from sim's positions (Appear / StartTurn / EndTurn rows, completely_within rows).
    state_.hooks.zone_contains = [this](const rules5e::EncounterState& st, uint32_t zone_id, CombatantId id, bool completely) {
        const rules5e::ActiveZone* z = rules5e::find_zone(st, zone_id);
        return z && rules5e::find(st, id) && zone_holds(*z, id, spot(id), completely);
    };
    // §86. Empty hooks mean "not underwater" and "no footprint snapshot". Sim always installs both.
    state_.hooks.underwater = [this](const rules5e::EncounterState&, CombatantId id) { return underwater(id); };
    state_.hooks.footprint_anchor = [this](const rules5e::EncounterState&, CombatantId id) -> std::optional<rules5e::FootprintAnchor> {
        if (!rules5e::find(state_, id)) return std::nullopt;
        const Vec2i p = pos(id);
        const int n = std::max(1, footprint_size(id));
        return rules5e::FootprintAnchor{p.x, p.y, uint8_t(std::min(n, 255))};
    };
    // R-G12 summons (7.2r, §3.3 / D1): the creature of option `idx` of a Summon spell (content only, pure), and the CR-band
    // count table. A spell without sim summon options summons nothing.
    state_.hooks.build_summon = [this](const rules5e::EncounterState&, const rules5e::Combatant&, const rules5e::SpellDef& def, uint8_t,
                                       uint8_t idx) -> std::optional<rules5e::Combatant> {
        const SummonOptions* o = content_ ? content_->summon_options(def.id) : nullptr;
        if (!o || idx >= o->archetypes.size()) return std::nullopt;
        const Archetype* a = content_->find(o->archetypes[idx]);
        if (!a) return std::nullopt;
        return a->base;
    };
    state_.hooks.summon_choice_ok = [this](const rules5e::EncounterState&, const rules5e::Combatant&, const rules5e::SpellDef& def,
                                           uint8_t slot_level, const std::vector<uint8_t>& ar) {
        const SummonOptions* o = content_ ? content_->summon_options(def.id) : nullptr;
        if (!o) return false;
        for (uint8_t k : ar) if (k >= o->archetypes.size() || !content_->find(o->archetypes[k])) return false;
        if (const auto cap = content_->summon_max_slot(def.id); cap && slot_level > *cap) return false;
        if (const auto* gm = content_->summon_gm_options(def.id)) {
            // Conjure Animals: the author supplies the beast for each printed count. No default pick.
            const auto it = gm->find(uint8_t(ar.size()));
            if (it == gm->end()) return false;
            for (uint8_t k : ar) if (k != it->second) return false;
            const Archetype* beast = content_->find(o->archetypes[it->second]);
            if (!beast) return false;
            const uint32_t cap_cr = ar.size() == 1 ? 16 : ar.size() == 2 ? 8 : ar.size() == 4 ? 4 : ar.size() == 8 ? 2 : 0;
            if (cap_cr == 0 || beast->cr_x8 < 0 || uint32_t(beast->cr_x8) > cap_cr) return false;
            return true;
        }
        if (o->table == SummonOptions::Table::Any) return true;
        const std::size_t mult = slot_level >= 9 ? 4 : slot_level >= 7 ? 3 : slot_level >= 5 ? 2 : 1;
        uint32_t cap = 0;   // CR cap in eighths for the count: 1 -> CR 2, 2 -> CR 1, 4 -> CR 1/2, 8 -> CR 1/4 (times mult)
        if (ar.size() == mult) cap = 16;
        else if (ar.size() == 2 * mult) cap = 8;
        else if (ar.size() == 4 * mult) cap = 4;
        else if (ar.size() == 8 * mult) cap = 2;
        else return false;
        for (uint8_t k : ar) if (content_->find(o->archetypes[k])->cr_x8 < 0 || uint32_t(content_->find(o->archetypes[k])->cr_x8) > cap) return false;
        return true;
    };
    state_.hooks.shove_forced_flag = true;   // rules flags the shove push (c = 1); sim no longer flags its copy (same events)
    // R-G12 (7.2q): transform forms. Live play and replay install the same closure; it reads content, its arguments and the
    // (replayed) board only.
    state_.hooks.build_form = [this](const rules5e::EncounterState&, const rules5e::Combatant& who, rules5e::FormKind kind,
                                     uint32_t source, uint8_t index) { return build_form(who, kind, source, index); };
    state_.hooks.shape_zero_hp = [this](rules5e::EncounterState& st, rules5e::Combatant& who) {
        const Slot* sl = slot(who.id);
        if (!sl || in_sunlight(who.id)) return false;
        for (const auto& [fid, ff] : sl->archetype->form_features) {
            if (ff.zero_hp_form.empty()) continue;
            for (std::size_t i = 0; i < ff.shapes.size(); ++i) {
                if (ff.shapes[i].id != ff.zero_hp_form) continue;
                auto built = build_form(who, rules5e::FormKind::Shapechanger, fid, uint8_t(i));
                if (!built) return false;
                if (who.form != rules5e::FormKind::None) rules5e::revert_form(who);
                if (!rules5e::apply_form(who, rules5e::FormKind::Shapechanger, *built)) return false;
                who.form_source = fid;
                who.form_archetype = uint8_t(i + 1);
                st.transforms += 1;
                return true;
            }
        }
        return false;
    };
    state_.hooks.shape_refused = [this](const rules5e::EncounterState&, const rules5e::Combatant& who) {
        const Slot* sl = slot(who.id);
        if (!sl) return false;
        bool gated = false;
        for (const auto& [fid, ff] : sl->archetype->form_features)
            if (ff.refuse_in_sunlight) gated = true;
        return gated && in_sunlight(who.id);
    };
    state_.hooks.feature_spec = [this](const rules5e::EncounterState&, const rules5e::Combatant& actor, uint32_t feature_id)
        -> std::optional<rules5e::FeatureSpec> {
        if (const Archetype* arch = archetype(actor.id))
            if (auto it = arch->feature_specs.find(feature_id); it != arch->feature_specs.end()) return it->second;
        return std::nullopt;
    };
    // Row 12: apply_modifier features hand their compiled rows to rules when used (UseFeature).
    state_.hooks.feature_modifiers = [this](const rules5e::EncounterState&, const rules5e::Combatant& actor, uint32_t feature_id) {
        std::vector<rules5e::ModifierSpec> rows;
        if (const Archetype* arch = archetype(actor.id))
            if (auto it = arch->feature_modifiers.find(feature_id); it != arch->feature_modifiers.end()) rows = it->second;
        return rows;
    };
    state_.hooks.in_range = [this](const rules5e::EncounterState&, const rules5e::ReactionWindow& w,
                                   const rules5e::Combatant& r) {
        if (w.trigger == ReactionTrigger::BeingHit) return r.id == w.target;   // Shield: the creature hit
        if (w.trigger == ReactionTrigger::Damaged) return r.id == w.target;       // reduce_damage / retaliate / riposte: the creature hurt
        if (w.trigger == ReactionTrigger::AllyAttacked)                          // Protection: within 5 ft of the ally attacked
            return r.id != w.target && distance_tiles(r.id, w.target) * kFeetPerTile <= 5;   // footprint-aware nearest-tile distance
        if (w.trigger == ReactionTrigger::Damaged) return r.id == w.target;       // reduce_damage / retaliate / riposte: the creature hurt
        if (w.trigger == ReactionTrigger::AllyAttacked)                          // Protection: within 5 ft of the ally attacked
            return r.id != w.target && distance_tiles(r.id, w.target) * kFeetPerTile <= 5;   // footprint-aware nearest-tile distance
        if (w.trigger == ReactionTrigger::AttackRolled)   // R-G7 Cutting Words: within 60 ft of the attacker and able to see it
            return r.id != w.trigger_actor && distance_tiles(r.id, w.trigger_actor) * kFeetPerTile <= 60 &&
                   !r.has(rules5e::Condition::Blinded) && line_of_sight(r.id, w.trigger_actor);   // footprint-aware nearest-tile
        if (w.trigger == ReactionTrigger::SpellCast) {   // Counterspell: within the counter spell's range, in sight
            if (!spells_) return false;
            for (uint32_t id : r.spells_known) {
                const rules5e::SpellDef* d = spells_->find(id);
                if (d && d->kind == rules5e::SpellEffectKind::Counter &&
                    distance_tiles(r.id, w.trigger_actor) * kFeetPerTile <= int(d->range_ft) &&
                    line_of_sight(r.id, w.trigger_actor))
                    return true;
            }
            return false;
        }
        if (w.trigger != ReactionTrigger::LeavingReach) return false;
        // A legendary move names the tile it is leaving and the tile it would enter. Comparing only
        // the origin with the final destination misses a hostile whose reach the path crosses.
        const bool leg = legendary_step_from_ && legendary_step_to_ && w.trigger_actor == legendary_mover_;
        const auto to = leg ? legendary_step_to_ : moving_to(w.trigger_actor);
        if (!to) return false;
        const int reach = melee_reach_tiles(r.id);
        if (reach == 0) return false;
        const Spot rs = spot(r.id);
        const Spot f = leg ? spot_at(w.trigger_actor, *legendary_step_from_) : spot(w.trigger_actor);
        const Spot t = spot_at(w.trigger_actor, *to);
        const int zr = abs_height_ft(r.id);
        const int zf = leg ? abs_height_at(w.trigger_actor, *legendary_step_from_) : abs_height_ft(w.trigger_actor);
        const int zt = leg ? abs_height_at(w.trigger_actor, *to, legendary_step_alt_) : moving_abs_height(w.trigger_actor, *to);
        return spot_distance(f, zf, rs, zr) <= reach && spot_distance(t, zt, rs, zr) > reach;   // altitude PR3: 3D
    };
    // A readied ranged attack's facts are taken when it fires, not when it was readied.
    state_.hooks.refresh_ready = [this](const rules5e::EncounterState&, const rules5e::ReadiedAction& ra,
                                        const rules5e::Event& e) -> std::optional<ActionRequest> {
        if (ra.response.kind == ActionKind::Move) {   // R-G11: the readied Move's zone membership, taken when it fires
            if (state_.zones.empty()) return std::nullopt;
            const auto it = readied_dest_.find(ra.actor);
            if (it == readied_dest_.end()) return std::nullopt;
            ActionRequest q = ra.response;
            const Spot from = spot(ra.actor), to = spot_at(ra.actor, it->second);
            zone_lists(ra.actor, from, to, q);
            q.zone_changes = zone_changes_for(ra.actor, from, to);
            return q;
        }
        if (ra.response.kind != ActionKind::Attack) return std::nullopt;
        const auto* a = rules5e::find(state_, ra.actor);
        if (!a || ra.response.attack_index >= a->attacks.size()) return std::nullopt;
        const Spot rp = spot(ra.actor);
        const Spot tp = ra.response.target == e.actor ? spot_at(e.actor, moving_to(e.actor).value_or(pos(e.actor)))
                                                      : spot(ra.response.target);
        ActionRequest q = ra.response;
        q.ally_near_target = ally_near(ra.actor, tp);   // facts are taken when the readied attack fires
        if (!a->attacks[ra.response.attack_index].ranged) return q;   // melee: only the ally fact is refreshed
        const int tz = ra.response.target == e.actor ? moving_abs_height(e.actor, tp.p) : abs_height_ft(ra.response.target);
        if (!ranged_attack_facts(ra.actor, ra.response.attack_index, rp, tp, tz, q, nullptr)) return std::nullopt;
        q.target_within_5ft = spot_distance(rp, abs_height_ft(ra.actor), tp, tz) <= 1;
        return q;
    };
    state_.hooks.ready_trigger = [this](const rules5e::EncounterState&, const rules5e::ReadiedAction& ra,
                                        const rules5e::Event& e) {
        if (e.kind != rules5e::EventKind::Moved || e.actor == ra.actor) return false;
        const auto kind = ReadyTriggerKind(ra.trigger_id >> 8);
        const int tiles = int(ra.trigger_id & 0xFF);
        const auto* mover = rules5e::find(state_, e.actor);
        if (!mover || mover->dead) return false;
        if (kind == ReadyTriggerKind::TargetWithin && e.actor != ra.response.target) return false;
        if (kind == ReadyTriggerKind::HostileWithin && !hostile(e.actor, ra.actor)) return false;
        const Vec2i mp = moving_to(e.actor).value_or(pos(e.actor));
        const Spot ms = spot_at(e.actor, mp), rs = spot(ra.actor);
        const int mz = moving_abs_height(e.actor, mp), rz = abs_height_ft(ra.actor);   // altitude PR3: 3D
        if (spot_distance(ms, mz, rs, rz) > tiles) return false;
        if (ra.response.kind == ActionKind::Attack) {
            const auto* a = rules5e::find(state_, ra.actor);
            const auto* t = rules5e::find(state_, ra.response.target);
            if (!a || !t || t->dead || ra.response.attack_index >= a->attacks.size()) return false;
            const Spot ts = ra.response.target == e.actor ? ms : spot(ra.response.target);
            const int td = spot_distance(rs, rz, ts, ra.response.target == e.actor ? mz : abs_height_ft(ra.response.target));
            if (a->attacks[ra.response.attack_index].ranged) {
                const Archetype* arch = attack_archetype(ra.actor);
                const int lt = arch ? reach_tiles(arch->long_range_ft[ra.response.attack_index]) : 0;
                return td <= lt && los_spots(rs, rz, ts, ra.response.target == e.actor ? mz : abs_height_ft(ra.response.target));
            }
            return td <= reach_tiles(a->attacks[ra.response.attack_index].reach_or_range_ft);
        }
        if (ra.response.kind == ActionKind::Move) {
            auto it = readied_dest_.find(ra.actor);
            if (it == readied_dest_.end()) return false;
            if (it->second == mp) return false;
            const int fp = footprint_size(ra.actor);
            for (const auto& sl : slots_) {
                const auto* c = rules5e::find(state_, sl.id);
                if (sl.id == ra.actor || sl.id == e.actor || !c || c->dead) continue;
                const Spot o = spot(sl.id);
                if (rect_distance(it->second, fp, o.p, o.n) == 0) return false;   // 1x1 vs 1x1: same tile
            }
            return true;
        }
        return false;
    };
}

bool Combat::move_tile(CombatantId mover, Vec2i to, const std::vector<rules5e::Event>& evs) {
    for (const auto& e : evs)
        if (e.kind == rules5e::EventKind::MoveInterrupted && e.actor == mover) return false;
    if (TilePos* p = reg_->get<TilePos>(entity(mover))) { p->x = to.x; p->y = to.y; }
    SimEvent se;
    se.kind = SimEvent::Kind::TileMoved;
    se.actor = mover;
    se.tile = to;
    events_.push_back(se);
    return true;
}

static const ActiveFeature* find_active(const Archetype* a, uint32_t fid) {
    if (!a) return nullptr;
    for (const auto& f : a->active)
        if (f.feature_id == fid) return &f;
    return nullptr;
}

uint8_t Combat::feature_uses_left(CombatantId id, uint32_t fid) const {
    const ActiveFeature* f = find_active(archetype(id), fid);
    if (!f) return 0;
    return rules5e::feature_uses_left(state_, id, fid);
}

// The hook table is a derived binding to `this` (not hashed, not logged; submit re-installs it before every rules call), so
// re-binding it from a const query changes nothing observable. It must be bound here: before the first submit it is empty, and
// after a move of the Combat it points at the old object.
std::vector<CombatantId> Combat::ward_alternates(CombatantId actor, CombatantId warded, uint32_t spell_id, uint8_t attack_index) const {
    const_cast<Combat*>(this)->install_hooks();
    return rules5e::ward_alternate_targets(state_, actor, warded, spell_id, attack_index);
}
rules5e::HealSplitCheck Combat::heal_split_check(CombatantId user, const rules5e::FeatureSpec& spec,
                                                 const std::vector<rules5e::HealShare>& split) const {
    const auto* u = rules5e::find(state_, user);
    if (!u) return {0, rules5e::HealSplitReason::BadTarget};
    const_cast<Combat*>(this)->install_hooks();
    return rules5e::check_heal_split(state_, *u, spec, split);
}
bool Combat::can_use_feature(CombatantId id, uint32_t fid) const {
    const ActiveFeature* f = find_active(archetype(id), fid);
    if (!f || state_.ended || state_.pending || rules5e::turn_body(state_) != id) return false;
    if (f->kind == "ignited_illumination") {
        const auto* k = rules5e::find(state_, id);
        if (!k || rules5e::is_incapacitated(*k)) return false;
    }
    // The ghost's turn drives the body (current_actor stays the ghost). A blocked class
    // feature is refused whoever the actor is, or the built-in AI offers it and the rules reject it.
    if (const auto* k0 = rules5e::find(state_, id); k0 && k0->possessed_by != 0 &&
        std::find(k0->possession_blocked_features.begin(), k0->possession_blocked_features.end(), fid) !=
            k0->possession_blocked_features.end())
        return false;
    if (feature_uses_left(id, fid) == 0) return false;
    if (const Archetype* ar = archetype(id)) {   // R-G12 wild_shape: its uses are a resources[] pool (form features only)
        const auto sp = ar->feature_specs.find(fid);
        if (sp != ar->feature_specs.end() && sp->second.form != 0 && sp->second.pool != 0) {
            const rules5e::ResourcePool* p = rules5e::find_pool(state_, id, sp->second.pool);
            if (!p || p->cur < sp->second.pool_cost) return false;
        }
    }
    if (const auto* k = rules5e::find(state_, id))   // R-G12 (D7): a feature the form cannot physically use
        if (std::find(k->form_blocked_features.begin(), k->form_blocked_features.end(), fid) != k->form_blocked_features.end()) return false;
    if (f->cost == FeatureCost::Free) return true;
    return f->cost == FeatureCost::BonusAction ? state_.budget.bonus_action : state_.budget.action || state_.budget.extra_actions > 0;
}

void Combat::clear_legendary_move() {
    legendary_mover_ = 0;
    legendary_to_.reset();
    legendary_log_to_.reset();
    legendary_origin_.reset();
    legendary_stop_.reset();
    legendary_step_from_.reset();
    legendary_step_to_.reset();
    legendary_pos_.reset();
    legendary_path_.clear();
    legendary_alt_ = 0;
    legendary_fly_alt_ = 0;
    legendary_step_alt_ = 0;
    legendary_fly_alt_kept_ = false;
    legendary_flight_ = false;
    state_.hooks.legendary_step = nullptr;
    state_.hooks.legendary_step_kept = nullptr;
}

void Combat::bind_legendary_walk() {
    if ((legendary_path_.empty() && legendary_fly_alt_ == 0) || !legendary_origin_ || legendary_mover_ == 0) return;
    state_.hooks.legendary_step = [this](const rules5e::EncounterState&, rules5e::CombatantId who, int index)
        -> std::optional<rules5e::LegendaryStepFacts> {
        if (who != legendary_mover_) return std::nullopt;
        if (index < 0) {
            legendary_step_from_.reset();
            legendary_step_to_.reset();
            legendary_pos_.reset();
            legendary_step_alt_ = 0;
            if (index == -1) { legendary_stop_ = legendary_origin_; legendary_fly_alt_kept_ = false; }
            else if (legendary_stop_) legendary_to_ = legendary_stop_;   // -2: later hooks see where the walk ended
            return std::nullopt;
        }
        if (index == int(legendary_path_.size()) && legendary_fly_alt_ != 0) {
            // Phase 1.2b: the vertical change on the tile the horizontal leg reached. Same resolution as #521's
            // vertical legendary move; it does not retile zones (zones cover every altitude).
            const Vec2i p = legendary_path_.empty() ? *legendary_origin_ : legendary_path_.back();
            legendary_step_from_ = p;
            legendary_step_to_ = p;
            legendary_to_ = p;
            legendary_pos_ = p;
            legendary_step_alt_ = legendary_fly_alt_;
            rules5e::LegendaryStepFacts f;
            f.cost_ft = int16_t(std::abs(int(legendary_fly_alt_)));
            f.leaves_reach = leaves_reach(who, p, p, legendary_fly_alt_);
            return f;
        }
        if (index >= int(legendary_path_.size())) return std::nullopt;
        legendary_step_alt_ = 0;
        const Vec2i prev = index == 0 ? *legendary_origin_ : legendary_path_[std::size_t(index - 1)];
        const Vec2i p = legendary_path_[std::size_t(index)];
        legendary_step_from_ = prev;
        legendary_step_to_ = p;
        legendary_to_ = p;
        legendary_pos_ = prev;   // the opportunity attack sees the tile being left
        rules5e::LegendaryStepFacts f;
        f.cost_ft = int16_t(step_cost_ft(who, prev, p));
        f.leaves_reach = leaves_reach(who, prev, p);
        if (!state_.zones.empty()) {
            rules5e::ActionRequest q;
            const int fp = footprint_size(who);
            zone_lists(who, spot_at(who, prev), Spot{p, fp}, q);
            f.zones_entered = std::move(q.zones_entered);
            f.zones_left = std::move(q.zones_left);
            f.zones_within = std::move(q.zones_within);
            f.zone_changes = zone_changes_for(who, spot_at(who, prev), Spot{p, fp});
        }
        return f;
    };
    state_.hooks.legendary_step_kept = [this](const rules5e::EncounterState&, rules5e::CombatantId who, int index) {
        if (who != legendary_mover_ || index < 0) return;
        if (index == int(legendary_path_.size()) && legendary_fly_alt_ != 0) { legendary_fly_alt_kept_ = true; return; }
        if (index >= int(legendary_path_.size())) return;
        legendary_stop_ = legendary_path_[std::size_t(index)];
        legendary_pos_ = legendary_stop_;   // zone membership sees the tile just entered
    };
}

std::optional<Vec2i> Combat::moving_to(CombatantId id) const {
    if (legendary_to_ && id == legendary_mover_) return legendary_to_;
    if (step_to_ && id == rules5e::turn_body(state_)) return step_to_;
    // A readied Move resolving inside another creature's request.
    if (id != rules5e::turn_body(state_)) return readied_destination(id);
    return std::nullopt;
}

// Applies a completed request: rules events, then sim events (tiles) in the order of their
// rules Moved events, then sim bookkeeping (readied destinations).
const std::vector<EquipmentEntry>& Combat::equipment(CombatantId id) const {
    static const std::vector<EquipmentEntry> kNone;
    auto it = equipment_.find(id);
    return it == equipment_.end() ? kNone : it->second;
}

// CONTENT_CONVENTIONS §7 rule 2: the first entry (array order) whose id equals components.m.item exactly and whose
// value_gp * 100 >= cost_cp. No item key: nothing provides it (rule 3).
int Combat::material_entry(CombatantId caster, const rules5e::SpellDef& d) const {
    if (d.material_item.empty()) return -1;
    const auto& eq = equipment(caster);
    for (std::size_t i = 0; i < eq.size(); ++i)
        if (eq[i].id == d.material_item && uint64_t(eq[i].value_gp) * 100u >= d.material_cost_cp) return int(i);
    return -1;
}

void Combat::complete(const rules5e::LoggedStep& ls, const std::vector<rules5e::Event>& evs, std::optional<Vec2i> to,
                      std::optional<std::size_t> teardown_begin) {
    const auto& q = ls.request;
    // R-G12 (SUMMONS_TRANSFORMS.md §3.5, v10 gate): in a v10 stream the step that ends the encounter places its sim events before
    // the teardown block and EncounterEnded: rules events [0, split) now, the rest after the sim events. Every older stream
    // (no R-G12 construct) keeps split = size, today's order byte for byte.
    std::size_t split = evs.size();
    if (!evs.empty() && evs.back().kind == rules5e::EventKind::EncounterEnded) {
        bool v10 = event_stream_version(events_) >= 10;
        for (const auto& e : evs) v10 = v10 || uint8_t(e.kind) > uint8_t(kLastRulesEventKindV9);
        if (v10) split = teardown_begin ? std::min(*teardown_begin, evs.size() - 1) : evs.size() - 1;
    }
    pending_removed_.clear();
    struct ClearPlaced { Combat* self; ~ClearPlaced() { self->clear_forced(); } } clear_placed{this};
    // Priced material consumed by a completed cast (rule 4): the entry that satisfied it, one per cast. Rules checked the
    // components for this cast unless it was a sustain or an innate spell not cast as listed; replay runs the same code.
    if (q.kind == ActionKind::CastSpell && !q.sustain && spells_) {
        const rules5e::SpellDef* def = spells_->find(q.spell_id);
        bool checked = def && def->material_cost_cp > 0 && def->material_consumed;
        if (checked && q.innate)
            if (const auto* caster = rules5e::find(state_, q.actor))
                for (const auto& is : caster->innate)
                    if (is.spell_id == q.spell_id) checked = is.as_listed;
        const int idx = checked ? material_entry(q.actor, *def) : -1;
        if (idx >= 0) {
            auto& eq = equipment_[q.actor];
            materials_used_.push_back({q.actor, q.spell_id, uint32_t(idx), eq[std::size_t(idx)].value_gp});
            eq.erase(eq.begin() + idx);
        }
    }
    // v8: the 5 ft shove's Moved{actor = target, target = shover} is forced movement; sim flags it (rules emit c = 0).
    auto is_shove_push = [&q](const rules5e::Event& e) {
        return e.kind == rules5e::EventKind::Moved && q.kind == ActionKind::Attack && q.special == 3 && e.actor == q.target &&
               e.target == q.actor;
    };
    // the shove push arrives flagged c = 1 from rules (EncounterHooks::shove_forced_flag). R-G12: a Summoned spawns its slot and
    // TokenSpawned right after it; a SummonEnded marks the slot gone (TokenRemoved after the step's sim events, see below).
    for (std::size_t i = 0; i < split; ++i) push_rules_event(evs[i], &ls);
    sync_ecs();
    // Possession ended this step: put the ghost back, nearest unoccupied space within 5 ft of the
    // body, then the nearest space at any distance. Row-major ties. The body's altitude and plane.
    if (!state_.possession_exits.empty()) {
        for (const auto& ex : state_.possession_exits) {
            if (!ex.place) continue;
            Slot* sl = nullptr;
            for (auto& s : slots_) if (s.id == ex.ghost) sl = &s;
            if (!sl || sl->gone || !reg_->alive(sl->entity)) continue;
            const Spot anchor = spot(ex.body);
            const int fp = std::max(1, footprint_size(ex.ghost));
            const auto occ = occupied_except(ex.ghost);
            auto free_at = [&](Vec2i p) {
                if (!grid_.footprint_walkable(p, fp)) return false;
                for (int dy = 0; dy < fp; ++dy)
                    for (int dx = 0; dx < fp; ++dx)
                        if (std::find(occ.begin(), occ.end(), Vec2i{p.x + dx, p.y + dy}) != occ.end()) return false;
                return true;
            };
            int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
            grid_.world_bounds(x0, y0, x1, y1);
            Vec2i chosen{};
            bool got = false;
            int best_near = 0;
            // Within 5 ft of the body's whole footprint, nearest the anchor, ties in row-major order.
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const Vec2i p{x, y};
                    if (rect_distance(p, fp, anchor.p, anchor.n) > 1 || !free_at(p)) continue;
                    const int dx = p.x > anchor.p.x ? p.x - anchor.p.x : anchor.p.x - p.x;
                    const int dy = p.y > anchor.p.y ? p.y - anchor.p.y : anchor.p.y - p.y;
                    const int near = dx > dy ? dx : dy;
                    if (!got || near < best_near) { best_near = near; chosen = p; got = true; }
                }
            if (!got) {
                int best = 0;
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        const Vec2i p{x, y};
                        if (!free_at(p)) continue;
                        const int d = rect_distance(p, fp, anchor.p, anchor.n);
                        if (!got || d < best) { best = d; chosen = p; got = true; }
                    }
            }
            if (!got) continue;
            if (auto* ghost = rules5e::find(state_, ex.ghost)) {
                // altitude matches the body. Plane was copied at link and stays.
                if (const auto* body = rules5e::find(state_, ex.body)) {
                    for (auto& g : state_.combatants)
                        if (g.id == ex.ghost) g.alt_ft = body->alt_ft;
                }
                (void)ghost;
            }
            if (TilePos* tp = reg_->get<TilePos>(sl->entity)) { tp->x = chosen.x; tp->y = chosen.y; }
            else reg_->emplace(sl->entity, TilePos{chosen.x, chosen.y});
            SimEvent se;
            se.kind = SimEvent::Kind::TileMoved;
            se.actor = ex.ghost;
            se.tile = chosen;
            events_.push_back(se);
        }
    }
    // R-G8 helpers: put a creature on a tile (forced movement / drag), and end grapples whose holder and held creature are
    // farther apart than the grapple's reach after an effect moved one of them (Grappled is removed from the target; the
    // next step prunes the entry). A plain grapple (via_attack 0xFF, the Grapple action) is 5 ft. An extended rider uses
    // that attack's reach, so a 50 ft tendril still holds after a pull that stops at 25 ft.
    auto place = [this](CombatantId id, Vec2i t) {
        if (TilePos* p = reg_->get<TilePos>(entity(id))) { p->x = t.x; p->y = t.y; }
        SimEvent se;
        se.kind = SimEvent::Kind::TileMoved;
        se.actor = id;
        se.tile = t;
        events_.push_back(se);
    };
    auto free_for = [this](CombatantId id, Vec2i t) { return space_free(id, t); };
    auto release_out_of_reach = [this](CombatantId moved) {
        std::vector<CombatantId> released;
        for (const auto& sc : state_.sourced) {
            if (sc.condition != rules5e::Condition::Grappled || (sc.target != moved && sc.source != moved)) continue;
            if (distance_tiles(sc.source, sc.target) <= grapple_reach_tiles(state_, sc)) continue;
            bool held_elsewhere = false;   // another holder still within its own reach keeps the condition
            for (const auto& o : state_.sourced)
                held_elsewhere = held_elsewhere || (o.condition == rules5e::Condition::Grappled && o.target == sc.target &&
                                                    o.source != sc.source && distance_tiles(o.source, o.target) <= grapple_reach_tiles(state_, o));
            if (!held_elsewhere && std::find(released.begin(), released.end(), sc.target) == released.end()) released.push_back(sc.target);
        }
        for (CombatantId id : released) {
            rules5e::Combatant* held = nullptr;
            for (auto& k : state_.combatants) if (k.id == id) held = &k;
            if (!held || !(held->conditions & rules5e::bit(rules5e::Condition::Grappled))) continue;
            held->conditions &= ~rules5e::bit(rules5e::Condition::Grappled);
            SimEvent se;
            se.kind = SimEvent::Kind::Rules;
            se.rules = {rules5e::EventKind::ConditionRemoved, id, 0, int32_t(rules5e::Condition::Grappled), 0, 0, 0};
            events_.push_back(se);
        }
    };
    std::vector<CombatantId> fired;
    std::size_t placed_i = 0;   // R-G9: hook commits, in the order of their Moved events
    for (const auto& e : evs) {
        if (e.kind == rules5e::EventKind::Moved && (e.c & (kMovedForced | kMovedTeleport)) && !is_shove_push(e)) {
            while (placed_i < forced_placed_.size() && forced_placed_[placed_i].first != e.actor) ++placed_i;
            if (placed_i < forced_placed_.size()) {
                if (e.a > 0) {   // already committed by the hook: the token's TileMoved
                    SimEvent se;
                    se.kind = SimEvent::Kind::TileMoved;
                    se.actor = e.actor;
                    se.tile = forced_placed_[placed_i].second;
                    events_.push_back(se);
                }
                ++placed_i;
            }
            continue;
        }
        // R-G8 shove 5 ft away: Moved{actor = target, target = shover}; push one tile straight away from the shover if it is free.
        if (is_shove_push(e)) {
            const Vec2i sp = pos(q.actor), tp = pos(e.actor);
            const Vec2i d{(tp.x > sp.x) - (tp.x < sp.x), (tp.y > sp.y) - (tp.y < sp.y)};
            const Vec2i dest{tp.x + d.x, tp.y + d.y};
            if ((d.x != 0 || d.y != 0) && free_for(e.actor, dest)) {
                place(e.actor, dest);
                release_out_of_reach(e.actor);
            }
            continue;
        }
        const bool legendary_move = q.kind == ActionKind::LegendaryAction && q.feature_id > 0 && [&] {
            const auto* mv = rules5e::find(state_, q.actor);
            if (!mv || q.feature_id > mv->legendary.size()) return false;
            const auto& o = mv->legendary[std::size_t(q.feature_id - 1)];
            return o.use == rules5e::LegendaryUse::Move || (o.then_fly_half && q.move_mode != 0);   // Phase 1.2b flight
        }();
        const bool legendary_flight = legendary_move && legendary_flight_;
        if (e.kind == rules5e::EventKind::Moved && e.reaction_depth == 0 && e.actor == q.actor && to &&
            (q.kind == ActionKind::Move || legendary_move)) {
            const Vec2i from = pos(q.actor);
            // A legendary move that was stopped mid-path is placed on the last tile kept, not the
            // logged destination and not the origin. A stop before any tile is kept does not move.
            Vec2i dest = *to;
            if (legendary_move && legendary_stop_) dest = *legendary_stop_;
            const bool interrupt = std::any_of(evs.begin(), evs.end(), [&](const rules5e::Event& x) {
                return x.kind == rules5e::EventKind::MoveInterrupted && x.actor == q.actor;
            });
            if (q.squeeze != 0 && !interrupt) {
                SimEvent fe;   // SRD Squeezing: the footprint shrinks / grows back (side a, at the new anchor), before its TileMoved
                fe.kind = SimEvent::Kind::Footprint;
                fe.actor = q.actor;
                fe.tile = dest;
                fe.rules.a = footprint_size(q.actor);
                events_.push_back(fe);
            }
            // altitude PR2: the board before the step (step_altitude derives the new alt_ft from it; replay runs the same code).
            const int g0 = grid_.footprint_ground_ft(from, footprint_size(q.actor)), a0 = abs_height_ft(q.actor);
            const bool air0 = airborne(q.actor);
            if (q.alt_to != 0 && !legendary_flight) {   // vertical move in place: no TileMoved
                if (!interrupt)
                    step_altitude(q, g0, a0, air0);
                continue;
            }
            // Phase 1.2b: a flight's horizontal leg lands like a legendary walk (an airborne step keeps its height);
            // its vertical change is then applied on the tile reached only when the rules kept that entry.
            rules5e::ActionRequest qh = q;
            if (legendary_flight) qh.alt_to = 0;
            bool stepped = false;
            if (!(interrupt && dest == from) && !(legendary_flight && dest == from)) {
                if (legendary_move && interrupt) { place(q.actor, dest); stepped = true; }
                else stepped = move_tile(q.actor, dest, evs);
            }
            // One AltitudeChanged for the whole flight: the horizontal leg's re-base and the vertical change are applied
            // as one net change (the re-base event, if any, is folded into the vertical one).
            const std::size_t ev_mark = events_.size();
            const auto* fc0 = rules5e::find(state_, q.actor);
            const int16_t alt_before = fc0 ? fc0->alt_ft : int16_t(0);
            // A planned middle tile is a crossing only while the jump continues. If the jumper
            // arrived and is down, with no MoveInterrupted, this tile is where the jump stops.
            // Replay has no following jump Move, so it settles the same tile as the landing.
            if (q.jump_kind == 1 && jump_crossing_) {
                const bool stopped = std::any_of(evs.begin(), evs.end(), [&](const rules5e::Event& x) {
                    return x.kind == rules5e::EventKind::MoveInterrupted && x.actor == q.actor;
                });
                const bool down = fc0 && (fc0->dead || fc0->hp <= 0 || rules5e::counts_as_incapacitated(*fc0));
                if (!stopped && down) {
                    jump_crossing_ = false;
                    jump_is_landing_ = true;
                }
            }
            // A middle tile of a checked long jump does not settle altitude, so a lower
            // chasm is crossed without a fall. The landing measures the drop from the take-off.
            if (stepped && !(q.jump_kind == 1 && jump_crossing_)) {
                if (q.jump_kind == 1 && jump_takeoff_ground_ >= 0)
                    step_altitude(qh, jump_takeoff_ground_, jump_takeoff_ground_, false);
                else
                    step_altitude(qh, g0, a0, air0);
            }
            if (legendary_flight && legendary_fly_alt_kept_ && q.alt_to != 0)
                if (const auto* fc = rules5e::find(state_, q.actor)) {
                    const int16_t final_alt = int16_t(fc->alt_ft + q.alt_to);
                    events_.erase(std::remove_if(events_.begin() + std::ptrdiff_t(ev_mark), events_.end(),
                                                 [&](const SimEvent& x) {
                                                     return x.kind == SimEvent::Kind::AltitudeChanged && x.actor == q.actor &&
                                                            x.rules.b == kAltMove;
                                                 }),
                                  events_.end());
                    for (auto& k : state_.combatants) if (k.id == q.actor) k.alt_ft = alt_before;
                    set_altitude(q.actor, final_alt, kAltMove);
                }
            if (stepped)   // drag: creatures the mover holds come along (same step, else into the vacated tile)
                for (CombatantId held : rules5e::grappled_by(state_, q.actor)) {
                    const Vec2i hp = pos(held);
                    const Vec2i same{hp.x + dest.x - from.x, hp.y + dest.y - from.y};
                    std::optional<Vec2i> drag_to;
                    if (same != hp && free_for(held, same)) drag_to = same;
                    else if (distance_tiles(q.actor, held) > 1 && free_for(held, from)) drag_to = from;
                    if (drag_to) {   // v8: a Moved{actor = held, target = grappler, a = feet, c = drag} precedes its TileMoved
                        SimEvent dm;
                        dm.kind = SimEvent::Kind::Rules;
                        const int32_t ft = 5 * std::max(std::abs(drag_to->x - hp.x), std::abs(drag_to->y - hp.y));
                        dm.rules = {rules5e::EventKind::Moved, held, q.actor, ft, 0, kMovedDrag, 0};
                        events_.push_back(dm);
                        if (held == rules5e::turn_body(state_)) {
                            state_.runup_broken = true;
                            state_.budget.runup_ft = 0;
                            state_.budget.jump_leg = 0;
                            state_.budget.jump_leg_ft = 0;
                            state_.budget.jump_leg_running = false;
                        }
                        place(held, *drag_to);
                    }
                    release_out_of_reach(held);
                }
            continue;
        }
        if (e.kind == rules5e::EventKind::Moved) {
            if (e.reaction_depth > 0 && std::find(fired.begin(), fired.end(), e.actor) != fired.end())
                if (auto d = readied_destination(e.actor)) {
                    if (TilePos* p = reg_->get<TilePos>(entity(e.actor))) { p->x = d->x; p->y = d->y; }
                    SimEvent se;
                    se.kind = SimEvent::Kind::TileMoved;
                    se.actor = e.actor;
                    se.tile = *d;
                    events_.push_back(se);
                }
        }
        if (e.kind == rules5e::EventKind::ReadyTriggered) fired.push_back(e.actor);
    }
    // R-G8 monster grapple riders (on_hit kind "grapple"): a hit by the actor's own Attack with that attack grapples the target.
    if (q.kind == ActionKind::Attack && q.special == 0)
        if (const Archetype* arch = attack_archetype(q.actor))
            if (auto g = arch->grapple_on_hit.find(q.attack_index); g != arch->grapple_on_hit.end())
                for (const auto& e : evs)
                    if (e.kind == rules5e::EventKind::AttackResolved && e.reaction_depth == 0 && e.actor == q.actor && (e.c & 1)) {
                        if (g->second.instead_of_damage && !(e.c & 8)) break;   // Tier-A §27: damage was chosen, no grapple
                        std::vector<rules5e::Event> gev;
                        rules5e::grapple(state_, q.actor, e.target, g->second, q.attack_index, gev);   // false past max_grapples: damage only
                        rules5e::settle_falls(state_, gev);   // altitude PR4: an airborne flyer grappled (speed 0) falls
                        apply_rules_events(gev);
                        break;
                    }
    if (q.kind == ActionKind::CastSpell) {   // v5: where each affected creature stood
        bool cast = false;
        // A depth-0 SpellCast, or ActionUsed for a non-spell action (SpellDef::is_spell == false; no SpellCast).
        for (const auto& e : evs)
            cast = cast || ((e.kind == rules5e::EventKind::SpellCast || e.kind == rules5e::EventKind::ActionUsed) &&
                            e.reaction_depth == 0 && e.actor == q.actor);
        if (cast) {
            std::vector<CombatantId> ids = q.targets;
            if (ids.empty()) ids.push_back(q.target);
            for (CombatantId id : ids) {
                SimEvent se;
                se.kind = SimEvent::Kind::SpellTarget;
                se.actor = q.actor;
                se.tile = pos(id);
                se.rules.target = id;
                se.rules.a = int32_t(q.spell_id);
                events_.push_back(se);
            }
        }
    }
    // R-G12 (7.2q): footprints of forms. A side change emits a Footprint (the v6 kind, mid-combat in v10 streams) after the
    // step's rules events; a growing revert that does not fit is first moved to the nearest free anchor (TileMoved). The
    // teardown's reverts (index >= teardown_begin) keep theirs aside: they follow their own Reverted (below).
    const bool ended_now = state_.ended && std::any_of(evs.begin(), evs.end(), [](const rules5e::Event& e) {
        return e.kind == rules5e::EventKind::EncounterEnded;
    });
    std::size_t tb = evs.size();
    if (ended_now) {
        for (std::size_t i = 0; i < evs.size(); ++i)
            if (evs[i].kind == rules5e::EventKind::EncounterEnded) { tb = i; break; }
        if (teardown_begin && *teardown_begin < tb) tb = *teardown_begin;
    }
    std::vector<std::vector<SimEvent>> teardown_sim(evs.size() - tb);
    for (std::size_t i = 0; i < evs.size(); ++i) {
        const auto& e = evs[i];
        if (e.kind != rules5e::EventKind::Transformed && e.kind != rules5e::EventKind::Reverted) continue;
        if (options_.equipment && items_) align_loadout_attacks(state_, e.actor, *items_);
        if (i >= tb) {
            form_footprint(e, teardown_sim[i - tb]);
        } else {
            std::vector<SimEvent> fe;
            form_footprint(e, fe);
            events_.insert(events_.end(), fe.begin(), fe.end());
        }
    }
    // R-G12 v10 rule-7 gate (SUMMONS_TRANSFORMS.md §3.5, SIM_EVENTS.md rule 7): in a v10 stream the step's rules events from
    // `split` on (= tb: the teardown block, then EncounterEnded) are pushed at the end of this step, behind its sim events, each
    // teardown Reverted directly followed by its own form sim events and each teardown SummonEnded by its TokenRemoved (below).
    // Pre-v10 streams have split = size and keep today's order byte for byte (the teardown form events follow the step's).
    if (split == evs.size())
        for (const auto& v : teardown_sim) events_.insert(events_.end(), v.begin(), v.end());
    // Aggressive (rules #111): remember the movement from before the bonus-action Dash; the actor's Moves this turn spend it first.
    {
        const TurnKey now = turn_key();   // R-G12: not (round, turn_index), which a summon joining before the actor shifts
        if (aggressive_ && aggressive_->stamp != now) aggressive_.reset();
        const auto* actor = rules5e::find(state_, q.actor);
        bool dashed = false;
        for (const auto& e : evs) dashed = dashed || (e.kind == rules5e::EventKind::Dashed && e.reaction_depth == 0 && e.actor == q.actor);
        if (q.kind == ActionKind::Dash && q.aggressive && dashed && actor)
            aggressive_ = AggressiveDash{now, q.actor, std::max(0, int(state_.budget.movement_ft) - rules5e::modified_speed(state_, *actor))};   // 7.2u: Dash adds modified_speed
        else if (aggressive_ && q.kind == ActionKind::Move && q.actor == aggressive_->actor)
            aggressive_->free_ft = std::max(0, aggressive_->free_ft - int(q.move_ft));
    }
    for (const auto& e : evs)
        if (e.kind == rules5e::EventKind::ReadyTriggered || e.kind == rules5e::EventKind::ReadyExpired) readied_dest_.erase(e.actor);
    if (q.kind == ActionKind::Ready && q.ready_kind == ActionKind::Move && to) readied_dest_[q.actor] = *to;
    // R-G12: TokenRemoved for the summons that ended in the step's own events (0 HP, concentration), after its sim events;
    // then the teardown block (each SummonEnded b = 5 followed at once by its TokenRemoved, then Reverted) and EncounterEnded.
    for (const auto& e : pending_removed_) events_.push_back(token_removed(e));
    pending_removed_.clear();
    for (std::size_t i = split; i < evs.size(); ++i) {
        push_rules_event(evs[i], &ls);
        if (evs[i].kind == rules5e::EventKind::SummonEnded && !pending_removed_.empty()) {
            events_.push_back(token_removed(pending_removed_.back()));
            pending_removed_.pop_back();
        }
        if (i >= tb) events_.insert(events_.end(), teardown_sim[i - tb].begin(), teardown_sim[i - tb].end());
    }
    for (const auto& e : pending_removed_) events_.push_back(token_removed(e));   // none expected (every teardown one is inline)
    pending_removed_.clear();
    // altitude PR4: creatures that fell in rules this step (EncounterState::landed): now at the ground; AltitudeChanged
    // {a = 0, b = kAltFall} after the step's rules events, and Combat::falls() records the distance.
    for (const auto& l : state_.landed) {
        falls_.push_back({l.id, int(l.fell_ft)});
        SimEvent ae;
        ae.kind = SimEvent::Kind::AltitudeChanged;
        ae.actor = l.id;
        ae.tile = pos(l.id);
        ae.rules.a = 0;
        ae.rules.b = kAltFall;
        events_.push_back(ae);
    }
    state_.landed.clear();
    // A flyer a forced move kept aloft (absolute height preserved). After the fall events, and after the tile is the
    // destination, so the event's tile matches. fall_check already ran against the pre-move alt_ft.
    for (const auto& a : forced_alt_) set_altitude(a.id, a.alt_ft, kAltForced);
    // C-T T9 then T7. Carry first, while a kind-5 engulf effect still exists. Kind 2 is placed after
    // that effect has ended (cube death). Kind 5 ends the effect only when a tile within 5 ft exists.
    sync_swallowed();
    place_engulf_escape();
    place_regurgitated();
    if (split < evs.size()) sync_ecs();
    for (auto& sl : slots_)   // gone summons: the entity goes at the end of the step (never mid-step)
        if (sl.gone && reg_->alive(sl.entity)) { reg_->destroy(sl.entity); sl.entity = ecs::kNullEntity; }
    if (options_.equipment) equipment_after_step(ls, evs);
    // The landing of a checked long jump, and only that tile, rolls DC 10 Dexterity (Acrobatics) when
    // it is difficult. A middle tile that the jump continues past never rolls. A stop on a reached tile
    // (the named landing, or an early stop that left the jumper down) does. Open air is not a landing.
    // Normal ground rolls nothing. Replay sets jump_is_landing_ from the same run and runs this call.
    if (q.kind == ActionKind::Move && q.jump_kind == 1 && jump_is_landing_ && to && pos(q.actor) == *to) {
        const bool interrupted = std::any_of(evs.begin(), evs.end(), [&](const rules5e::Event& x) {
            return x.kind == rules5e::EventKind::MoveInterrupted && x.actor == q.actor;
        });
        const int fp = footprint_size(q.actor);
        bool standable = true, difficult = false;
        for (int dy = 0; dy < fp; ++dy)
            for (int dx = 0; dx < fp; ++dx) {
                const Vec2i t{to->x + dx, to->y + dy};
                if (!grid_.walkable(t)) standable = false;
                else if (grid_.difficult(t)) difficult = true;
            }
        if (standable && !state_.zones.empty() && spells_)
            for (const auto& z : state_.zones) {
                const rules5e::SpellDef* d = spells_->find(z.spell_id);
                if (!d || !(d->zone.flags & rules5e::kZoneDifficult)) continue;
                if (std::binary_search(z.excluded.begin(), z.excluded.end(), q.actor)) continue;
                if (zone_holds(z, q.actor, Spot{*to, fp}, false)) difficult = true;
            }
        if (!interrupted && standable && difficult) {
            std::vector<rules5e::Event> lev;
            rules5e::jump_landing(state_, q.actor, lev);
            apply_rules_events(lev);
        }
    }
    // Engine reading: an interruption that leaves a checked long jump over open air falls through
    // step_altitude from the take-off ground. A jump_kind 1 fall that leaves the jumper on open air
    // at altitude 0 closes the leg, so the turn cannot wedge. A middle tile the jump continues
    // across does not fall and does not close the leg. A flyer who is not mid-jump is not this case.
    if (q.kind == ActionKind::Move && q.jump_kind == 1) {
        const bool interrupted = std::any_of(evs.begin(), evs.end(), [&](const rules5e::Event& x) {
            return x.kind == rules5e::EventKind::MoveInterrupted && x.actor == q.actor;
        });
        const auto* jumper = rules5e::find(state_, q.actor);
        const bool down = !jumper || jumper->dead || jumper->hp <= 0 || rules5e::counts_as_incapacitated(*jumper);
        const bool on_air = jumper && jumper->alt_ft <= 0 && grid_.open_air(pos(q.actor));
        // Altitude already ran when a reached landing was settled. An interrupt never moves the
        // jumper, including when the refused tile was the named landing, so the fall is still due.
        if (on_air && interrupted) {
            const int g0 = jump_takeoff_ground_ >= 0 ? jump_takeoff_ground_
                                                     : grid_.footprint_ground_ft(pos(q.actor), footprint_size(q.actor));
            rules5e::ActionRequest fq = q;
            fq.alt_to = 0;
            step_altitude(fq, g0, g0, false);
        }
        if (on_air && (interrupted || down || jump_is_landing_)) {
            state_.budget.jump_leg = 0;
            state_.budget.jump_leg_ft = 0;
            state_.budget.jump_leg_running = false;
            jump_course_.active = false;
        }
    }
    jump_crossing_ = false;
    jump_is_landing_ = false;
    jump_must_land_ = false;
    jump_takeoff_ground_ = -1;
    sync_creature_lights(ls.request);
    dispel_daylight_darkness();
    apply_gust();   // after sync_ecs has committed the step's positions
    step_to_.reset();
    ready_to_.reset();
}

void Combat::push_rules_event(const rules5e::Event& e, const rules5e::LoggedStep* ls) {
    if (e.kind == rules5e::EventKind::TurnStarted) { ++turns_started_; falls_.clear(); }   // falls(): this turn only
    SimEvent se;
    se.kind = SimEvent::Kind::Rules;
    se.rules = e;
    events_.push_back(se);
    if (e.kind == rules5e::EventKind::Summoned && ls) spawn_summon(e, *ls);
    if (e.kind == rules5e::EventKind::SummonEnded)
        for (auto& sl : slots_)
            if (sl.id == e.target && sl.summoned && !sl.gone) {
                sl.last = pos(sl.id);
                sl.gone = true;
                pending_removed_.push_back(e);
            }
}

SimEvent Combat::token_removed(const rules5e::Event& ended) {
    SimEvent se;   // v10: actor = the summon, tile = its last anchor, rules.a = SummonEnded.b (reason)
    se.kind = SimEvent::Kind::TokenRemoved;
    se.actor = ended.target;
    se.tile = pos(ended.target);
    se.rules.a = ended.b;
    return se;
}

void Combat::register_rows(const Slot& sl) {   // the create-time registration loops, for one (summoned) slot
    for (const auto& f : sl.archetype->active)
        if (f.uses > 0)
            rules5e::register_feature(state_, sl.id, f.feature_id, f.uses,
                                      f.recharge == Recharge::ShortRest  ? rules5e::FeatureRecharge::ShortRest
                                      : f.recharge == Recharge::LongRest ? rules5e::FeatureRecharge::LongRest
                                                                         : rules5e::FeatureRecharge::None);
    for (const auto& r : sl.archetype->resources)
        rules5e::register_pool(state_, sl.id, r.pool_id, r.max, r.start,
                               r.recharge == uint8_t(rules5e::FeatureRecharge::ShortRest)  ? rules5e::FeatureRecharge::ShortRest
                               : r.recharge == uint8_t(rules5e::FeatureRecharge::LongRest) ? rules5e::FeatureRecharge::LongRest
                                                                                          : rules5e::FeatureRecharge::None);
    for (const auto& sa : sl.archetype->save_actions) {
        if (sa.usage_kind == 3 && !rules5e::find_pool(state_, sl.id, sa.pool_id))
            rules5e::register_pool(state_, sl.id, sa.pool_id, sa.pool_max, sa.pool_start,
                                   sa.pool_recharge == Recharge::ShortRest  ? rules5e::FeatureRecharge::ShortRest
                                   : sa.pool_recharge == Recharge::LongRest ? rules5e::FeatureRecharge::LongRest
                                                                            : rules5e::FeatureRecharge::None);
        else if (sa.usage_kind == 1 && !sa.recharge_follower)
            rules5e::register_action_use(state_, sl.id, sa.usage_key != 0 ? sa.usage_key : sa.spell_id, false);
        else if (sa.usage_kind == 2)
            rules5e::register_feature(state_, sl.id, sa.spell_id, sa.uses,
                                      sa.recharge == Recharge::ShortRest ? rules5e::FeatureRecharge::ShortRest
                                                                         : rules5e::FeatureRecharge::LongRest);
    }
    for (const auto& tr : sl.archetype->base.triggers)
        if (tr.recharge_min != 0) rules5e::register_action_use(state_, sl.id, tr.id, false);
}

void Combat::spawn_summon(const rules5e::Event& ev, const rules5e::LoggedStep& ls) {
    const auto& q = ls.request;
    const CombatantId id = ev.target;
    std::size_t k = 0;
    while (k < q.summon_ids.size() && q.summon_ids[k] != id) ++k;
    const SummonOptions* opts = content_ ? content_->summon_options(q.spell_id) : nullptr;
    if (k >= q.summon_ids.size() || k >= q.summon_archetypes.size() || k >= q.summon_tiles.size() || !opts ||
        q.summon_archetypes[k] >= opts->archetypes.size())
        return;   // unreachable: do_rules filled the tiles and build_summon resolved the archetype
    const Archetype* a = content_->find(opts->archetypes[q.summon_archetypes[k]]);
    const auto* c = rules5e::find(state_, id);
    if (!a || !c || reg_->find(id)) return;
    const Vec2i at{q.summon_tiles[k].x, q.summon_tiles[k].y};
    const ecs::Entity e = reg_->create(id);
    reg_->emplace(e, Health{c->hp, c->hp_max});
    reg_->emplace(e, Team{c->team});
    reg_->emplace(e, TilePos{at.x, at.y});
    if (a->footprint > 1) reg_->emplace(e, Footprint{uint8_t(a->footprint)});
    reg_->emplace(e, CombatantLink{id});
    Slot sl{id, e, a};
    sl.summoned = true;
    slots_.push_back(sl);
    if (!a->equipment.empty()) equipment_[id] = a->equipment;
    register_rows(slots_.back());
    // TODO(deferred, see Combat::create): a->aura_spell_ids are not attached for a summoned creature (no add_feature_aura here).
    SimEvent se;   // v10: right after its own Summoned; actor = id, tile = anchor, rules.a = footprint side, rules.b = summoner
    se.kind = SimEvent::Kind::TokenSpawned;
    se.actor = id;
    se.tile = at;
    se.rules.a = a->footprint;
    se.rules.b = int32_t(ev.actor);
    events_.push_back(se);
}

bool Combat::ranged_attack_facts(CombatantId actor, uint8_t ai, Spot from, Spot tp, int target_abs_ft, ActionRequest& req,
                                 std::string* error) const {
    const Archetype* arch = attack_archetype(actor);
    if (!arch || ai >= arch->long_range_ft.size()) { if (error) *error = "bad attack"; return false; }
    const int za = abs_height_ft(actor);
    const int d = spot_distance(from, za, tp, target_abs_ft);   // altitude PR3: 3D range
    if (d > reach_tiles(arch->long_range_ft[ai])) { if (error) *error = "target beyond long range"; return false; }
    if (!los_spots(from, za, tp, target_abs_ft)) { if (error) *error = "no line of sight"; return false; }
    req.beyond_normal_range = d > reach_tiles(arch->normal_range_ft[ai]);
    req.ranged_hostile_within_5ft = false;
    for (const auto& sl : slots_) {
        const auto* c = rules5e::find(state_, sl.id);
        if (sl.id == actor || !c || c->dead || !hostile(sl.id, actor) || !rules5e::is_conscious(*c) ||
            rules5e::counts_as_incapacitated(*c) || c->possessing != 0)
            continue;
        if (spot_distance(from, za, spot(sl.id), abs_height_ft(sl.id)) <= 1) req.ranged_hostile_within_5ft = true;
    }
    return true;
}

bool Combat::ranged_disadvantage(CombatantId actor, uint8_t ai, CombatantId target) const {
    ActionRequest q{};
    if (!ranged_attack_facts(actor, ai, spot(actor), spot(target), abs_height_ft(target), q, nullptr)) return false;
    return q.beyond_normal_range || q.ranged_hostile_within_5ft;
}

bool Combat::can_shoot(CombatantId actor, uint8_t ai, CombatantId target) const {
    const auto* a = rules5e::find(state_, actor);
    if (!a || ai >= a->attacks.size() || !a->attacks[ai].ranged || !rules5e::find(state_, target)) return false;
    ActionRequest scratch{};
    return ranged_attack_facts(actor, ai, spot(actor), spot(target), abs_height_ft(target), scratch, nullptr);
}

SubmitResult Combat::finish(rules5e::StepResult sr) {
    SubmitResult r;
    r.status = sr.status;
    if (sr.status == StepStatus::Rejected) {
        r.error = std::string(sr.error);
        if (!state_.pending) { step_to_.reset(); ready_to_.reset(); derived_area_ = false; }   // nothing paused
        return r;
    }
    r.ok = true;
    if (sr.status == StepStatus::NeedsDecision) {   // events are provisional; state is pre-request
        r.needs = std::move(sr.needs);
        // The token never moved. Drop the virtual tile so pos() is the origin while the caller decides.
        legendary_step_from_.reset();
        legendary_step_to_.reset();
        legendary_pos_.reset();
        return r;
    }
    const rules5e::LoggedStep& ls = *sr.logged;
    std::optional<Vec2i> to;
    if (ls.request.kind == ActionKind::Move) to = step_to_;
    if (ls.request.kind == ActionKind::Ready) to = ready_to_;
    if (ls.request.kind == ActionKind::CastSpell && derived_area_) to = aim_to_;   // the aim tile (log_hash folds it)
    if (ls.request.kind == ActionKind::LegendaryAction) to = legendary_log_to_;   // MUST-1: the destination tile
    derived_area_ = false;
    complete(ls, sr.events, to, sr.teardown_begin);
    charge_end(ls, sr.events, to);   // C-CHG trail
    log_.push_back({ls, to});
    r.reactions = std::move(sr.reactions);
    if (light_.d) light_.d->step(*this);   // R-G13: the committed state's light frame
    return r;
}

void Combat::attach_light_driver(LightDriver* d) {
    light_.d = d;
    if (d) d->step(*this);
}

SubmitResult Combat::submit(const Command& cmd) {
    SubmitResult r;
    clear_legendary_move();
    if (state_.pending) { r.error = "a reaction window is waiting for a decision"; r.needs = pending(); return r; }
    if (state_.ended) { r.error = "encounter ended"; return r; }
    if (light_.d && light_.d->halted()) {   // R-G13 §7: never step on a partial halo; re-check once (the streamer may have loaded)
        light_.d->step(*this);
        if (light_.d->halted()) { r.error = light_.d->failed().empty() ? "light halo pending" : "light halo failed"; return r; }
    }
    if (cmd.request.grapple_instead && (cmd.kind != CommandKind::Rules || cmd.request.kind != rules5e::ActionKind::Attack)) {
        r.error = "grapple_instead is only valid on an Attack";   // Tier-A §27: an ignored flag must never reach log_hash 0xE2
        return r;
    }
    install_hooks();
    charge_begin();   // C-CHG: every creature's pose before this step
    // A jump_kind 1 Step is one complete one-tile jump: standable landing, altitude from the
    // take-off, and land-first. It is not a tile of a longer per-step jump. A non-adjacent Step
    // stays refused; the multi-tile form is CommandKind::Jump.
    if (cmd.kind == CommandKind::Step && cmd.request.jump_kind == 1) {
        if (chebyshev(pos(rules5e::turn_body(state_)), cmd.to) != 1) {
            r.error = "step must be to an adjacent tile";
            return r;
        }
        return do_jump(cmd);
    }
    if (cmd.kind == CommandKind::Jump) return do_jump(cmd);
    return cmd.kind == CommandKind::Step ? do_step(cmd.to, cmd.request.squeeze == 1, cmd.request.alt_to, cmd.request.jump_ft,
                                                  cmd.request.jump_kind)
                                         : do_rules(cmd.request, cmd.to, cmd.aim);
}

SubmitResult Combat::decide(const ReactionDecision& d) {
    SubmitResult r;
    const auto nd = pending();
    if (!nd) { r.error = "no pending reaction window"; return r; }
    if (d.window_seq != nd->window_seq) { r.error = "decision for a different window"; r.needs = nd; return r; }
    install_hooks();
    bind_legendary_walk();   // a paused legendary move re-walks the path stored on this Combat
    if (state_.pending) set_step_context(state_.pending->request);
    clear_forced();
    charge_begin();   // C-CHG: the paused step has not moved anyone yet
    r = finish(rules5e::step(state_, rules5e::decision_request(*nd, d)));
    if (r.ok && r.status == StepStatus::Done && jump_course_.active) return resume_jump(std::move(r));
    return r;
}

SubmitResult Combat::settle(const ReactionDeciderFn& decider) {
    SubmitResult r;
    r.ok = true;
    r.status = StepStatus::Done;
    while (auto nd = pending()) {
        ReactionDecision d = decider ? decider(*this, *nd) : ReactionDecision{nd->window_seq, false, 0};
        d.window_seq = nd->window_seq;
        if (d.react && d.option >= nd->options.size()) d.react = false;
        r = decide(d);
        if (!r.ok) return r;
    }
    return r;
}

SubmitResult Combat::do_rules(ActionRequest req, Vec2i to, bool aim) {
    SubmitResult r;
    req.charge_straight_ft = 0;   // C-CHG: derived below for an Attack, never taken from the caller
    derived_area_ = false;
    clear_legendary_move();
    CombatantId actor = rules5e::current_actor(state_);
    // Legendary window: the offered creature, not the creature whose turn just ended. The destination
    // tile is logged for every LegendaryAction (MUST-1). A move is one request. With alt_to 0 the path
    // is path_for to `to`, and each tile is checked for opportunity attacks and zones. An interrupt
    // stops on the last tile kept; replay re-derives the path from the logged destination. With alt_to
    // set, the destination is the creature's own tile and the change is the Step vertical resolution.
    if (req.kind == ActionKind::LegendaryAction) {
        const auto& w = state_.legendary_window;
        if (w.x == 0) { r.error = "no legendary window"; return r; }
        if (req.actor != w.candidate) { r.error = "not the creature offered a legendary action"; return r; }
        const auto* me = rules5e::find(state_, req.actor);
        if (!me) { r.error = "bad combatant"; return r; }
        legendary_log_to_ = to;
        if (req.feature_id != 0) {
            if (req.feature_id > me->legendary.size()) { r.error = "bad legendary option"; return r; }
            const auto& opt = me->legendary[std::size_t(req.feature_id - 1)];
            const bool flight = opt.then_fly_half && req.move_mode != 0;   // Phase 1.2b: opt-in, move_mode 1
            if (req.alt_to != 0 && opt.use != rules5e::LegendaryUse::Move && !flight) {
                r.error = "alt_to: legendary move only";
                return r;
            }
            if (opt.use == rules5e::LegendaryUse::Attack) {
                req.attack_index = opt.attack_index;
                if (req.attack_index >= me->attacks.size() || !rules5e::find(state_, req.target)) {
                    r.error = "bad attack";
                    return r;
                }
                const int d = distance_tiles(req.actor, req.target);
                if (me->attacks[req.attack_index].ranged) {
                    if (!ranged_attack_facts(req.actor, req.attack_index, spot(req.actor), spot(req.target),
                                             abs_height_ft(req.target), req, &r.error))
                        return r;
                } else if (d > reach_tiles(me->attacks[req.attack_index].reach_or_range_ft)) {
                    r.error = "target out of reach";
                    return r;
                }
                req.target_within_5ft = d <= 1;
                req.ally_near_target = ally_near(req.actor, spot(req.target));
            } else if (opt.use == rules5e::LegendaryUse::Move) {
                const Vec2i from = pos(req.actor);
                if (req.alt_to != 0) {
                    // Vertical fly (or the same climb / burrow / water branch a Step alt_to would take).
                    // Not the current turn's movement budget: mode_speed is the mode's full modified
                    // speed, which is what move_allowance equals at the start of this creature's turn.
                    if (to != from) { r.error = "alt_to: a vertical move is a Step to the mover's own tile"; return r; }
                    VerticalAlt v;
                    if (auto err = resolve_vertical(req.actor, from, req.alt_to, v); !err.empty()) {
                        r.error = std::move(err);
                        return r;
                    }
                    // Cap is the lesser of the two. The errors stay distinct so a mode-speed miss
                    // and an allowance miss are not the same string.
                    const int mode_cap = rules5e::mode_speed(state_, *me, v.mode);
                    if (mode_cap < 0 || v.cost > mode_cap) { r.error = "not enough movement"; return r; }
                    int allow = rules5e::modified_speed(state_, *me);
                    if (opt.half_speed) allow /= 2;
                    if (v.cost <= 0 || v.cost > allow) { r.error = "legendary move exceeds speed"; return r; }
                    req.move_ft = int16_t(v.cost);
                    req.move_tiles = 0;
                    req.move_mode = v.mode;
                    req.alt_to = v.alt_to;
                    req.leaves_reach = leaves_reach(req.actor, from, from, v.alt_to);
                    legendary_mover_ = req.actor;
                    legendary_to_ = from;
                    legendary_log_to_ = from;
                    legendary_origin_ = from;
                    legendary_alt_ = v.alt_to;
                    set_step_context(req);
                    clear_forced();
                    return finish(rules5e::step(state_, req));
                }
                const int fp = footprint_size(req.actor);
                if (to == from || !grid_.footprint_walkable(to, fp)) { r.error = "bad legendary move destination"; return r; }
                if (const rules5e::CombatantId src = rules5e::condition_source(state_, req.actor, rules5e::Condition::Frightened)) {
                    const Spot ss = spot(src);
                    if (rect_distance(to, fp, ss.p, ss.n) < rect_distance(from, fp, ss.p, ss.n)) {
                        r.error = "frightened: cannot move closer to the source";
                        return r;
                    }
                }
                const auto path = path_for(req.actor, from, {to}, fp);
                if (path.empty() || path.back() != to) { r.error = "legendary move destination unreachable"; return r; }
                int cost = 0;
                Vec2i prev = from;
                bool leave = false;
                for (Vec2i p : path) {
                    cost += step_cost_ft(req.actor, prev, p);
                    if (!opt.no_opportunity_attacks && leaves_reach(req.actor, prev, p)) leave = true;
                    prev = p;
                }
                int allow = rules5e::modified_speed(state_, *me);
                if (opt.half_speed) allow /= 2;
                if (cost <= 0 || cost > allow) { r.error = "legendary move exceeds speed"; return r; }
                req.move_ft = int16_t(cost);
                req.move_tiles = uint8_t(std::min<std::size_t>(path.size(), 255));
                req.leaves_reach = leave;
                legendary_path_ = path;
                legendary_origin_ = from;
                legendary_stop_ = from;
                legendary_mover_ = req.actor;
                legendary_to_ = to;
                legendary_log_to_ = to;
                bind_legendary_walk();
            } else if (opt.use == rules5e::LegendaryUse::Action || opt.use == rules5e::LegendaryUse::Effect ||
                       opt.use == rules5e::LegendaryUse::Spell) {
                const rules5e::SpellDef* d = spells_ ? spells_->find(opt.ref_id) : nullptr;
                if (d && d->within_ft > 0) {
                    if (req.target != 0 || !req.targets.empty()) {
                        r.error = "within_ft derives its targets; name exclusions in zone_excluded";
                        return r;
                    }
                    std::string err;
                    req.targets = within_targets(req.actor, int(d->within_ft), &err);
                    if (req.targets.empty()) { r.error = err.empty() ? "no creature within range" : err; return r; }
                    req.target = req.targets[0];
                } else if (d && d->area != rules5e::AreaShape::None && req.targets.empty()) {
                    std::string err;
                    req.targets = area_targets(req.actor, *d, to, &err);
                    if (!err.empty()) { r.error = err; return r; }
                    if (!req.targets.empty()) req.target = req.targets[0];
                }
                if (req.target != 0) req.target_within_5ft = distance_tiles(req.actor, req.target) <= 1;
                if (flight)
                    if (auto err = plan_legendary_flight(req, to); !err.empty()) { r.error = std::move(err); return r; }
            }
        }
        set_step_context(req);
        clear_forced();
        return finish(rules5e::step(state_, req));
    }
    // SRD: concentration may be ended at any time, no action required. Same rules admission as Heal
    // and AbilityCheck. This is the one sim forward of an off-turn request; Heal stays on the turn gate.
    if (req.kind == ActionKind::EndConcentration) {
        step_to_.reset();
        return finish(rules5e::step(state_, req));
    }
    // On the possessor's turn the body's requests are the turn. EndTurn and Revert stay the ghost's.
    if (const auto* slot_c = rules5e::find(state_, actor); slot_c && slot_c->possessing != 0 &&
        req.kind != ActionKind::EndTurn && req.kind != ActionKind::Revert)
        actor = slot_c->possessing;
    if (const auto* slot_c = rules5e::find(state_, rules5e::current_actor(state_));
        slot_c && slot_c->possessed_by != 0 && req.kind != ActionKind::EndTurn) {
        r.error = "possessed: no control of its body";
        return r;
    }
    if (req.actor != actor) { r.error = "not this combatant's turn"; return r; }
    if (req.kind == ActionKind::Move) { r.error = "use Step commands for movement (sim paths the grid)"; return r; }
    // SRD (feat/size-space): a creature can't willingly end its move in another creature's space. The turn may not end
    // while it overlaps one it may not stop in, unless no step out is possible (then it stays: unwilling).
    // B8: a Deadly Leap landing does not grant a lasting exception. B9: Air/Water Form may keep a hostile's space.
    // A checked jump that is still open over open air is not a place the jumper can act or end the turn.
    // A flyer at altitude 0, and a jumper whose jump has already closed (they fell), are not this case.
    if (jump_open_over_air(actor)) {
        r.error = req.kind == ActionKind::EndTurn ? "landing tile is not standable"
                                                  : "cannot act while jumping over open air";
        return r;
    }
    if (req.kind == ActionKind::EndTurn && forbids_stop(actor, pos(actor), footprint_size(actor))) {
        const Vec2i p = pos(actor);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                StepPlan sp;
                if ((dx || dy) && !plan_step(actor, {p.x + dx, p.y + dy}, sp) &&
                    step_mode(actor, p, {p.x + dx, p.y + dy}, sp.cost, sp.n) < 0xFE) {
                    r.error = "cannot end movement in another creature's space";
                    return r;
                }
            }
    }
    if (req.kind == ActionKind::OpportunityAttack) { r.error = "opportunity attacks come from reaction windows"; return r; }
    if (req.kind == ActionKind::ReactionDecision) { r.error = "use decide() for reaction decisions"; return r; }
    if (req.kind == ActionKind::GazeResponse) {   // Petrifying Gaze (7.2p): gaze_seen is a sim fact, never caller input
        req.gaze_seen = gaze_seen(actor);
        step_to_.reset();
        return finish(rules5e::step(state_, req));
    }
    if (req.kind == ActionKind::UseFeature) {   // parameters come from content, not the caller
        const ActiveFeature* f = find_active(archetype(actor), req.feature_id);
        if (!f) { r.error = "no such active feature"; return r; }
        if (f->kind == "ignited_illumination") {
            const auto* k = rules5e::find(state_, actor);
            if (k && rules5e::is_incapacitated(*k)) { r.error = "incapacitated"; return r; }
        }
        if (feature_uses_left(actor, req.feature_id) == 0) { r.error = "feature has no uses left"; return r; }
        req.as_bonus_action = f->cost == FeatureCost::BonusAction;   // rules read FeatureSpec::cost when a spec exists
        req.heal_dice = f->heal;   // zero unless the hook set a heal
    }
    if (req.kind == ActionKind::Attack && req.special != 0 && req.special != 6) {   // 6 (attack a web) takes the weapon facts below   // R-G8 grapple / shove / escape: a creature within 5 ft
        if (req.special != 4 || req.target != 0) {
            if (!rules5e::find(state_, req.target)) { r.error = "bad target"; return r; }
            req.target_within_5ft = distance_tiles(actor, req.target) <= 1;
            if (!req.target_within_5ft && req.special != 4) { r.error = "target not within 5 ft"; return r; }
        }
    } else if (req.kind == ActionKind::Attack) {
        const auto* a = rules5e::find(state_, actor);
        if (!a || req.attack_index >= a->attacks.size() || !rules5e::find(state_, req.target)) {
            r.error = "bad attack";
            return r;
        }
        const int d = distance_tiles(actor, req.target);
        if (a->attacks[req.attack_index].ranged) {
            if (!ranged_attack_facts(actor, req.attack_index, spot(actor), spot(req.target), abs_height_ft(req.target), req, &r.error)) return r;
        } else if (d > reach_tiles(a->attacks[req.attack_index].reach_or_range_ft)) {
            r.error = "target out of reach";
            return r;
        }
        req.target_within_5ft = d <= 1;
        req.ally_near_target = ally_near(actor, spot(req.target));
    }
    req.charge_straight_ft = charge_for_request(req);   // C-CHG: sim-derived, never the caller's (0 off an Attack)
    if (req.kind == ActionKind::CastSpell) {
        if (!spells_ || !spells_->find(req.spell_id)) { r.error = "unknown spell"; return r; }
        // B8: every named creature must already stand in the leaper's space. The jump step landed there.
        // Rules still checks the jump distance and does not see tiles.
        if (const auto* ldef = spells_->find(req.spell_id); ldef->requires_jumped_ft > 0 && !req.sustain) {
            std::vector<rules5e::CombatantId> ids = req.targets;
            if (ids.empty() && req.target != 0) ids.push_back(req.target);
            if (ids.empty()) { r.error = "target required"; return r; }
            for (rules5e::CombatantId id : ids) {
                if (id == actor) { r.error = "bad target"; return r; }
                if (!spell_in_reach(*ldef, actor, id)) { r.error = "target is not in the landing space"; return r; }
            }
        }
        // B10 / B11: every named creature must already stand in the elemental's space. An empty list is an empty space.
        if (const auto* wdef = spells_->find(req.spell_id); rules5e::is_space_save(*wdef) && !req.sustain) {
            std::vector<rules5e::CombatantId> ids = req.targets;
            if (ids.empty() && req.target != 0) ids.push_back(req.target);
            for (rules5e::CombatantId id : ids) {
                if (id == actor) { r.error = "bad target"; return r; }
                if (!spell_in_reach(*wdef, actor, id)) { r.error = "target is not in the elemental's space"; return r; }
            }
        }
        // EC spider follow-up: a non-spell ranged attack_effect (Web) gets the ranged attack facts (beyond its normal range,
        // a hostile within 5 ft); spells are unchanged (rules ignores the facts for them).
        if (const auto* adef = spells_->find(req.spell_id); adef->kind == rules5e::SpellEffectKind::SpellAttack && !adef->is_spell &&
                                                           !adef->melee && rules5e::find(state_, req.target)) {
            const Spot from = spot(actor);
            req.beyond_normal_range = distance_tiles(actor, req.target) > reach_tiles(adef->range_ft);
            req.ranged_hostile_within_5ft = false;
            for (const auto& sl : slots_) {
                const auto* c = rules5e::find(state_, sl.id);
                if (sl.id == actor || !c || c->dead || !hostile(sl.id, actor) || !rules5e::is_conscious(*c) ||
                    rules5e::counts_as_incapacitated(*c) || c->possessing != 0) continue;
                if (spot_distance(from, abs_height_ft(actor), spot(sl.id), abs_height_ft(sl.id)) <= 1) req.ranged_hostile_within_5ft = true;
            }
        }
        // R-G12 summons (§3.0 / §3.1): ids come from rules' counter; sim refuses an exhausted id space or ids another system
        // already took in the registry, then validates caller tiles or fills them deterministically (logged, 0xBC).
        if (const auto* sdef = spells_->find(req.spell_id); sdef->kind == rules5e::SpellEffectKind::Summon && !req.summon_archetypes.empty()) {
            if (summon_ids_exhausted_) { r.error = "summon id space exhausted"; return r; }
            CombatantId top = 0;
            for (const auto& k : state_.combatants) top = std::max(top, k.id);
            const uint64_t base = std::max<uint64_t>(state_.next_summon_id, uint64_t(top) + 1);
            if (base + req.summon_archetypes.size() - 1 > UINT32_MAX) { r.error = "summon id space exhausted"; return r; }
            for (std::size_t k = 0; k < req.summon_archetypes.size(); ++k)
                if (reg_->find(CombatantId(base + k))) { r.error = "summon id already taken in the registry"; return r; }
            const SummonOptions* o = content_ ? content_->summon_options(sdef->id) : nullptr;
            bool known = o != nullptr;
            for (uint8_t k : req.summon_archetypes) known = known && k < o->archetypes.size() && content_->find(o->archetypes[k]);
            if (known) {   // otherwise rules refuses (summon not available)
                std::string err;
                const auto tiles = summon_tiles_for(actor, *sdef, req.summon_archetypes, &err);
                if (req.summon_tiles.empty()) {
                    if (tiles.empty()) { r.error = err; return r; }
                    for (Vec2i t : tiles) req.summon_tiles.push_back({t.x, t.y});
                } else if (req.summon_tiles.size() == req.summon_archetypes.size()) {
                    std::vector<Spot> placed;
                    for (std::size_t k = 0; k < req.summon_tiles.size(); ++k) {
                        const Spot sp{{req.summon_tiles[k].x, req.summon_tiles[k].y}, content_->find(o->archetypes[req.summon_archetypes[k]])->footprint};
                        if (!summon_spot_ok(actor, *sdef, sp, placed)) { r.error = "summon_tiles: illegal tile"; return r; }
                        placed.push_back(sp);
                    }
                }
            }
        }
        // R-G9 teleport (Misty Step): the caller's destination, re-validated here; sim fills teleport_feet. The request's
        // teleport_feet is sim's to set (a caller value is ignored), so a logged request always carries the derived distance.
        if (const auto* tdef = spells_->find(req.spell_id); tdef->kind == rules5e::SpellEffectKind::Teleport && !req.sustain) {
            if (!req.has_teleport_dest) { r.error = "teleport: needs a destination (has_teleport_dest)"; return r; }
            const Vec2i dest{req.teleport_x, req.teleport_y};
            if (!teleport_dest_ok(actor, *tdef, dest)) { r.error = "teleport: illegal destination"; return r; }
            const Vec2i from = pos(actor);
            req.teleport_feet = uint16_t(kFeetPerTile * std::max(std::abs(dest.x - from.x), std::abs(dest.y - from.y)));
        }
        // R-G11 zones: sim owns the anchor tile (re-validated against legal_zone_tiles), the zone move's distance and the
        // membership changes it causes; membership fields are sim-derived, so caller values are overwritten.
        req.zones_entered.clear(); req.zones_left.clear(); req.zones_within.clear(); req.zone_changes.clear();
        req.zone_move_ft = 0;
        if (const auto* zdef = spells_->find(req.spell_id); zdef->kind == rules5e::SpellEffectKind::Zone) {
            if (req.has_zone_end || req.zone_ring || req.zone_side != 0) { r.error = "zone: walls and rings are not supported by sim yet"; return r; }
            req.zone_dir_x = 0; req.zone_dir_y = 0;
            auto fill_blast_dir = [&](std::string& err) -> bool {
                if (!req.has_zone_dest) { err = "zone: a blast line needs a direction"; return false; }
                int dir_x = 0, dir_y = 0;
                if (!blast_line_aim(actor, {req.zone_x, req.zone_y}, dir_x, dir_y, &err)) return false;
                req.zone_dir_x = dir_x;
                req.zone_dir_y = dir_y;
                return true;
            };
            if (zdef->zone.footprint_fixed && (req.has_zone_dest || req.zone_move != 0)) {
                r.error = "footprint zone has no destination";
                return r;
            }
            if (req.zone_move != 0) {
                const rules5e::ActiveZone* z = rules5e::find_zone(state_, req.zone_move);
                if (rules5e::zone_blast_line(zdef->zone)) {
                    if (!z || z->owner != actor) { r.error = "zone_move: not a zone of this spell of yours"; return r; }
                    std::string err;
                    if (!fill_blast_dir(err)) { r.error = err; return r; }
                } else {
                    if (!z || !z->has_anchor_tile) { r.error = "zone_move: no such point zone"; return r; }
                    if (req.has_zone_dest) {
                        const Vec2i dest{req.zone_x, req.zone_y};
                        const auto ok = legal_zone_tiles(actor, *zdef, req.zone_move);
                        if (std::find(ok.begin(), ok.end(), dest) == ok.end()) { r.error = "zone_move: illegal destination"; return r; }
                        req.zone_move_ft = uint16_t(kFeetPerTile * std::max(std::abs(dest.x - z->anchor_x), std::abs(dest.y - z->anchor_y)));
                        req.zone_changes = zone_changes_for(actor, spot(actor), spot(actor), req.zone_move, &dest);
                    }
                }
            } else if (rules5e::zone_blast_line(zdef->zone) && !req.sustain) {
                std::string err;
                if (!fill_blast_dir(err)) { r.error = err; return r; }
            } else if (zdef->zone.anchor == rules5e::ZoneAnchor::Point && !req.sustain && !zdef->zone.footprint_fixed) {
                if (!req.has_zone_dest) { r.error = "zone: a point zone needs a destination (has_zone_dest)"; return r; }
                const auto ok = legal_zone_tiles(actor, *zdef);
                if (std::find(ok.begin(), ok.end(), Vec2i{req.zone_x, req.zone_y}) == ok.end()) { r.error = "zone: illegal destination"; return r; }
            }
        }
        if (req.sustain && (aim || !req.targets.empty())) {   // R-G15 Heat Metal again: one creature, the request's target
            r.error = "sustain takes a single target and no aim";
            return r;
        }
        if (const auto* wft = spells_->find(req.spell_id); wft->within_ft > 0 && !req.sustain) {
            if (aim || req.target != 0 || !req.targets.empty()) {
                r.error = "within_ft derives its targets; name exclusions in zone_excluded";
                return r;
            }
            std::string err;
            req.targets = within_targets(actor, int(wft->within_ft), &err);
            if (req.targets.empty()) { r.error = err.empty() ? "no creature within range" : err; return r; }
            req.target = req.targets[0];
        }
        if (aim) {   // area template: derive the targets from the aim tile (opt-in; an explicit list wins)
            const auto* def = spells_->find(req.spell_id);
            if (def->area == rules5e::AreaShape::None || !req.targets.empty()) { r.error = "aim needs an area spell and no explicit targets"; return r; }
            std::string err;
            rules5e::SpellDef ranged = *def;   // R-G14 Distant Spell: the aim may reach the doubled range (rules #109 formula)
            if ((req.metamagic & rules5e::kMetaDistant) && def->range_ft >= 5)
                ranged.range_ft = uint16_t(def->range_ft == 5 ? 30 : std::min<int>(def->range_ft * 2, 65535));
            req.targets = area_targets(actor, ranged, to, &err);
            if (req.targets.empty()) { r.error = err; return r; }
            req.target = req.targets[0];
            derived_area_ = true;
            aim_to_ = to;
            // 7.2t: an aimed point of origin (not self-centred, not a cone / line from the caster) is the cover origin
            if (def->range_ft != 0 && def->area != rules5e::AreaShape::Cone && def->area != rules5e::AreaShape::Line) {
                req.has_area_origin = true; req.area_x = to.x; req.area_y = to.y;
            }
        }
        // R-G8 Charmed: no harmful spell (attack or save) may include the recorded charmer.
        if (const CombatantId charmer = rules5e::condition_source(state_, actor, rules5e::Condition::Charmed)) {
            const auto* def = spells_->find(req.spell_id);
            // R-G15: the HP pool (Sleep), delayed and sustained damage (Acid Arrow, Heat Metal and sustaining it) are harmful too.
            const auto k = def->kind;
            const bool harmful = k == rules5e::SpellEffectKind::SpellAttack || k == rules5e::SpellEffectKind::Save ||
                                 k == rules5e::SpellEffectKind::HpPool || k == rules5e::SpellEffectKind::DelayedDamage ||
                                 k == rules5e::SpellEffectKind::SustainedDamage;
            bool hits = req.target == charmer;
            for (CombatantId id : req.targets) hits = hits || id == charmer;
            if (harmful && hits) { r.error = "charmed: cannot target the charmer with a harmful spell"; derived_area_ = false; return r; }
        }
        // B10: an empty Whirlwind names nobody. There is no first target to check.
        const bool whirl_empty = rules5e::is_space_save(*spells_->find(req.spell_id)) && req.targets.empty() && req.target == 0;
        const CombatantId first = !req.targets.empty() ? req.targets[0] : req.target;
        if (!whirl_empty && !rules5e::find(state_, first)) { r.error = "bad target"; return r; }
        // R-G15 Revivify: a dead creature does not block its tiles, so another may stand there now; it cannot come back
        // into an occupied space (rules check death and the time window).
        if (!req.sustain && spells_->find(req.spell_id)->kind == rules5e::SpellEffectKind::Revive) {
            const auto taken = occupied_except(first);
            for (Vec2i t : footprint_tiles(first))
                if (std::find(taken.begin(), taken.end(), t) != taken.end()) { r.error = "revive target's space is occupied"; return r; }
        }
        if (!whirl_empty) req.target_within_5ft = distance_tiles(actor, first) <= 1;   // spell attacks: crit vs Paralyzed/Unconscious
    }
    ready_to_.reset();
    if (req.kind == ActionKind::Ready) {
        const auto kind = ReadyTriggerKind(req.trigger_id >> 8);
        const int tiles = int(req.trigger_id & 0xFF);
        if ((kind != ReadyTriggerKind::TargetWithin && kind != ReadyTriggerKind::HostileWithin) || tiles < 1 ||
            (req.trigger_id >> 16) != 0) {
            r.error = "bad ready trigger";
            return r;
        }
        const auto* a = rules5e::find(state_, actor);
        if (req.ready_kind == ActionKind::Attack) {
            const auto* t = rules5e::find(state_, req.target);
            if (!t || req.attack_index >= a->attacks.size() || !hostile(actor, req.target)) { r.error = "bad readied attack"; return r; }
            if (kind == ReadyTriggerKind::HostileWithin) { r.error = "a readied attack needs a TargetWithin trigger"; return r; }
            const auto& at = a->attacks[req.attack_index];
            const Archetype* arch = attack_archetype(actor);
            if (at.ranged) {
                if (tiles > reach_tiles(arch->long_range_ft[req.attack_index])) { r.error = "trigger beyond long range"; return r; }
                req.beyond_normal_range = tiles > reach_tiles(arch->normal_range_ft[req.attack_index]);
                req.ranged_hostile_within_5ft = false;   // re-evaluated when it fires (hooks.refresh_ready)
                req.target_within_5ft = tiles <= 1;
            } else {
                if (tiles > reach_tiles(at.reach_or_range_ft)) { r.error = "trigger beyond reach"; return r; }
                req.target_within_5ft = tiles <= 1;
            }
        } else if (req.ready_kind == ActionKind::Move) {
            const Vec2i from = pos(actor);
            const int fp = footprint_size(actor);
            if (!grid_.footprint_walkable(to, fp) || to == from) { r.error = "bad readied move destination"; return r; }
            const auto path = path_for(actor, from, {to}, fp);
            if (path.empty()) { r.error = "readied move destination unreachable"; return r; }
            int cost = 0;
            Vec2i prev = from;
            for (Vec2i p : path) { cost += step_cost_ft(actor, prev, p); prev = p; }
            if (cost > rules5e::modified_speed(state_, *a)) { r.error = "readied move longer than speed"; return r; }   // 7.2u: effective speed
            req.move_ft = int16_t(cost);
            req.move_tiles = uint8_t(std::min<std::size_t>(path.size(), 255));   // path length (rules counts it only when it fires on the readier's own turn)
            req.leaves_reach = true;   // rules polls; sim's in_range decides who is actually left
            ready_to_ = to;
        } else {
            r.error = "only Attack or Move can be readied";
            return r;
        }
    }
    // EQUIPMENT.md 4.2: PickUp / HandOver reach is the sim's fact (the caller's value is replaced; logged with the request).
    if (req.kind == ActionKind::UseObject && options_.equipment &&
        (req.equip_op == uint8_t(rules5e::EquipOp::PickUp) || req.equip_op == uint8_t(rules5e::EquipOp::HandOver))) {
        req.equip_in_reach = false;
        if (req.equip_op == uint8_t(rules5e::EquipOp::PickUp)) {
            // Not a ground item: reach is moot; rules refuses it as "equip: unknown ground item" (ground_item_def).
            req.equip_in_reach = true;
            for (const auto& g : state_.ground_items)
                if (g.item.instance == req.equip_item) req.equip_in_reach = within_5ft(actor, {g.x, g.y});
        } else if (rules5e::find(state_, req.equip_to) && req.equip_to != actor) {
            const Spot rs = spot(req.equip_to);
            const Spot as = spot(actor);
            req.equip_in_reach = rect_distance(as.p, as.n, rs.p, rs.n) <= 1;
        }
    }
    step_to_.reset();
    set_step_context(req);
    clear_forced();
    return finish(rules5e::step(state_, req));
}

// Phase 1.2b (CONTENT_CONVENTIONS §57): Wing Attack's optional "fly up to half its flying speed". One request: the
// horizontal leg is the ordinary legendary path to `to` at the current height (per-tile opportunity attacks and
// zones, as a legendary walk), then `alt_to` on the tile reached is #521's vertical resolution (resolve_vertical,
// AltitudeChanged kAltMove). The budget is half the FLY speed (mode_speed(1) / 2), never the walk-derived allowance.
// Logged as move_ft (total), move_mode 1 (0xC3) and alt_to (0xD7): no new field, tag or kind.
std::string Combat::plan_legendary_flight(rules5e::ActionRequest& req, Vec2i to) {
    const auto* me = rules5e::find(state_, req.actor);
    if (!me) return "bad combatant";
    if (req.move_mode != 1) return "bad move_mode";
    if (!caps_of(req.actor).fly) return "no such speed";
    if (me->has(rules5e::Condition::Prone)) return "cannot fly while prone";
    const Vec2i from = pos(req.actor);
    const int fp = footprint_size(req.actor);
    if (to == from && req.alt_to == 0) return "legendary flight: no movement";
    std::vector<Vec2i> path;
    int cost = 0;
    bool leave = false;
    if (to != from) {
        if (const rules5e::CombatantId src = rules5e::condition_source(state_, req.actor, rules5e::Condition::Frightened)) {
            const Spot ss = spot(src);
            if (rect_distance(to, fp, ss.p, ss.n) < rect_distance(from, fp, ss.p, ss.n))
                return "frightened: cannot move closer to the source";
        }
        path = path_for(req.actor, from, {to}, fp);
        if (path.empty() || path.back() != to) return "legendary move destination unreachable";
        Vec2i prev = from;
        for (Vec2i p : path) {
            cost += step_cost_ft(req.actor, prev, p);
            if (leaves_reach(req.actor, prev, p)) leave = true;
            prev = p;
        }
    }
    int16_t alt = 0;
    if (req.alt_to != 0) {
        // The vertical change is measured from the altitude the horizontal leg leaves the creature at: an airborne
        // step re-bases alt_ft to the destination ground (step_altitude), so a rise or a drop is checked against that
        // ground and not against the origin's. A flyer never ends below the ground it flew to.
        const int after = alt_after_leg(req.actor, from, to);
        if (after + int(req.alt_to) < 0) return "alt_to: cannot go below the ground";
        VerticalAlt v;
        if (auto err = resolve_vertical(req.actor, to, req.alt_to, v, after); !err.empty()) return err;
        if (v.mode != 1) return "legendary flight: fly only";
        alt = v.alt_to;
        cost += v.cost;
    }
    const int fly = rules5e::mode_speed(state_, *me, 1);
    if (fly < 0 || cost > fly) return "not enough movement";
    if (cost <= 0 || cost > fly / 2) return "legendary flight exceeds half its flying speed";
    req.move_ft = int16_t(cost);
    req.move_tiles = uint8_t(std::min<std::size_t>(path.size(), 255));
    req.move_mode = 1;
    req.alt_to = alt;
    req.leaves_reach = leave;
    legendary_path_ = std::move(path);
    legendary_origin_ = from;
    legendary_stop_ = from;
    legendary_mover_ = req.actor;
    legendary_to_ = to;
    legendary_log_to_ = to;
    legendary_fly_alt_ = alt;
    legendary_flight_ = true;
    bind_legendary_walk();
    return {};
}

// The alt_ft a creature has after its horizontal leg from `from` to `to`, as step_altitude will leave it (an airborne
// step keeps its absolute height, never below the new ground; a ledge drop keeps a flyer in the air). Phase 1.2b.
int Combat::alt_after_leg(CombatantId id, Vec2i from, Vec2i to) const {
    const auto* c = rules5e::find(state_, id);
    if (!c) return 0;
    const int alt0 = c->alt_ft;
    if (from == to || !grid_.has_ground()) return alt0;
    const int fp = footprint_size(id);
    const int g0 = grid_.footprint_ground_ft(from, fp), g1 = grid_.footprint_ground_ft(to, fp);
    if (airborne(id)) return std::max(0, abs_height_ft(id) - g1);
    if (alt0 != 0) return alt0;
    const int drop = g0 - g1;
    return drop > kWalkableStepFt && caps_of(id).fly && !c->has(rules5e::Condition::Prone) ? drop : 0;
}

std::string Combat::resolve_vertical(CombatantId id, Vec2i at, int16_t requested, VerticalAlt& out,
                                      std::optional<int> cur_alt_ft) const {
    if (requested % kFeetPerTile != 0) return "alt_to: multiple of 5 ft";
    const auto* me = rules5e::find(state_, id);
    if (!me) return "no mover";
    const MoveCaps caps = caps_of(id);
    const bool prone = me->has(rules5e::Condition::Prone);
    const int cur = cur_alt_ft ? *cur_alt_ft : int(me->alt_ft);
    int target = cur + int(requested);
    uint8_t mode = 0;
    int mult = 1;
    // A climb down stops at the ground, the way a swim descent stops at the water's bottom. Flyers are not clamped.
    const int fp = footprint_size(id);
    if (cur > 0 && target < 0 && on_climb_wall(at, fp) && !(caps.fly && !prone)) target = 0;
    if (target > 0 || (target >= 0 && cur > 0)) {   // in the air (or on a wall): flight, else a climbable wall
        if (caps.fly && !prone) mode = 1;
        else if (on_climb_wall(at, fp)) { mode = caps.climb ? 3 : 0; mult = caps.climb ? 1 : 2; }
        else return prone && caps.fly ? "cannot fly while prone" : "alt_to: needs flight or climbable terrain";
    } else if (caps.burrow && !grid_.water(at)) {   // feat/rules-burrow-speed: down into (or up out of) the ground
        if (!grid_.walkable(at)) return "alt_to: cannot burrow here";
        mode = 4;
    } else {   // below the surface: water only, down to its depth
        const int depth = grid_.water_depth_ft(at);
        if (!grid_.water(at) || depth == 0) return "alt_to: cannot go below the ground";
        target = std::max(target, -depth);
        mode = caps.swim ? 2 : 0;
        mult = caps.swim ? 1 : 2;
    }
    if (target == cur) return "alt_to: no altitude change";
    out.mode = mode;
    out.alt_to = int16_t(target - cur);
    out.cost = (target > cur ? target - cur : cur - target) * mult;
    return {};
}

SubmitResult Combat::do_step(Vec2i to, bool allow_squeeze, int16_t alt_to, uint16_t jump_ft, uint8_t jump_kind) {
    SubmitResult r;
    const CombatantId mover = rules5e::turn_body(state_);
    if (const auto* slot_c = rules5e::find(state_, rules5e::current_actor(state_));
        slot_c && slot_c->possessed_by != 0) {
        r.error = "possessed: no control of its body";
        return r;
    }
    if (state_.budget.gaze_pending) { r.error = "gaze pending: answer with GazeResponse first"; return r; }
    if (state_.budget.appearance_pending) { r.error = "appearance pending: answer with AppearanceResponse first"; return r; }
    // A jump that is open over open air can only be continued (another long-jump step). A walk,
    // a high jump, or a vertical move would be the jumper acting. The internal walk of CommandKind::Jump
    // sets jump_continuing_ and is the same continuation.
    if (!jump_continuing_ && jump_kind != 1 && jump_open_over_air(mover)) {
        r.error = "cannot act while jumping over open air";
        return r;
    }
    // C-T T8 / Q-T3. Inside a dead swallower the only move is an exit: one Move of exit_ft, logged `to`
    // an unoccupied tile in the corpse's footprint or within 5 ft (1 tile, 3D). Any other move is refused.
    // E-C1: swallow_container also names a living engulf container. The exit below still requires
    // contain==2, so an engulfed creature is not given a corpse exit. Engulf ends when the cube dies.
    if (const rules5e::CombatantId box = swallow_container(mover)) {
        const rules5e::ActiveSpellEffect* hold = nullptr;
        for (const auto& e : state_.effects) {
            if (e.contain != 2 || e.target != mover || e.contain_exit_ft == 0 || !e.no_condition || e.caster != box) continue;
            const auto* corpse = rules5e::find(state_, e.caster);
            if (corpse && !corpse->dead) continue;
            hold = &e;
            break;
        }
        if (hold) {
            if (alt_to != 0 || jump_ft != 0 || jump_kind != 0) { r.error = "inside a corpse: exit with exit_ft of movement"; return r; }
            const int fp = std::max(1, footprint_size(mover));
            const auto* me = rules5e::find(state_, mover);
            const int alt = me ? int(me->alt_ft) : 0;
            const Spot corpse = spot(box);
            const int zh = abs_height_ft(box);
            const int h = grid_.footprint_ground_ft(to, fp) + alt;
            const bool near = rect_distance(to, fp, h, corpse.p, corpse.n, zh) <= 1;
            if (!near || !grid_.footprint_walkable(to, fp) || !space_free(mover, to)) {
                r.error = "inside a corpse: exit with exit_ft of movement";
                return r;
            }
            if (const rules5e::CombatantId src = rules5e::condition_source(state_, mover, rules5e::Condition::Frightened)) {
                const Spot ss = spot(src);
                if (rect_distance(to, fp, ss.p, ss.n) < rect_distance(pos(mover), fp, ss.p, ss.n)) {
                    r.error = "frightened: cannot move closer to the source";
                    return r;
                }
            }
            ActionRequest mv{mover, ActionKind::Move};
            mv.move_ft = int16_t(hold->contain_exit_ft);
            mv.move_tiles = uint8_t(std::min(255, rect_distance(pos(mover), fp, to, fp)));
            mv.leaves_reach = leaves_reach(mover, pos(mover), to);
            if (!state_.zones.empty()) {
                zone_lists(mover, spot(mover), Spot{to, fp}, mv);
                mv.zone_changes = zone_changes_for(mover, spot(mover), Spot{to, fp});
            }
            step_to_ = to;
            set_step_context(mv);
            clear_forced();
            return finish(rules5e::step(state_, mv));
        }
    }
    const Vec2i from = pos(mover);
    if (jump_kind > 2) { r.error = "bad jump_kind"; return r; }
    if (jump_kind != 0 && alt_to != 0) { r.error = "jump does not change altitude"; return r; }
    if (jump_kind == 2) {   // high jump: spend the feet, stay on the tile, write no altitude
        if (to != from) { r.error = "high jump stays on its tile"; return r; }
        const auto* me = rules5e::find(state_, mover);
        if (!me) { r.error = "no mover"; return r; }
        if (me->alt_ft != 0) { r.error = "jump: on foot only"; return r; }
        ActionRequest mv{mover, ActionKind::Move};
        mv.move_ft = int16_t(jump_ft);
        mv.move_tiles = 0;
        mv.move_mode = 0;
        mv.jump_ft = jump_ft;
        mv.jump_kind = 2;
        step_to_.reset();   // no TileMoved: the hop is the Moved flag, not a tile change
        set_step_context(mv);
        clear_forced();
        return finish(rules5e::step(state_, mv));
    }
    if (alt_to != 0) {   // altitude PR2: vertical movement in place (5 ft per 5 ft from the shared budget)
        if (to != from) { r.error = "alt_to: a vertical move is a Step to the mover's own tile"; return r; }
        VerticalAlt v;
        if (auto err = resolve_vertical(mover, from, alt_to, v); !err.empty()) { r.error = std::move(err); return r; }
        const auto* me = rules5e::find(state_, mover);
        if (!me) { r.error = "no mover"; return r; }
        const int allow = rules5e::move_allowance(state_, *me, v.mode);
        if (allow < 0 || v.cost > allow) { r.error = "not enough movement"; return r; }
        ActionRequest mv{mover, ActionKind::Move};
        mv.move_ft = int16_t(v.cost);
        mv.move_tiles = 0;
        mv.move_mode = v.mode;
        mv.alt_to = v.alt_to;
        mv.leaves_reach = leaves_reach(mover, from, from, v.alt_to);   // altitude PR3: rising / sinking out of reach
        step_to_ = from;
        set_step_context(mv);
        clear_forced();
        return finish(rules5e::step(state_, mv));
    }
    const bool long_jump = jump_kind == 1;
    if (long_jump && jump_ft == 0) jump_ft = kFeetPerTile;   // one tile cleared
    // jump_kind 0 with jump_ft is the Deadly Leap landing exception. A checked jump uses may_pass.
    const bool leap_land = jump_kind == 0 && jump_ft != 0;
    StepPlan plan;
    if (auto e = plan_step(mover, to, plan, allow_squeeze, leap_land, long_jump)) { r.error = *e; return r; }
    const int fp = plan.n;
    // R-G8 Frightened: no step that ends closer to the recorded source of the fear.
    if (const CombatantId src = rules5e::condition_source(state_, mover, rules5e::Condition::Frightened)) {
        const Spot ss = spot(src);
        if (rect_distance(to, fp, ss.p, ss.n) < rect_distance(from, fp, ss.p, ss.n)) { r.error = "frightened: cannot move closer to the source"; return r; }
    }
    int cost = plan.cost;   // R-G11 zone overlays, another creature's space, squeezing, terrain (feat/move-modes)
    uint8_t mode = 0;
    if (long_jump) {
        const auto* me = rules5e::find(state_, mover);
        if (!me) { r.error = "no mover"; return r; }
        if (me->alt_ft != 0) { r.error = "jump: on foot only"; return r; }
        if (jump_course_.active) {
            jump_crossing_ = jump_course_.next < jump_course_.tiles;
            jump_is_landing_ = !jump_crossing_;
            jump_must_land_ = jump_is_landing_;
            jump_takeoff_ground_ = jump_course_.takeoff_ground;
        } else {
            // A jump_kind 1 step outside a course is one complete jump. The landing must be standable.
            jump_crossing_ = false;
            jump_is_landing_ = true;
            jump_must_land_ = true;
            jump_takeoff_ground_ = grid_.footprint_ground_ft(from, fp);
        }
        // Step-up is measured from the take-off to the landing, not from a lower middle tile.
        // A middle tile of a Jump command does not settle altitude at all.
        if (grid_.has_ground() && !jump_crossing_) {
            const int g0 = jump_takeoff_ground_ >= 0 ? jump_takeoff_ground_ : grid_.footprint_ground_ft(from, fp);
            const int g1 = grid_.footprint_ground_ft(to, fp);
            if (g1 - g0 > kWalkableStepFt) { r.error = "jump cannot step up that far"; return r; }
        }
        bool standable = true;
        for (int dy = 0; dy < fp && standable; ++dy)
            for (int dx = 0; dx < fp; ++dx)
                if (!grid_.walkable({to.x + dx, to.y + dy})) { standable = false; break; }
        if (!standable && jump_must_land_) { r.error = "landing tile is not standable"; return r; }
        if (!standable) {
            const auto& bud = state_.budget;
            const bool cont = bud.jump_leg == 1;
            const bool running = cont ? bud.jump_leg_running : bud.runup_ft >= 10;
            const int raw = rules5e::long_jump_limit_ft(*me, running);
            const int used = cont ? int(bud.jump_leg_ft) : 0;
            const int after = int(bud.movement_ft) - int(jump_ft);
            if (after < kFeetPerTile || used + int(jump_ft) + kFeetPerTile > rules5e::jump_usable_ft(raw)) {
                r.error = "landing tile is not standable";
                return r;
            }
        }
        cost = int(jump_ft);   // feet cleared: difficult terrain under the path adds nothing
        const int allow = rules5e::move_allowance(state_, *me, 0);
        if (allow < 0 || cost > allow) { r.error = "not enough movement"; return r; }
        mode = 0;
    } else {
        // feat/move-modes: the speed that fits the terrain (SRD "using different speeds"); the rules check the allowance.
        mode = step_mode(mover, from, to, cost, fp);
        if (mode == 0xFF) { r.error = "not enough movement"; return r; }
        if (mode == 0xFE) { r.error = "cannot fly while prone"; return r; }
    }
    // SRD: a creature can't willingly end its move in another creature's space. A step that would finish in a space it
    // may not stop in needs movement left (in the step's speed) for another 5 ft step. EndTurn refuses a later overlap
    // the mover may not keep (do_rules). B8: a jump_kind 0 step may end there. That is the Deadly Leap landing, and it
    // is not a lasting exception. A checked jump uses the same spare-step rule as a walk. B9: Air/Water Form may stop
    // in a hostile's space, so that overlap does not need the spare step.
    if (!leap_land && forbids_stop(mover, to, fp) &&
        rules5e::move_allowance(state_, *rules5e::find(state_, mover), mode) - cost < 5) {
        r.error = "cannot end movement in another creature's space";
        return r;
    }
    if (!aggressive_step_ok(mover, to, cost, fp)) { r.error = "aggressive: the Dash's movement must go toward a hostile it can see"; return r; }
    ActionRequest mv{mover, ActionKind::Move};
    mv.move_ft = int16_t(cost);
    mv.move_tiles = 1;
    mv.move_mode = mode;
    mv.jump_ft = jump_ft;   // B8: rules rejects a bad distance; 0 is an ordinary step
    mv.jump_kind = jump_kind;
    mv.leaves_reach = leaves_reach(mover, from, to);
    mv.squeeze = plan.squeeze;
    if (!state_.zones.empty()) {   // R-G11: membership facts, sim-derived (Q2 / Q8)
        zone_lists(mover, spot(mover), Spot{to, fp}, mv);
        mv.zone_changes = zone_changes_for(mover, spot(mover), Spot{to, fp});
    }
    step_to_ = to;
    set_step_context(mv);
    clear_forced();
    return finish(rules5e::step(state_, mv));
}

bool Combat::jump_open_over_air(CombatantId id) const {
    if (state_.budget.jump_leg == 0) return false;
    const auto* c = rules5e::find(state_, id);
    if (!c || c->alt_ft > 0) return false;
    return grid_.open_air(pos(id));
}

bool Combat::landed_long_jump(CombatantId id) const {
    for (auto it = log_.rbegin(); it != log_.rend(); ++it) {
        if (it->step.request.actor != id) continue;
        const auto& req = it->step.request;
        return req.kind == ActionKind::Move && req.jump_kind == 1 && it->to && pos(id) == *it->to;
    }
    return false;
}

std::string Combat::check_long_jump(CombatantId mover, Vec2i landing) const {
    const auto* me = rules5e::find(state_, mover);
    if (!me) return "no mover";
    if (me->has(rules5e::Condition::Prone)) return "cannot jump while prone";
    if (me->alt_ft != 0) return "jump: on foot only";
    // The leg stays open across Heal, AbilityCheck, EndConcentration, and the turn-start
    // answers. Those are logged, so the last request is no longer the landing, but the
    // next jump must not inherit this leg's running start or feet. Later tiles of the
    // jump already underway do not come through here: walk_jump calls do_step.
    if (landed_long_jump(mover) || state_.budget.jump_leg == 1) return "land first";
    const Vec2i from = pos(mover);
    const int dx = landing.x - from.x, dy = landing.y - from.y;
    const int adx = std::abs(dx), ady = std::abs(dy);
    if (adx == 0 && ady == 0) return "jump needs a landing tile";
    if (!(adx == 0 || ady == 0 || adx == ady)) return "jump must be in a straight line";
    const int sx = dx == 0 ? 0 : dx / adx, sy = dy == 0 ? 0 : dy / ady;
    const int tiles = std::max(adx, ady);
    const int feet = tiles * kFeetPerTile;
    const bool cont = state_.budget.jump_leg == 1;
    const bool running = cont ? state_.budget.jump_leg_running : state_.budget.runup_ft >= 10;
    const int raw = rules5e::long_jump_limit_ft(*me, running);
    const int used = cont ? int(state_.budget.jump_leg_ft) : 0;
    if (used + feet > rules5e::jump_usable_ft(raw)) return "jump exceeds long jump distance";
    if (rules5e::move_allowance(state_, *me, 0) < feet) return "not enough movement";
    const int fp = footprint_size(mover);
    if (grid_.has_ground()) {
        const int g0 = grid_.footprint_ground_ft(from, fp);
        const int g1 = grid_.footprint_ground_ft(landing, fp);
        if (g1 - g0 > kWalkableStepFt) return "jump cannot step up that far";
    }
    const CombatantId fear = rules5e::condition_source(state_, mover, rules5e::Condition::Frightened);
    const Spot fear_at = fear ? spot(fear) : Spot{};
    Vec2i prev = from;
    for (int i = 1; i <= tiles; ++i) {
        const Vec2i tile{from.x + sx * i, from.y + sy * i};
        StepPlan plan;
        if (auto e = plan_step(mover, tile, plan, false, false, true, prev)) return *e;
        bool standable = true;
        for (int y = 0; y < plan.n && standable; ++y)
            for (int x = 0; x < plan.n; ++x)
                if (!grid_.walkable({tile.x + x, tile.y + y})) standable = false;
        if (i == tiles && !standable) return "landing tile is not standable";
        if (i == tiles && forbids_stop(mover, tile, plan.n)) return "cannot end movement in another creature's space";
        if (fear && rect_distance(tile, plan.n, fear_at.p, fear_at.n) < rect_distance(prev, plan.n, fear_at.p, fear_at.n))
            return "frightened: cannot move closer to the source";
        prev = tile;
    }
    return {};
}

SubmitResult Combat::do_jump(const Command& cmd) {
    SubmitResult r;
    const uint8_t kind = cmd.request.jump_kind;
    if (kind != 1 && kind != 2) { r.error = "jump command needs a long or high jump"; return r; }
    const CombatantId mover = rules5e::turn_body(state_);
    const Vec2i from = pos(mover);
    if (kind == 2) {
        if (cmd.to != from) { r.error = "high jump stays on its tile"; return r; }
        return do_step(from, false, 0, cmd.request.jump_ft, 2);
    }
    if (auto why = check_long_jump(mover, cmd.to); !why.empty()) { r.error = std::move(why); return r; }
    const int dx = cmd.to.x - from.x, dy = cmd.to.y - from.y;
    const int adx = std::abs(dx), ady = std::abs(dy);
    jump_course_ = {};
    jump_course_.active = true;
    jump_course_.origin = from;
    jump_course_.sx = dx == 0 ? 0 : dx / adx;
    jump_course_.sy = dy == 0 ? 0 : dy / ady;
    jump_course_.tiles = std::max(adx, ady);
    jump_course_.next = 1;
    jump_course_.takeoff_ground = grid_.footprint_ground_ft(from, footprint_size(mover));
    return walk_jump();
}

SubmitResult Combat::walk_jump() {
    SubmitResult r;
    r.ok = true;
    r.status = StepStatus::Done;
    while (jump_course_.active && jump_course_.next <= jump_course_.tiles) {
        const JumpCourse course = jump_course_;
        const Vec2i tile{course.origin.x + course.sx * course.next, course.origin.y + course.sy * course.next};
        jump_continuing_ = true;
        charge_begin();   // each tile is its own one-tile step for the charge trail
        r = do_step(tile, false, 0, kFeetPerTile, 1);
        jump_continuing_ = false;
        if (!r.ok) { jump_course_.active = false; return r; }
        if (r.status == StepStatus::NeedsDecision) return r;   // next stays; decide() resumes this tile
        const CombatantId mover = rules5e::turn_body(state_);
        const auto* me = rules5e::find(state_, mover);
        const bool reached = pos(mover) == tile;
        const bool mist_move = me && !me->dead && me->form_cant_revert_at_zero;
        const bool down = !me || me->dead || (me->hp <= 0 && !mist_move) || rules5e::counts_as_incapacitated(*me);
        if (!reached || down) { jump_course_.active = false; return r; }
        if (course.next >= course.tiles) { jump_course_.active = false; return r; }
        jump_course_.next = course.next + 1;
    }
    jump_course_.active = false;
    return r;
}

SubmitResult Combat::resume_jump(SubmitResult done) {
    if (!jump_course_.active) return done;
    const JumpCourse course = jump_course_;
    const CombatantId mover = rules5e::turn_body(state_);
    const auto* me = rules5e::find(state_, mover);
    const Vec2i tile{course.origin.x + course.sx * course.next, course.origin.y + course.sy * course.next};
    const bool reached = pos(mover) == tile;
    const bool mist_move = me && !me->dead && me->form_cant_revert_at_zero;
    const bool down = !me || me->dead || (me->hp <= 0 && !mist_move) || rules5e::counts_as_incapacitated(*me);
    if (!reached || down) { jump_course_.active = false; return done; }
    if (course.next >= course.tiles) { jump_course_.active = false; return done; }
    jump_course_.next = course.next + 1;
    return walk_jump();
}

// R-G12 summons (§3.1): may a summon footprint `sp` appear for `caster`'s `def`: in bounds and walkable, not on a living
// creature nor on a footprint placed earlier in the same request, within the spell's range (footprint to footprint; range 0
// counts as 5 ft) and in the caster's line of sight.
bool Combat::summon_spot_ok(CombatantId caster, const rules5e::SpellDef& def, Spot sp, const std::vector<Spot>& placed) const {
    if (!grid_.footprint_walkable(sp.p, sp.n)) return false;
    const auto occ = occupied_except(0);
    for (int dy = 0; dy < sp.n; ++dy)
        for (int dx = 0; dx < sp.n; ++dx)
            if (std::find(occ.begin(), occ.end(), Vec2i{sp.p.x + dx, sp.p.y + dy}) != occ.end()) return false;
    for (const Spot& o : placed) if (rect_distance(sp.p, sp.n, o.p, o.n) == 0) return false;
    const Spot cs = spot(caster);
    if (rect_distance(sp.p, sp.n, cs.p, cs.n) > std::max(1, int(def.range_ft) / kFeetPerTile)) return false;
    // Find Familiar's print has no sight clause. Other summons keep the existing line-of-sight gate.
    if (content_ && !content_->summon_requires_sight(def.id)) return true;
    return los_spots(cs, sp);
}

std::vector<Vec2i> Combat::summon_tiles_for(CombatantId caster, const rules5e::SpellDef& def, const std::vector<uint8_t>& ar,
                                            std::string* error) const {
    auto fail = [&](const char* m) { if (error) *error = m; return std::vector<Vec2i>{}; };
    const SummonOptions* o = content_ ? content_->summon_options(def.id) : nullptr;
    if (!o || !rules5e::find(state_, caster)) return fail("summon not available");
    const Spot cs = spot(caster);
    const int r = std::max(1, int(def.range_ft) / kFeetPerTile);
    std::vector<Spot> placed;
    std::vector<Vec2i> out;
    for (uint8_t k : ar) {   // id order = request order; nearest to the caster, then row-major (y, then x)
        if (k >= o->archetypes.size() || !content_->find(o->archetypes[k])) return fail("summon not available");
        const int n = content_->find(o->archetypes[k])->footprint;
        std::optional<Spot> best;
        int best_d = 0;
        for (int y = cs.p.y - r - n; y <= cs.p.y + cs.n + r; ++y)
            for (int x = cs.p.x - r - n; x <= cs.p.x + cs.n + r; ++x) {
                const Spot sp{{x, y}, n};
                if (!summon_spot_ok(caster, def, sp, placed)) continue;
                const int d = rect_distance(sp.p, sp.n, cs.p, cs.n);
                if (!best || d < best_d) { best = sp; best_d = d; }
            }
        if (!best) return fail("no unoccupied space");
        placed.push_back(*best);
        out.push_back(best->p);
    }
    return out;
}

bool Combat::aggressive_step_ok(CombatantId mover, Vec2i to) const {
    // Priced like the Step itself (plan_step -> step_cost_ft): move modes, zones, another creature's space, squeezing.
    StepPlan plan;
    if (!plan_step(mover, to, plan)) return aggressive_step_ok(mover, to, plan.cost, plan.n);
    const int fp = footprint_size(mover);
    return aggressive_step_ok(mover, to, step_cost_ft(mover, pos(mover), to, fp, overlaps_other(mover, to, fp)), fp);
}
bool Combat::aggressive_step_ok(CombatantId mover, Vec2i to, int cost, int fp) const {
    const TurnKey now = turn_key();
    if (!aggressive_ || aggressive_->stamp != now || aggressive_->actor != mover) return true;
    const Vec2i from = pos(mover);
    if (cost <= aggressive_->free_ft) return true;   // the creature's own movement
    const auto* m = rules5e::find(state_, mover);
    if (!m || m->has(rules5e::Condition::Blinded)) return false;
    for (const auto& sl : slots_) {
        const auto* k = rules5e::find(state_, sl.id);
        if (sl.id == mover || !k || k->dead || !hostile(mover, sl.id) || !line_of_sight(mover, sl.id)) continue;
        const Spot ks = spot(sl.id);
        if (rect_distance(to, fp, ks.p, ks.n) < rect_distance(from, fp, ks.p, ks.n)) return true;
    }
    return false;
}

// ---- C-CHG "moves at least N feet straight toward a target" (CONTENT_CONVENTIONS §74) ----
// Sim-only and turn-local. Nothing here is hashed; replay rebuilds the trail from the replayed steps and re-derives
// ActionRequest::charge_straight_ft.

namespace {
// The eight one-tile directions in compass order, so two directions are adjacent when their indices differ by 1 mod 8.
constexpr Vec2i kChargeDirs[8] = {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}};
}   // namespace

std::optional<Combat::ChargePose> Combat::charge_pose(CombatantId id) const {
    const auto* k = rules5e::find(state_, id);
    const Slot* sl = slot(id);
    if (!k || !sl || sl->gone) return std::nullopt;
    const Spot sp = spot(id);
    return ChargePose{sp.p, sp.n, int(k->alt_ft)};
}

void Combat::charge_begin() {
    charge_before_.key = turn_key();
    charge_before_.body = rules5e::turn_body(state_);
    charge_before_.steps.assign(1, ChargeStep{});
    auto& all = charge_before_.steps.front().others;
    for (const auto& sl : slots_) {
        const auto* k = rules5e::find(state_, sl.id);
        if (!k || k->dead) continue;
        if (const auto pose = charge_pose(sl.id)) all.push_back({sl.id, *pose});
    }
}

void Combat::charge_end(const rules5e::LoggedStep& ls, const std::vector<rules5e::Event>& evs, std::optional<Vec2i> to) {
    const ChargeTrail& b = charge_before_;
    if (charge_trail_.key != b.key || charge_trail_.body != b.body) charge_trail_ = ChargeTrail{b.key, b.body, {}};
    auto& steps = charge_trail_.steps;
    const CombatantId body = b.body;
    const ChargeSnap* pre = nullptr;
    if (!b.steps.empty())
        for (const auto& sn : b.steps.front().others) if (sn.id == body) pre = &sn;
    const auto post = charge_pose(body);
    const auto* bk = rules5e::find(state_, body);
    if (!pre || !post || !bk || bk->dead) { steps.clear(); return; }
    bool willing = false, forced = false, interrupted = false;
    for (const auto& e : evs) {
        if (e.actor != body) continue;
        if (e.kind == rules5e::EventKind::Moved) (e.target != 0 ? forced : willing) = true;   // target != 0: forced or teleport
        if (e.kind == rules5e::EventKind::MoveInterrupted) interrupted = true;
    }
    const auto& q = ls.request;
    const Vec2i d{post->p.x - pre->pose.p.x, post->p.y - pre->pose.p.y};
    int dir = -1;
    for (int i = 0; i < 8; ++i) if (kChargeDirs[i] == d) dir = i;
    // C-CHG: append only a willing, uninterrupted, same-footprint, same-altitude one-tile Move by the
    // turn body (move_tiles == 1 and one of the eight adjacent steps). A multi-tile (>1) own-turn Move,
    // for example a corpse or containment exit of more than one tile (move_tiles is the Chebyshev
    // distance), clears the trail and is never appended. A corpse exit of exactly one tile has
    // move_tiles == 1 and is appended like any other one-tile step. A forced move, or any other non-step
    // that changes the body's pose, clears the trail the same way. A qualifying one-tile step changes
    // pose and is appended. A legendary move is a LegendaryAction by a creature who is not the turn
    // body, so it does not clear this body's trail. A readied move fires inside another step and does
    // not clear the turn body's trail unless that body is the one who moved. Under-count only: the trail
    // cannot record a charge the creature did not take one tile at a time.
    const bool step = q.kind == ActionKind::Move && q.actor == body && q.move_tiles == 1 && q.alt_to == 0 && willing &&
                      !forced && !interrupted && to && post->p == *to && post->n == pre->pose.n && post->alt == pre->pose.alt &&
                      dir >= 0;
    if (!step) {
        if (forced || !(*post == pre->pose)) steps.clear();   // a non-step change of the body: the run breaks
        return;
    }
    if (!steps.empty() && !(steps.back().to == pre->pose)) steps.clear();   // continuity
    ChargeStep st;
    st.from = pre->pose;
    st.to = *post;
    st.dir = uint8_t(dir);
    st.mode = q.jump_ft != 0 ? uint8_t(0xFF) : q.move_mode;   // walk / fly / swim / climb / burrow, 0xFF a jump (recorded only)
    for (const auto& sn : b.steps.front().others) if (sn.id != body) st.others.push_back(sn);
    steps.push_back(std::move(st));
}

uint16_t Combat::charge_straight_ft(CombatantId charger, CombatantId target) const {
    if (charger == 0 || charger != rules5e::turn_body(state_)) return 0;
    const auto& tr = charge_trail_;
    if (tr.key != turn_key() || tr.body != charger || tr.steps.empty()) return 0;
    const auto now = charge_pose(charger);
    if (!now || !(*now == tr.steps.back().to)) return 0;   // moved (shoved, teleported, ...) since its last step
    const std::size_t n = tr.steps.size();
    for (std::size_t k = 0; k < n; ++k) {   // the smallest valid k is the longest stretch
        const ChargeSnap* r = nullptr;
        for (const auto& sn : tr.steps[k].others) if (sn.id == target) r = &sn;
        if (!r) continue;
        const ChargePose& R = r->pose;   // the target's footprint at the start of the stretch
        uint8_t dirs = 0;
        bool ok = true;
        for (std::size_t i = k; ok && i < n; ++i) {
            const ChargeStep& st = tr.steps[i];
            const int before = rect_distance(st.from.p, st.from.n, R.p, R.n);
            const int after = rect_distance(st.to.p, st.to.n, R.p, R.n);
            ok = after == before - 1;   // S2 (a): every step closes the planar gap by one tile
            dirs = uint8_t(dirs | (1u << st.dir));
        }
        if (!ok) continue;
        const int count = std::popcount(unsigned(dirs));
        if (count > 2) continue;   // S2 (b): at most two directions ...
        if (count == 2) {          // ... adjacent on the compass
            const unsigned rot = unsigned(dirs) | (unsigned(dirs) << 8);
            bool adjacent = false;
            for (int i = 0; i < 8; ++i) adjacent = adjacent || ((rot >> i) & 3u) == 3u;
            if (!adjacent) continue;
        }
        return uint16_t(std::min<std::size_t>(65535, 5 * (n - k)));
    }
    return 0;
}

uint16_t Combat::charge_for_request(const rules5e::ActionRequest& req) const {
    if (req.kind != ActionKind::Attack || (req.special != 0 && req.special != 6)) return 0;
    return charge_straight_ft(req.actor, req.target);
}

uint64_t Combat::hash() const {
    CanonicalHasher h;
    h.u64(seed_);
    h.u32(uint32_t(events_.size()));
    for (const auto& e : events_) {
        h.byte(uint8_t(e.kind));
        h.byte(uint8_t(e.rules.kind));
        h.u32(e.rules.actor);
        h.u32(e.rules.target);
        h.i32(e.rules.a);
        h.i32(e.rules.b);
        h.i32(e.rules.c);
        h.byte(e.rules.reaction_depth);
        h.u32(e.actor);
        h.i32(e.tile.x);
        h.i32(e.tile.y);
    }
    for (std::size_t si = 0; si < created_count_ && si < slots_.size(); ++si) {   // R-G12: create-time slots only (summons: 0xAF)
        const Slot& s = slots_[si];
        h.u32(s.id);
        const Vec2i p = pos(s.id);
        h.i32(p.x);
        h.i32(p.y);
        const auto* c = rules5e::find(state_, s.id);
        h.i16(c ? c->hp : int16_t(0));
        h.byte(c && c->dead ? 1 : 0);
    }
    // Feature uses (rules state). Folded only when any are registered, so feature-less combats
    // keep their hashes.
    if (!state_.features.empty()) h.u64(rules5e::feature_uses_digest(state_));
    // v7 sections: each folded only when non-empty, under its own tag byte (so "pools only" and
    // "action uses only" differ). Rows are registered at setup only for content that uses them, so every
    // existing combat hashes as before. 0xA2 (modifiers) is reserved for a later row.
    if (!state_.action_uses.empty()) { h.byte(0xA1); h.u64(rules5e::action_uses_digest(state_)); }
    if (!state_.pools.empty()) { h.byte(0xA3); h.u64(rules5e::pools_digest(state_)); }
    if (rules5e::has_innate_state(state_)) { h.byte(0xA4); h.u64(rules5e::innate_digest(state_)); }
    // 0xA2: timed modifiers (row 12), only when one is on the board (or was applied); never for old content.
    if (rules5e::has_modifier_state(state_)) { h.byte(0xA2); h.u64(rules5e::modifiers_digest(state_)); }
    // 0xA5: timed lasting effects (condition durations). 0xA2 (modifiers) stays reserved for row 12; 0xA4 (innate) is Engine Core's.
    if (rules5e::has_timed_effects(state_)) { h.byte(0xA5); h.u64(rules5e::timed_effects_digest(state_)); }
    // 0xBF (EC spider follow-up): destructible restraints (the web) with HP left: target, spell, object_hp, in effect order.
    // Only when one is on the board, so every existing hash is unchanged.
    {
        bool any = false;
        for (const auto& e : state_.effects) any = any || e.object_hp > 0;
        if (any) {
            h.byte(0xBF);
            for (const auto& e : state_.effects)
                if (e.object_hp > 0) { h.u32(e.target); h.u32(e.spell_id); h.i16(e.object_hp); }
        }
    }
    // 0xA6: event triggers' once-per-turn / round bookkeeping (row 9a), only when some combatant has triggers.
    if (rules5e::has_trigger_state(state_)) { h.byte(0xA6); h.u64(rules5e::triggers_digest(state_)); }
    // 0xA7 (R-G8, Director): sourced conditions, only the entries that carry Grappled (spell-applied Charmed / Frightened entries
    // are left out so no golden moves; widen only with documented golden regeneration once a rule reads their source).
    if (rules5e::has_sourced_conditions(state_)) {
        bool any = false;
        for (const auto& sc : state_.sourced) any = any || sc.condition == rules5e::Condition::Grappled;
        if (any) {
            h.byte(0xA7);
            for (const auto& sc : state_.sourced) {
                if (sc.condition != rules5e::Condition::Grappled) continue;
                h.u32(sc.target);
                h.u32(sc.source);
                h.i16(sc.escape_dc);
            }
        }
        // 0xDB (Druid gap G, monster grapple rider): the appended SourcedCondition fields, only for Grappled entries a rider
        // with restrains / exclusive / max_grapples / instead_of_damage / no_damage made (via_attack != 0xFF); plain
        // grapples leave every hash unchanged. no_damage adds no flag bit: the lasting state is the grapple itself.
        bool rider = false;
        for (const auto& sc : state_.sourced) rider = rider || (sc.condition == rules5e::Condition::Grappled && sc.via_attack != 0xFF);
        if (rider) {
            h.byte(0xDB);
            for (const auto& sc : state_.sourced) {
                if (sc.condition != rules5e::Condition::Grappled || sc.via_attack == 0xFF) continue;
                h.u32(sc.target);
                h.u32(sc.source);
                h.byte(sc.via_attack);
                h.byte(uint8_t((sc.restrains ? 1 : 0) | (sc.exclusive ? 2 : 0) | (sc.owns_restrained ? 4 : 0)));
            }
        }
    }
    // 0xAA (small leftovers, rules #111): Life Drain max-HP reductions, Haste lethargy, active Reckless Attack and escalating
    // (Petrifying Gaze) effects, only when some is present; content that uses none hashes as before.
    if (rules5e::has_leftover_state(state_)) { h.byte(0xAA); h.u64(rules5e::leftover_digest(state_)); }
    // 0xAD (priced materials, CONTENT_CONVENTIONS §7): consumed materials in cast order (caster, spell, index of the entry in
    // the caster's equipment at that moment, its value_gp), only once something was consumed; the remaining equipment is
    // derived from content plus this list, and no combat consumed anything before, so every golden hashes as before.
    if (!materials_used_.empty()) {
        h.byte(0xAD);
        h.u32(uint32_t(materials_used_.size()));
        for (const auto& u : materials_used_) { h.u32(u.caster); h.u32(u.spell_id); h.u32(u.entry); h.u32(u.value_gp); }
    }
    // 0xAC (R-G15, rules #105 / #106): the state of the new spell kinds that 0xA5 does not cover (damage dice, type, sustain
    // stamp, ends-on-damage, slot level), only for effects that carry it: Sleep / Color Spray-style `ends_on_damage`, Acid
    // Arrow's delayed and Heat Metal's sustained damage (`damage_when != 0`). No such effect exists in older content.
    {
        uint32_t n = 0;
        for (const auto& e : state_.effects) n += (e.damage_when != 0 || e.ends_on_damage) ? 1u : 0u;
        if (n != 0) {
            h.byte(0xAC);
            h.u32(n);
            for (const auto& e : state_.effects) {
                if (e.damage_when == 0 && !e.ends_on_damage) continue;
                h.u32(e.spell_id);
                h.u32(e.caster);
                h.u32(e.target);
                h.byte(uint8_t((e.no_condition ? 1 : 0) | (e.ends_on_damage ? 2 : 0) | (e.magical ? 4 : 0)));
                h.byte(e.damage_when);
                h.byte(e.damage.count);
                h.byte(e.damage.sides);
                h.i16(e.damage.bonus);
                h.byte(uint8_t(e.damage_type));
                h.u32(e.cast_stamp);
                h.byte(e.slot_level);
                if (e.damage_when == 3 && e.container_damage != 0) h.u16(e.container_damage);   // 7.2w Swallow: damage taken this turn (regurgitation), only when non-zero
            }
        }
    }
    // 0xA8 (R-G16): surprised creatures, only while one is still surprised (round 1 of an ambush); never for other combats.
    if (rules5e::has_surprised(state_)) { h.byte(0xA8); h.u64(rules5e::surprised_digest(state_)); }
    // 0xAB (R-G11): zones, only once a zone exists or has existed (has_zone_state); no older combat has one.
    if (rules5e::has_zone_state(state_)) { h.byte(0xAB); h.u64(rules5e::zones_digest(state_)); }
    // 0xAE (Petrifying Gaze, 7.2p): ids of creatures with their eyes averted, only while some is; never for gazeless combats.
    if (rules5e::has_gaze_state(state_)) { h.byte(0xAE); h.u64(rules5e::gaze_digest(state_)); }
    // 0xC5 (vision, 7.2x): who is hidden from whom (rules' hidden_digest), only while someone is hidden; no older combat is.
    if (rules5e::has_hidden_state(state_)) { h.byte(0xC5); h.u64(rules5e::hidden_digest(state_)); }
    {   // SRD Squeezing (feat/size-space): folded only when some creature squeezes
        bool any = false;
        for (const auto& c : state_.combatants) any = any || c.squeezing;
        if (any) {
            h.byte(0xC1);
            for (const auto& c : state_.combatants) if (c.squeezing) h.u64(c.id);
        }
    }
    {   // 0xD6 (altitude PR1): {id u64, alt_ft i16} per creature off the ground, only when some creature is; altitude-0 combats unchanged.
        // PR4 (Fly spell hook): then, only when some creature has a granted fly speed, byte 1 and {id u64, granted_fly_ft u8,
        // granted_fly_src u32} per such creature. Without a grant the bytes are PR1's exactly.
        bool any = false, granted = false;
        for (const auto& c : state_.combatants) { any = any || c.alt_ft != 0; granted = granted || c.granted_fly_ft != 0; }
        if (any || granted) {
            h.byte(0xD6);
            for (const auto& c : state_.combatants) {
                if (c.alt_ft != 0) { h.u64(c.id); h.u16(uint16_t(c.alt_ft)); }
            }
            if (granted) {
                h.byte(1);
                for (const auto& c : state_.combatants)
                    if (c.granted_fly_ft != 0) { h.u64(c.id); h.byte(c.granted_fly_ft); h.u32(c.granted_fly_src); }
            }
        }
    }
    // 0xAF (R-G12, SUMMONS_TRANSFORMS.md §3.2): rules' summons_digest, then sim's part: summon slot count, then per summon slot
    // (creation order) id, anchor x / y, footprint side, gone, team. Only while has_summon_state (something was summoned or
    // transformed); no older combat does either.
    if (rules5e::has_summon_state(state_)) {
        h.byte(0xAF);
        h.u64(rules5e::summons_digest(state_));
        h.u32(uint32_t(slots_.size() - created_count_));
        for (std::size_t si = created_count_; si < slots_.size(); ++si) {
            const Slot& s = slots_[si];
            const Vec2i p = pos(s.id);
            const auto* c = rules5e::find(state_, s.id);
            h.u32(s.id); h.i32(p.x); h.i32(p.y);
            h.byte(uint8_t(s.archetype->footprint)); h.byte(s.gone ? 1 : 0); h.byte(c ? c->team : 0);
        }
    }
    // 0xD0 (EQUIPMENT.md 8, Engine Core): loadout_digest, only when a loadout exists (CombatOptions::equipment and a creature
    // with a loaded item); never with the option off.
    if (!state_.loadouts.empty()) { h.byte(0xD0); h.u64(loadout_digest(state_)); }
    // 0xD2 (EQUIPMENT.md 4.4): ground items (count, then instance, def, count, flags, tile x / y in instance order), once a
    // ground item has existed (sticky ground_items_seen: a picked-up item still differs from one never dropped).
    if (state_.ground_items_seen) {
        h.byte(0xD2);
        h.u32(uint32_t(state_.ground_items.size()));
        for (const auto& g : state_.ground_items) {
            h.u32(g.item.instance); h.u32(g.item.def); h.u16(g.item.count); h.byte(g.item.flags);
            h.i32(g.x); h.i32(g.y);
        }
    }
    // 0xD4 (7.2zh Branding Smite): pending charge and residual brand, only while one exists.
    if (rules5e::has_smite_state(state_)) { h.byte(0xD4); h.u64(rules5e::smite_digest(state_)); }
    // 0xD5 (7.2zh Heat Metal): the heated object and the while-held disadvantage, only while one is set.
    if (rules5e::has_heat_metal_state(state_)) { h.byte(0xD5); h.u64(rules5e::heat_metal_digest(state_)); }
    // 0xDC (batch 3 mummy rot): no_regain_hp is dynamic once an attack can curse; folded (one byte per combatant, in order) only
    // while some combatant has an attack with curse_no_regain_dc, so every existing hash is unchanged.
    bool curse = false;
    for (const auto& c : state_.combatants)
        for (const auto& at : c.attacks) curse = curse || at.curse_no_regain_dc > 0;
    if (curse) {
        h.byte(0xDC);
        for (const auto& c : state_.combatants) h.byte(c.no_regain_hp ? 1 : 0);
    }
    // 0xDF (batch 3 shadow Strength Drain): ability_reduction, only while some combatant's is non-zero (so every existing hash
    // is unchanged): count of such combatants (u32), then for each, in combatant order, id (u32) and the six bytes Str..Cha.
    uint32_t reduced = 0;
    for (const auto& c : state_.combatants)
        for (uint8_t r : c.ability_reduction) if (r != 0) { ++reduced; break; }
    if (reduced != 0) {
        h.byte(0xDF);
        h.u32(reduced);
        for (const auto& c : state_.combatants) {
            bool any = false;
            for (uint8_t r : c.ability_reduction) any = any || r != 0;
            if (!any) continue;
            h.u32(c.id);
            for (uint8_t r : c.ability_reduction) h.byte(r);
        }
    }
    // 0xDE (batch 3 ghast Stench): per-creature, per-source aura immunities (creature, source, spell_id, until_round), in
    // grant order, only while one exists.
    if (!state_.aura_immunities.empty()) {
        h.byte(0xDE);
        h.u32(uint32_t(state_.aura_immunities.size()));
        for (const auto& im : state_.aura_immunities) { h.u32(im.creature); h.u32(im.source); h.u32(im.spell_id); h.u32(im.until_round); }
    }
    // 0xE1 (Tier-A §26 mummy Dreadful Glare): action immunities after a successful save (creature, source 0 = any user,
    // spell_id, until_round), in grant order, only while one exists.
    if (!state_.action_immunities.empty()) {
        h.byte(0xE1);
        h.u32(uint32_t(state_.action_immunities.size()));
        for (const auto& im : state_.action_immunities) { h.u32(im.creature); h.u32(im.source); h.u32(im.spell_id); h.u32(im.until_round); }
    }
    // 0xE3 (B6 bite disease): schedule rows, then any disease_hp_max_reduction, only while one of them exists.
    {
        uint32_t hp_max_reduced = 0;
        for (const auto& c : state_.combatants) if (c.disease_hp_max_reduction != 0) ++hp_max_reduced;
        if (!state_.diseases.empty() || hp_max_reduced != 0) {
            h.byte(0xE3);
            h.u32(uint32_t(state_.diseases.size()));
            for (const auto& d : state_.diseases) {
                h.u32(d.target); h.u32(d.spell_id); h.u32(d.source);
                h.u16(uint16_t(d.dc)); h.u16(uint16_t(d.reduction));
                h.u32(d.next_round); h.u32(d.interval_rounds);
                h.byte(d.dice.count); h.byte(d.dice.sides); h.u16(uint16_t(d.dice.bonus));
                h.byte(uint8_t(d.condition)); h.byte(uint8_t(d.save_ability));
            }
            h.u32(hp_max_reduced);
            for (const auto& c : state_.combatants)
                if (c.disease_hp_max_reduction != 0) { h.u32(c.id); h.u16(uint16_t(c.disease_hp_max_reduction)); }
        }
    }
    // 0xE5 (B18 Bound, CONTENT_CONVENTIONS §50): the amulet wearer, only while some guardian has one set.
    // radius_ft with wearer 0 is static content and is not folded.
    {
        uint32_t links = 0;
        for (const auto& c : state_.combatants) if (c.bound.wearer != 0) ++links;
        if (links != 0) {
            h.byte(0xE5);
            h.u32(links);
            for (const auto& c : state_.combatants)
                if (c.bound.wearer != 0) { h.u32(c.id); h.u32(c.bound.wearer); h.u16(c.bound.radius_ft); }
        }
    }
    // 0xE6 (B19 Etherealness, CONTENT_CONVENTIONS §51): plane, only while some combatant is not Material.
    // Material is the default and is not folded, so a fight that never leaves it hashes as before.
    {
        uint32_t shifted = 0;
        for (const auto& c : state_.combatants) if (c.plane != rules5e::Plane::Material) ++shifted;
        if (shifted != 0) {
            h.byte(0xE6);
            h.u32(shifted);
            for (const auto& c : state_.combatants)
                if (c.plane != rules5e::Plane::Material) { h.u32(c.id); h.byte(uint8_t(c.plane)); }
        }
    }
    // 0xE7 (visible figure, CONTENT_CONVENTIONS §52): active figures, then discernment pairs.
    // Folded only while one of those vectors is non-empty. next_figure_instance is not folded.
    if (!state_.figures.empty() || !state_.figure_discerned.empty()) {
        h.byte(0xE7);
        h.u32(uint32_t(state_.figures.size()));
        for (const auto& f : state_.figures) {
            h.u32(f.bearer); h.u32(f.instance); h.u32(f.spell_id);
            h.byte(uint8_t(f.shape)); h.byte(uint8_t(f.size)); h.u16(uint16_t(f.dc));
            h.u32(f.armor_def);
            h.u32(uint32_t(f.covered_items.size()));
            for (uint32_t id : f.covered_items) h.u32(id);
        }
        h.u32(uint32_t(state_.figure_discerned.size()));
        for (const auto& d : state_.figure_discerned) { h.u32(d.observer); h.u32(d.subject); }
    }
    // 0xE8 (legendary actions): the live pool and the open window, then a Polymorph-suspended pool.
    // The live bytes are exactly the pre-suspension fold, and the trailing section is written only
    // when someone is suspended, so a fight that never polymorphs a legendary creature hashes as before.
    // The tag is still emitted when the only legendary creature is suspended (live count 0).
    {
        uint32_t live = 0, suspended = 0;
        for (const auto& c : state_.combatants) {
            if (c.la_max > 0) ++live;
            if (c.la_suspended) ++suspended;
        }
        if (live != 0 || suspended != 0) {
            h.byte(0xE8);
            h.u32(live);
            for (const auto& c : state_.combatants)
                if (c.la_max > 0) { h.u32(c.id); h.byte(c.la_max); h.byte(c.la_cur); }
            h.u32(state_.legendary_window.x);
            h.byte(state_.legendary_window.index);
            h.u32(state_.legendary_window.candidate);
            if (suspended != 0) {
                h.u32(suspended);
                for (const auto& c : state_.combatants) {
                    if (!c.la_suspended) continue;
                    h.u32(c.id);
                    h.byte(c.la_saved_max);
                    h.byte(c.la_saved_cur);
                    h.u32(uint32_t(c.la_saved.size()));
                    for (const auto& o : c.la_saved) {
                        h.byte(o.cost);
                        h.byte(uint8_t(o.use));
                        h.byte(o.attack_index);
                        h.u32(o.ref_id);
                        h.byte(o.half_speed ? 1 : 0);
                        h.byte(o.no_opportunity_attacks ? 1 : 0);
                    }
                    h.u32(c.la_saved_pool);
                }
            }
        }
    }
    // 0xEA (Shapechange B7): Moonbeam's form lock. Folded only while some form_lock_zones is non-empty,
    // so a fight that never fails that save hashes as before. Creature lights claim 0xEC. 0xED is the bonus Dash grant. 0xEE is Gust of Wind.
    // u32 count of locked combatants, then per such combatant in combatants order: id, zone count, zone ids ascending.
    {
        uint32_t locked = 0;
        for (const auto& c : state_.combatants) if (!c.form_lock_zones.empty()) ++locked;
        if (locked != 0) {
            h.byte(0xEA);
            h.u32(locked);
            for (const auto& c : state_.combatants) {
                if (c.form_lock_zones.empty()) continue;
                h.u32(c.id);
                h.u32(uint32_t(c.form_lock_zones.size()));
                for (const uint32_t zone_id : c.form_lock_zones) h.u32(zone_id);
            }
        }
    }
    // 0xEB (Possession): the link and the overlay's saved mental block. Folded only while some
    // possessing id is non-zero, so a fight with no possession hashes as before. Combat::hash never
    // folds AC, attacks, or speed. class_live is captured deterministically at the link (kind 55 is
    // in the hashed stream), and replay re-derives it. Creature lights claim 0xEC. 0xED is the bonus Dash grant. 0xEE is Gust of Wind.
    {
        uint32_t links = 0;
        for (const auto& c : state_.combatants) if (c.possessing != 0) ++links;
        if (links != 0) {
            h.byte(0xEB);
            h.u32(links);
            for (const auto& c : state_.combatants) {
                if (c.possessing == 0) continue;
                h.u32(c.id);
                h.u32(c.possessing);
                const auto* body = rules5e::find(state_, c.possessing);
                const auto* o = body ? (body->possession_overlay ? &*body->possession_overlay : nullptr) : nullptr;
                h.byte(o ? 1 : 0);
                if (!o) continue;
                h.byte(uint8_t(o->body_int)); h.byte(uint8_t(o->body_wis)); h.byte(uint8_t(o->body_cha));
                h.byte(uint8_t(o->ghost_int)); h.byte(uint8_t(o->ghost_wis)); h.byte(uint8_t(o->ghost_cha));
                h.u32(o->save_proficiencies); h.u32(o->skill_proficiencies); h.u32(o->condition_immunities);
                h.u32(o->suspended_conditions); h.u32(o->spell_id);
                h.u32(o->immunity_hours); h.byte(o->immunity_scope);
            }
        }
    }
    // 0xEC (creature lights, CONTENT_CONVENTIONS §84): the magmin's ablaze bit. Folded only while some
    // combatant with ignited_illumination is ablaze: u32 count, then those ids in combatants order.
    // Always-on emits_light is static. A fight that never lights a magmin hashes as before. 0xEE is Gust of Wind.
    {
        auto ablaze_toggle = [&](const rules5e::Combatant& c) {
            if (c.dead) return false;
            for (const auto& sl : slots_) {
                if (sl.id != c.id || sl.gone || !sl.ablaze || !sl.archetype) continue;
                return sl.archetype->creature_light.toggle;
            }
            return false;
        };
        uint32_t lit = 0;
        for (const auto& c : state_.combatants) if (ablaze_toggle(c)) ++lit;
        if (lit != 0) {
            h.byte(0xEC);
            h.u32(lit);
            for (const auto& c : state_.combatants) if (ablaze_toggle(c)) h.u32(c.id);
        }
    }
    // 0xED (CONTENT_CONVENTIONS §86): the rest-of-this-turn bonus Dash grant. Folded only while
    // TurnBudget::bonus_dash_grant is set: u32 count 1, then the current actor. A fight that never
    // grants it hashes as before. The next turn's budget clears it. 0xEE is Gust of Wind.
    if (state_.budget.bonus_dash_grant) {
        h.byte(0xED);
        h.u32(1);
        h.u32(rules5e::current_actor(state_));
    }
    // 0xEE (§87): blast-line direction. Folded only while some zone has a non-zero dir_x or dir_y.
    // dir_x and dir_y are int8 and are folded as int8. A fight with no blast line hashes as before.
    {
        uint32_t n = 0;
        for (const auto& z : state_.zones) if (z.dir_x != 0 || z.dir_y != 0) ++n;
        if (n != 0) {
            h.byte(0xEE);
            h.u32(n);
            for (const auto& z : state_.zones) {
                if (z.dir_x == 0 && z.dir_y == 0) continue;
                h.u32(z.zone_id);
                h.u32(z.owner);
                h.byte(uint8_t(z.dir_x));
                h.byte(uint8_t(z.dir_y));
            }
        }
    }
    return h.value();
}

std::vector<Combat::CreatureLightSource> Combat::creature_lights() const {
    std::vector<CreatureLightSource> out;
    const auto& cs = state_.combatants;
    for (std::size_t i = 0; i < cs.size(); ++i) {
        const auto& c = cs[i];
        if (c.dead || c.possessing != 0) continue;
        const Slot* sl = nullptr;
        for (const auto& s : slots_) if (s.id == c.id) sl = &s;
        if (!sl || sl->gone || !sl->archetype) continue;
        const Archetype* light_arch = sl->archetype;
        // REPLACE wears the form's statistics, including Illumination. Other form kinds keep
        // the slot archetype's light, so MERGE and Wild Shape stay as they were.
        if (c.form == rules5e::FormKind::Shapechanger && c.form_archetype != 0) {
            const auto ff = sl->archetype->form_features.find(c.form_source);
            if (ff != sl->archetype->form_features.end() &&
                ff->second.sub_kind == Archetype::FormSubKind::ChangeShapeReplace) {
                if (const Archetype* fa = form_archetype(c.id, c.form, c.form_source, uint8_t(c.form_archetype - 1)))
                    light_arch = fa;
            }
        }
        const Archetype::CreatureLight& L = light_arch->creature_light;
        const bool on = L.always_on || (L.toggle && sl->ablaze);
        if (!on) continue;
        CreatureLightSource v;
        v.id = kCreatureLightIdBase + uint32_t(i);
        v.carrier = c.id;
        v.tile = carrier_centre(pos(c.id), footprint_size(c.id));
        v.bright_ft = L.bright_ft;
        v.dim_ft = L.dim_ft;
        v.preset = L.preset.empty() ? std::string("srd51.core.light.torch") : L.preset;
        v.from_toggle = L.toggle && sl->ablaze;
        out.push_back(std::move(v));
    }
    return out;
}

bool Combat::ignited(CombatantId id) const {
    for (const auto& sl : slots_) if (sl.id == id) return sl.ablaze;
    return false;
}

std::vector<Combat::DaylightLightSource> Combat::daylight_lights() const {
    std::vector<DaylightLightSource> out;
    for (const rules5e::ActiveZone& z : state_.zones) {
        const rules5e::SpellDef* d = spell_def(z.spell_id);
        if (!d || d->kind != rules5e::SpellEffectKind::Zone || (d->zone.flags & rules5e::kZoneDaylight) == 0) continue;
        if (!z.has_anchor_tile) continue;
        DaylightLightSource v;
        v.id = kDaylightLightIdBase + z.zone_id;
        v.zone_id = z.zone_id;
        v.tile = {z.anchor_x, z.anchor_y};
        v.bright_ft = kDaylightBrightFt;
        v.dim_ft = kDaylightDimFt;
        v.spell_level = z.slot_level;
        out.push_back(v);
    }
    return out;
}

void Combat::sync_creature_lights(const rules5e::ActionRequest& q) {
    if (q.kind == ActionKind::UseFeature) {
        const ActiveFeature* f = find_active(archetype(q.actor), q.feature_id);
        if (f && f->kind == "ignited_illumination")
            for (auto& sl : slots_)
                if (sl.id == q.actor) sl.ablaze = !sl.ablaze;
    }
    for (auto& sl : slots_) {
        const auto* c = rules5e::find(state_, sl.id);
        if (sl.gone || !c || c->dead) sl.ablaze = false;
    }
}

void Combat::dispel_daylight_darkness() {
    struct Day { uint32_t zone_id; const rules5e::ActiveZone* z; };
    std::vector<Day> days;
    std::vector<uint32_t> darks;
    for (const rules5e::ActiveZone& z : state_.zones) {
        const rules5e::SpellDef* d = spell_def(z.spell_id);
        if (!d || d->kind != rules5e::SpellEffectKind::Zone) continue;
        if (d->zone.flags & rules5e::kZoneDaylight) days.push_back({z.zone_id, &z});
        // Darkness the spell (and any later spell zone with the same flag). Feature auras are not spells.
        if ((d->zone.flags & rules5e::kZoneMagicalDarkness) && d->is_spell && z.slot_level <= 3) darks.push_back(z.zone_id);
    }
    if (days.empty() || darks.empty()) return;
    std::sort(darks.begin(), darks.end());
    std::vector<uint32_t> doomed;
    for (uint32_t dark_id : darks) {
        const rules5e::ActiveZone* dark = rules5e::find_zone(state_, dark_id);
        if (!dark) continue;
        bool overlap = false;
        for (const Day& day : days) {
            for (Vec2i t : zone_tiles(*day.z)) {
                if (zone_covers(*dark, t)) { overlap = true; break; }
            }
            if (overlap) break;
        }
        if (overlap) doomed.push_back(dark_id);
    }
    for (uint32_t id : doomed) {
        std::vector<rules5e::Event> ev;
        if (!rules5e::dispel_zone(state_, id, ev)) continue;
        for (const rules5e::Event& e : ev) push_rules_event(e, nullptr);
    }
}

bool Combat::apply_surprise(const std::vector<CombatantId>& ids, std::string* error) {
    auto fail = [&](const char* m) { if (error) *error = m; return false; };
    if (!log_.empty()) return fail("surprise must be set before the first command");
    if (pending()) return fail("a decision is pending");
    if (state_.ended) return fail("the encounter has ended");
    for (CombatantId id : ids) {
        const auto* k = rules5e::find(state_, id);
        if (!k) return fail("unknown surprised combatant");
        if (k->dead) return fail("a dead combatant cannot be surprised");
    }
    rules5e::apply_surprise(state_.combatants, ids);
    surprised_at_start_.clear();
    for (const auto& k : state_.combatants)
        if (k.surprised) surprised_at_start_.push_back(k.id);
    return true;
}

void Combat::set_end_condition(rules5e::EndConditionFn fn) {
    scenario_end_ = {};
    state_.hooks.end_condition = std::move(fn);
}

void Combat::set_scenario_end(ScenarioEnd end) {
    scenario_end_ = end;
    const auto kind = end.kind;
    const auto cap = end.round_cap;
    state_.hooks.end_condition = [kind, cap](const rules5e::EncounterState& state) -> std::optional<rules5e::EncounterOutcome> {
        std::optional<rules5e::EncounterOutcome> outcome;
        switch (kind) {
        case ScenarioEndKind::Teams: outcome = rules5e::default_end_condition(state); break;
        case ScenarioEndKind::NoPcConscious: outcome = rules5e::end_when_no_pc_conscious(state); break;
        case ScenarioEndKind::NoPcOrNoOpponent: outcome = rules5e::end_when_no_pc_or_no_opponent(state); break;
        }
        if (outcome) return outcome;
        // Round cap: when round_cap != 0 and state.round > round_cap, and the built-in policy
        // returned nothing, the outcome is EndReason::Custom.
        if (cap != 0 && state.round > cap)
            return rules5e::EncounterOutcome{rules5e::EndReason::Custom, rules5e::pc_statuses(state), {}};
        return std::nullopt;
    };
}

uint64_t Combat::log_hash() const {
    CanonicalHasher h;
    h.u32(uint32_t(log_.size()));
    for (const auto& e : log_) {
        const ActionRequest& q = e.step.request;
        h.u32(q.actor);
        h.byte(uint8_t(q.kind));
        h.u32(q.target);
        h.byte(q.attack_index);
        h.i16(q.move_ft);
        h.byte(q.as_bonus_action ? 1 : 0);
        h.byte(q.target_within_5ft ? 1 : 0);
        h.byte(q.leaves_reach ? 1 : 0);
        h.u32(q.feature_id);
        h.byte(uint8_t(q.ready_kind));
        h.u32(q.trigger_id);
        h.byte(q.ranged_hostile_within_5ft ? 1 : 0);
        h.byte(q.beyond_normal_range ? 1 : 0);
        if (q.multiattack != 0) h.byte(q.multiattack);   // folded only when used: older logs hash as before
        if (q.special != 0) { h.byte(0xB5); h.byte(q.special); }   // R-G8 grapple / shove / escape: folded only when set (0xA9 is retired)
        if (q.bonus_option != 0) { h.byte(0xB0); h.byte(q.bonus_option); }   // R-G6 bonus attack option: folded only when set
        if (q.two_handed_grip) { h.byte(0xB6); h.byte(1); }   // R-G7 versatile weapon in two hands: folded only when set
        if (q.sustain) { h.byte(0xB8); h.byte(1); }   // R-G15 Heat Metal sustained with a bonus action: folded only when set
        // 0xBA Font of Magic Flexible Casting (rules #147, VERSION_BUMP_BATCH 7.2o): folded only when flexible != 0.
        if (q.flexible != 0) { h.byte(0xBA); h.byte(q.flexible); h.byte(q.flexible_level); }
        if (q.squeeze != 0) { h.byte(0xC2); h.byte(q.squeeze); }   // SRD Squeezing on a Move (feat/size-space)
        if (q.move_mode != 0) { h.byte(0xC3); h.byte(q.move_mode); }   // feat/move-modes: the speed a Move used
        if (q.jump_ft != 0 || q.jump_kind != 0) {   // 0xE4. jump_kind 0 keeps the u16-only payload (B8).
            h.byte(0xE4);
            h.u16(q.jump_ft);
            if (q.jump_kind != 0) h.byte(q.jump_kind);
        }
        if (q.alt_to != 0) { h.byte(0xD7); h.i16(q.alt_to); }   // altitude PR2: vertical Move delta, only when non-zero
        if (q.command_word != 0) { h.byte(0xC4); h.byte(q.command_word); }   // 7.2v Command's word on a CastSpell: folded only when set
        if (q.has_guess) { h.byte(0xC6); h.i32(q.guess_x); h.i32(q.guess_y); }   // vision 7.2x: guessed tile of a hidden target
        if (q.object_use != 0) { h.byte(0xCB); h.byte(q.object_use); h.i16(q.dc); }   // 7.2y UseObject (Fast Hands): folded only when set
        if (q.curse_option != 0) { h.byte(0xF0); h.byte(q.curse_option); }   // Phase 3 Bestow Curse chooser: only when non-zero
        if (q.mark_ability != 0 || q.move_mark) { h.byte(0xCC); h.byte(q.mark_ability); h.byte(q.move_mark ? 1 : 0); }   // 7.2zc mark: only when set
        if (q.ward_alternate != 0) { h.byte(0xCD); h.u32(q.ward_alternate); }   // 7.2zd Sanctuary ward resolution: only when set
        if (!q.heal_split.empty()) {   // 7.2zd Preserve Life split: only when set
            h.byte(0xCE); h.u32(uint32_t(q.heal_split.size()));
            for (const auto& x : q.heal_split) { h.u32(x.target); h.u32(uint32_t(uint16_t(x.amount))); }
        }
        if (q.avert_gaze) { h.byte(0xBB); h.byte(1); }
        if (q.target_willing) { h.byte(0xDD); h.byte(1); }   // batch 3 vampire spawn Bite willing target: only when set
        if (q.grapple_instead) { h.byte(0xE2); h.byte(1); }  // Tier-A §27 vampire spawn Claws grapple instead: only when set
        if (q.equip_op != 0) {   // 0xD1 (EQUIPMENT.md 4.2, Engine Core): equip request, folded only when equip_op != 0
            h.byte(0xD1); h.byte(q.equip_op); h.u32(q.equip_item); h.byte(q.equip_hand); h.u32(q.equip_to);
            h.byte(q.equip_in_reach ? 1 : 0);
            if (q.equip_op == uint8_t(rules5e::EquipOp::SetLightState)) h.byte(q.equip_state);   // only for op 10
        }   // Petrifying Gaze averting the eyes: folded only when set (gaze_seen is derived, not folded)
        // Small leftovers (rules #111): bit0 haste_action, bit1 reckless, bit2 aggressive; folded only when some bit is set.
        if (const uint8_t lo = uint8_t((q.haste_action ? 1 : 0) | (q.reckless ? 2 : 0) | (q.aggressive ? 4 : 0)); lo != 0) {
            h.byte(0xB3);
            h.byte(lo);
        }
        if (q.innate) h.byte(0xA4);                       // innate CastSpell: folded only when set, under a tag byte
        // 0xB1 (R-G14 per-cast options; also Lesser Restoration's condition_choice): folded only when some option is set.
        if (q.metamagic != 0 || !q.spared.empty() || q.heighten_target != 0 || q.damage_choice != 0 || q.condition_choice != 0) {
            h.byte(0xB1);
            h.byte(q.metamagic);
            h.u32(uint32_t(q.spared.size()));
            for (const auto sp : q.spared) h.u32(sp);
            h.u32(q.heighten_target);
            h.byte(q.damage_choice);
            h.byte(q.condition_choice);
        }
        // 0xCF (7.2ze Blindness/Deafness, `condition: chosen`): the condition the caster picked, only for such spells.
        if (q.kind == rules5e::ActionKind::CastSpell && q.condition_choice != 0)
            if (const rules5e::SpellDef* cd = spell_def(q.spell_id);
                cd && std::size_t(q.condition_choice) <= cd->condition_choices.size()) {
                h.byte(0xCF);
                h.byte(uint8_t(cd->condition_choices[std::size_t(q.condition_choice - 1)]));
            }
        // R-G9: 0xB4 forced_feet / teleport_feet, 0xB2 the teleport destination; each folded only when set.
        if (q.forced_feet != 0 || q.teleport_feet != 0) { h.byte(0xB4); h.u16(q.forced_feet); h.u16(q.teleport_feet); }
        if (q.has_teleport_dest) { h.byte(0xB2); h.i32(q.teleport_x); h.i32(q.teleport_y); }
        if (q.form_archetype != 0) { h.byte(0xBD); h.byte(q.form_archetype); }   // R-G12 form choice: folded only when set
        if (q.has_area_origin) { h.byte(0xC0); h.byte(1); h.i32(q.area_x); h.i32(q.area_y); }   // 7.2t cover: aimed area origin, only when set
        // 0xB7 (R-G11): caller-chosen zone inputs, only when set (membership lists / zone_move_ft are sim-derived, not folded).
        if (q.zone_move != 0 || q.has_zone_dest || !q.zone_excluded.empty()) {
            h.byte(0xB7);
            h.u32(q.zone_move);
            h.byte(q.has_zone_dest ? 1 : 0);
            h.i32(q.zone_x);
            h.i32(q.zone_y);
            h.u32(uint32_t(q.zone_excluded.size()));
            for (const auto zx : q.zone_excluded) h.u32(zx);
        }
        // 0xBC (R-G12 summons, SIM_EVENTS.md): summon_ids, summon_archetypes, summon_tiles, command, command_ids, from the
        // logged request (rules filled the ids), only when one is set.
        if (!q.summon_ids.empty() || !q.summon_archetypes.empty() || !q.summon_tiles.empty() || q.command != 0 || !q.command_ids.empty()) {
            h.byte(0xBC);
            h.u32(uint32_t(q.summon_ids.size()));
            for (const auto id : q.summon_ids) h.u32(id);
            h.u32(uint32_t(q.summon_archetypes.size()));
            for (const auto k : q.summon_archetypes) h.byte(k);
            h.u32(uint32_t(q.summon_tiles.size()));
            for (const auto& t : q.summon_tiles) { h.i32(t.x); h.i32(t.y); }
            h.byte(q.command);
            h.u32(uint32_t(q.command_ids.size()));
            for (const auto id : q.command_ids) h.u32(id);
        }
        // 0xE9: creature targets of a LegendaryAction, in request order. Single targets already fold through `target`.
        // Other kinds do not fold `targets` (that would move existing digests).
        if (q.kind == rules5e::ActionKind::LegendaryAction && !q.targets.empty()) {
            h.byte(0xE9);
            h.u32(uint32_t(q.targets.size()));
            for (const auto id : q.targets) h.u32(id);
        }
        h.byte(q.heal_dice.count);
        h.byte(q.heal_dice.sides);
        h.i16(q.heal_dice.bonus);
        h.byte(e.to ? 1 : 0);
        h.i32(e.to ? e.to->x : 0);
        h.i32(e.to ? e.to->y : 0);
        h.u32(uint32_t(e.step.reactions.size()));
        for (const auto& rr : e.step.reactions) {
            h.u32(rr.window_seq);
            h.byte(uint8_t(rr.trigger));
            h.u32(rr.reactor);
            h.byte(rr.decision.react ? 1 : 0);
            h.byte(rr.decision.option);
        }
    }
    return h.value();
}

void Combat::apply_gust() {
    if (!spells_) return;
    std::vector<rules5e::ActiveZone> gusts;
    for (const auto& z : state_.zones) {
        const rules5e::SpellDef* d = spells_->find(z.spell_id);
        if (d && rules5e::zone_blast_line(d->zone)) gusts.push_back(z);
    }
    if (gusts.empty()) {
        for (auto& m : state_.zones) {
            const rules5e::SpellDef* d = spells_->find(m.spell_id);
            if (d && d->zone.gas_or_vapor) m.gust_round = 0;
        }
        return;
    }
    auto covered = [&](Vec2i t) {
        for (const auto& g : gusts) if (zone_covers(g, t)) return true;
        return false;
    };
    std::vector<uint32_t> drop;
    for (const auto& z : state_.zones) {
        const rules5e::SpellDef* d = spells_->find(z.spell_id);
        if (!d) continue;
        // The loader sets gas_or_vapor from the spell's own description. The name is not used.
        if (!d->zone.gas_or_vapor) continue;
        bool hit = false;
        for (Vec2i t : zone_tiles(z)) if (covered(t)) { hit = true; break; }
        rules5e::ActiveZone* live = nullptr;
        for (auto& m : state_.zones) if (m.zone_id == z.zone_id) live = &m;
        if (!live) continue;
        if (!hit) { live->gust_round = 0; continue; }
        // The zone record has no tile mask, so any covered tile disperses the whole zone.
        // Fog Cloud's text disperses it at once. Stinking Cloud's text waits 1 round of strong wind.
        if (d->zone.strong_wind_after_round) {
            if (live->gust_round == 0) live->gust_round = state_.round;
            else if (state_.round > live->gust_round) drop.push_back(z.zone_id);
        } else {
            drop.push_back(z.zone_id);
        }
    }
    for (uint32_t id : drop) {
        std::vector<rules5e::Event> ev;
        rules5e::disperse_zone(state_, id, ev);
        for (const rules5e::Event& e : ev) push_rules_event(e, nullptr);
    }
}

bool Combat::blast_line_aim(CombatantId actor, Vec2i aim, int& dir_x, int& dir_y, std::string* err) const {
    auto fail = [&](const char* m) { if (err) *err = m; return false; };
    if (!grid_.in_bounds(aim)) return fail("aim tile out of bounds");
    const Spot cs = spot(actor);
    if (aim.x >= cs.p.x && aim.x < cs.p.x + cs.n && aim.y >= cs.p.y && aim.y < cs.p.y + cs.n)
        return fail("aim must differ from the caster's tile");
    // A Large footprint has more than one tile. The aim is a ray when it lies on one of the
    // eight grid directions from any tile of that footprint, and every such tile names the same ray.
    bool found = false;
    dir_x = 0;
    dir_y = 0;
    for (int y = 0; y < cs.n; ++y) {
        for (int x = 0; x < cs.n; ++x) {
            const int dx = aim.x - (cs.p.x + x), dy = aim.y - (cs.p.y + y);
            const int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
            const bool ray = (dx == 0 && dy != 0) || (dy == 0 && dx != 0) || (dx != 0 && dy != 0 && adx == ady);
            if (!ray) continue;
            const int sx = (dx > 0) - (dx < 0), sy = (dy > 0) - (dy < 0);
            if (found && (sx != dir_x || sy != dir_y))
                return fail("zone: a blast line aims along one of the eight grid directions");
            found = true;
            dir_x = sx;
            dir_y = sy;
        }
    }
    if (!found) return fail("zone: a blast line aims along one of the eight grid directions");
    return true;
}

// ---- R-G11 zones (VERSION_BUMP_BATCH 7.2l hand-off, ZONES_AURAS.md §3) ----
bool Combat::zone_spec_anchor_creature(const rules5e::ActiveZone& z) const {
    const rules5e::SpellDef* d = spells_ ? spells_->find(z.spell_id) : nullptr;
    return d && d->zone.anchor == rules5e::ZoneAnchor::Creature;
}

bool Combat::zone_covers(const rules5e::ActiveZone& z, Vec2i tile, const Spot* owner_at, const Vec2i* anchor_at) const {
    const rules5e::SpellDef* d = spells_ ? spells_->find(z.spell_id) : nullptr;
    if (!d || d->kind != rules5e::SpellEffectKind::Zone || z.ring) return false;
    const int sz = int(z.size_ft != 0 ? z.size_ft : d->zone.size_ft) / kFeetPerTile;
    const AreaShape shape = d->zone.shape;
    if (d->zone.anchor == rules5e::ZoneAnchor::Creature) {
        if (!rules5e::find(state_, z.owner)) return false;
        const Spot o = owner_at ? *owner_at : spot(z.owner);
        if (rules5e::zone_blast_line(d->zone)) {
            if (z.dir_x == 0 && z.dir_y == 0) return false;
            if (!grid_.in_bounds(tile)) return false;
            if (tile.x >= o.p.x && tile.x < o.p.x + o.n && tile.y >= o.p.y && tile.y < o.p.y + o.n) return false;
            // §87 raster. Absolute grid directions only, and only when dir != 0. No RNG and no iteration order.
            // Cardinal cross band is {mid, mid+1}, mid = p + (n-1)/2, the extra column toward +x/+y.
            // Diagonal second chain is one tile back along x toward the caster: R = L + (-dx, 0).
            const int px = o.p.x, py = o.p.y, n = o.n;
            const int dx = int(z.dir_x), dy = int(z.dir_y);
            const int length = int(d->zone.length_ft) / kFeetPerTile;
            const int mid_x = px + (n - 1) / 2, mid_y = py + (n - 1) / 2;
            bool shaped = false;
            if (dx != 0 && dy == 0) {
                const bool along = dx > 0 ? (tile.x >= px + n && tile.x < px + n + length)
                                          : (tile.x >= px - length && tile.x <= px - 1);
                shaped = along && (tile.y == mid_y || tile.y == mid_y + 1);
            } else if (dy != 0 && dx == 0) {
                const bool along = dy > 0 ? (tile.y >= py + n && tile.y < py + n + length)
                                          : (tile.y >= py - length && tile.y <= py - 1);
                shaped = along && (tile.x == mid_x || tile.x == mid_x + 1);
            } else if (dx != 0 && dy != 0) {
                Vec2i corner{px, py};   // NW
                if (dx > 0 && dy < 0) corner = {px + n - 1, py};                 // NE
                else if (dx > 0 && dy > 0) corner = {px + n - 1, py + n - 1};    // SE
                else if (dx < 0 && dy > 0) corner = {px, py + n - 1};            // SW
                for (int k = 1; k <= length && !shaped; ++k) {
                    const Vec2i lead{corner.x + k * dx, corner.y + k * dy};
                    const Vec2i side{lead.x - dx, lead.y};
                    shaped = tile == lead || tile == side;
                }
            }
            if (!shaped) return false;
            for (int y = 0; y < o.n; ++y)
                for (int x = 0; x < o.n; ++x)
                    if (grid_.line_of_sight({o.p.x + x, o.p.y + y}, tile)) return true;
            return false;
        }
        const int dist = rect_distance(o.p, o.n, tile, 1);
        if (shape == AreaShape::Sphere || shape == AreaShape::Cylinder) return dist <= sz;
        if (shape == AreaShape::Cube) return dist <= sz / 2;
        return false;
    }
    if (!z.has_anchor_tile && !anchor_at) return false;
    const Vec2i a = anchor_at ? *anchor_at : Vec2i{z.anchor_x, z.anchor_y};
    // §86: n >= 1 is the released footprint. Radius reaches `sz` tiles past every edge. n == 0 stays one tile.
    if (z.anchor_n >= 1 && (shape == AreaShape::Sphere || shape == AreaShape::Cylinder))
        return rect_distance(a, int(z.anchor_n), tile, 1) <= sz;
    if (shape == AreaShape::Sphere || shape == AreaShape::Cylinder) return std::max(std::abs(tile.x - a.x), std::abs(tile.y - a.y)) <= sz;
    if (shape == AreaShape::Cube) {
        const int lo = -((sz - 1) / 2), hi = sz / 2;
        return tile.x >= a.x + lo && tile.x <= a.x + hi && tile.y >= a.y + lo && tile.y <= a.y + hi;
    }
    return false;   // walls (Line) are not modelled yet
}

std::vector<Vec2i> Combat::zone_tiles(const rules5e::ActiveZone& z) const {
    std::vector<Vec2i> tiles;
    const rules5e::SpellDef* def = spell_def(z.spell_id);
    if (!def || def->kind != rules5e::SpellEffectKind::Zone || z.ring) return tiles;
    const int sz = int(z.size_ft != 0 ? z.size_ft : def->zone.size_ft) / kFeetPerTile;
    int min_x = 0, max_x = -1, min_y = 0, max_y = -1;
    if (def->zone.anchor == rules5e::ZoneAnchor::Creature) {
        if (!rules5e::find(state_, z.owner)) return tiles;
        const Vec2i op = pos(z.owner);
        const int on = footprint_size(z.owner);
        const int pad = rules5e::zone_blast_line(def->zone) ? int(def->zone.length_ft) / kFeetPerTile + int(def->zone.width_ft) / kFeetPerTile + 1
                      : (def->zone.shape == AreaShape::Cube) ? sz / 2 : sz;
        min_x = op.x - pad;
        max_x = op.x + on - 1 + pad;
        min_y = op.y - pad;
        max_y = op.y + on - 1 + pad;
    } else {
        if (!z.has_anchor_tile) return tiles;
        const Vec2i a{z.anchor_x, z.anchor_y};
        if (z.anchor_n >= 1 && (def->zone.shape == AreaShape::Sphere || def->zone.shape == AreaShape::Cylinder)) {
            const int n = int(z.anchor_n);
            min_x = a.x - sz;
            max_x = a.x + n - 1 + sz;
            min_y = a.y - sz;
            max_y = a.y + n - 1 + sz;
        } else if (def->zone.shape == AreaShape::Sphere || def->zone.shape == AreaShape::Cylinder) {
            min_x = a.x - sz;
            max_x = a.x + sz;
            min_y = a.y - sz;
            max_y = a.y + sz;
        } else if (def->zone.shape == AreaShape::Cube) {
            const int lo = -((sz - 1) / 2), hi = sz / 2;
            min_x = a.x + lo;
            max_x = a.x + hi;
            min_y = a.y + lo;
            max_y = a.y + hi;
        } else {
            return tiles;   // walls (Line) are not modelled yet
        }
    }
    for (int y = min_y; y <= max_y; ++y)
        for (int x = min_x; x <= max_x; ++x)
            if (zone_covers(z, {x, y})) tiles.push_back({x, y});
    return tiles;
}

bool Combat::zone_holds(const rules5e::ActiveZone& z, CombatantId, Spot at, bool completely, const Spot* owner_at,
                        const Vec2i* anchor_at) const {
    bool any = false, all = true;
    for (int y = 0; y < at.n; ++y)
        for (int x = 0; x < at.n; ++x) {
            const bool in = zone_covers(z, {at.p.x + x, at.p.y + y}, owner_at, anchor_at);
            any = any || in;
            all = all && in;
        }
    return completely ? all : any;
}

void Combat::zone_lists(CombatantId mover, Spot from, Spot to, rules5e::ActionRequest& q) const {
    q.zones_entered.clear(); q.zones_left.clear(); q.zones_within.clear();
    for (const auto& z : state_.zones) {   // creation order = ascending ids
        if (z.owner == mover && zone_spec_anchor_creature(z)) continue;   // its own aura moves with it
        const bool was = zone_holds(z, mover, from, false), is = zone_holds(z, mover, to, false);
        if (!was && is) q.zones_entered.push_back(z.zone_id);
        else if (was && !is) q.zones_left.push_back(z.zone_id);
        else if (was && is) q.zones_within.push_back(z.zone_id);
    }
}

std::vector<rules5e::ZoneChange> Combat::zone_changes_for(CombatantId mover, Spot from, Spot to, uint32_t moved_zone,
                                                          const Vec2i* anchor_to) const {
    std::vector<rules5e::ZoneChange> out;
    for (const auto& z : state_.zones) {
        const bool aura = z.owner == mover && zone_spec_anchor_creature(z) && (from.p != to.p);
        const bool moved = moved_zone != 0 && z.zone_id == moved_zone && anchor_to;
        if (!aura && !moved) continue;
        for (const auto& k : state_.combatants) {
            if (k.id == z.owner || k.dead) continue;
            const Spot ks = spot(k.id);
            const bool was = zone_holds(z, k.id, ks, false);
            const bool is = aura ? zone_holds(z, k.id, ks, false, &to) : zone_holds(z, k.id, ks, false, nullptr, anchor_to);
            if (was != is) out.push_back({k.id, z.zone_id, is});
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const rules5e::ZoneChange& x, const rules5e::ZoneChange& y) {
        return x.zone_id != y.zone_id ? x.zone_id < y.zone_id : x.creature < y.creature;
    });
    return out;
}

std::vector<Vec2i> Combat::legal_zone_tiles(CombatantId actor, const rules5e::SpellDef& def, uint32_t zone_move) const {
    std::vector<Vec2i> out;
    if (def.kind != rules5e::SpellEffectKind::Zone || def.zone.anchor != rules5e::ZoneAnchor::Point || !rules5e::find(state_, actor)) return out;
    const Spot cs = spot(actor);
    if (zone_move != 0) {
        const rules5e::ActiveZone* z = rules5e::find_zone(state_, zone_move);
        if (!z || !z->has_anchor_tile || z->owner != actor || z->spell_id != def.id) return out;
        const int r = int(def.zone.move_ft) / kFeetPerTile;
        for (int y = z->anchor_y - r; y <= z->anchor_y + r; ++y)
            for (int x = z->anchor_x - r; x <= z->anchor_x + r; ++x)
                if (grid_.in_bounds({x, y}) && Vec2i{x, y} != Vec2i{z->anchor_x, z->anchor_y}) out.push_back({x, y});
        return out;
    }
    const int r = int(def.range_ft) / kFeetPerTile;
    for (int y = cs.p.y - r; y <= cs.p.y + cs.n - 1 + r; ++y)
        for (int x = cs.p.x - r; x <= cs.p.x + cs.n - 1 + r; ++x) {
            const Vec2i t{x, y};
            if (!grid_.in_bounds(t) || rect_distance(cs.p, cs.n, t, 1) > r) continue;
            if (!los_spots(cs, Spot{t, 1})) continue;
            if (def.zone.unoccupied && occupant_at(t, 0)) continue;   // Phase 2.3 Flaming Sphere: an unoccupied space
            out.push_back(t);
        }
    return out;
}

// ---- altitude PR2 ----
int Combat::abs_height_ft(CombatantId id) const {
    const auto* c = rules5e::find(state_, id);
    return grid_.footprint_ground_ft(pos(id), footprint_size(id)) + (c ? int(c->alt_ft) : 0);
}
int Combat::abs_height_at(CombatantId id, Vec2i anchor, int alt_delta_ft) const {
    if (anchor == pos(id)) return abs_height_ft(id) + alt_delta_ft;
    const auto* c = rules5e::find(state_, id);
    const int g = grid_.footprint_ground_ft(anchor, footprint_size(id));
    // An airborne mover keeps its absolute height (step_altitude), never below the new ground; others follow the ground.
    if (airborne(id)) return std::max(abs_height_ft(id), g) + alt_delta_ft;
    return g + (c ? int(c->alt_ft) : 0) + alt_delta_ft;
}
int Combat::moving_abs_height(CombatantId id, Vec2i anchor) const {
    const bool resolving = step_to_ && id == rules5e::turn_body(state_);
    int delta = resolving ? int(step_alt_) : 0;
    // A legendary walk leaves legendary_alt_ at 0, so this adds nothing and the height is the old one.
    if (delta == 0 && legendary_alt_ != 0 && id == legendary_mover_) delta = int(legendary_alt_);
    return abs_height_at(id, anchor, delta);
}
bool Combat::airborne(CombatantId id) const {
    const auto* c = rules5e::find(state_, id);
    return c && c->alt_ft > 0 && c->fly_speed() > 0 && !c->has(rules5e::Condition::Prone);   // PR4: a granted fly speed counts
}
bool Combat::burrowed(CombatantId id) const {
    const auto* c = rules5e::find(state_, id);
    return c && c->alt_ft < 0 && c->burrow_ft > 0 && !grid_.water(pos(id));
}
bool Combat::underwater(CombatantId id) const {
    // Engine Core's rule: every footprint tile is water, and the feet are at or below the surface.
    if (!rules5e::find(state_, id)) return false;
    if (abs_height_ft(id) > 0) return false;
    const int n = std::max(1, footprint_size(id));
    const Vec2i a = pos(id);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (!grid_.water({a.x + x, a.y + y})) return false;
    return true;
}
bool Combat::on_climb_wall(Vec2i anchor, int fp) const {
    bool wall = false, floor = false;
    for (int dy = 0; dy < std::max(fp, 1); ++dy)
        for (int dx = 0; dx < std::max(fp, 1); ++dx) {
            const Vec2i t{anchor.x + dx, anchor.y + dy};
            if (grid_.walkable(t)) floor = true;
            else if (grid_.climbable(t)) wall = true;
        }
    return wall && !floor;
}
std::vector<Vec2i> Combat::occupied_except(CombatantId id, int abs_ft) const {
    std::vector<Vec2i> out;
    bool mover_swarm = false;
    for (const auto& s : slots_) if (s.id == id) mover_swarm = s.archetype->swarm;
    const int n = footprint_size(id);
    for (const auto& s : slots_) {
        const auto* c = rules5e::find(state_, s.id);
        if (s.id == id || !c || c->dead || c->possessing != 0 || s.archetype->swarm || mover_swarm) continue;
        if (swallow_container(s.id)) continue;   // C-T T9 / E-C1: no tile of its own
        if (!spans_overlap(abs_ft, n, abs_height_ft(s.id), footprint_size(s.id))) continue;
        for (Vec2i t : footprint_tiles(s.id)) out.push_back(t);
    }
    return out;
}
std::vector<Vec2i> Combat::path_for(CombatantId id, Vec2i from, const std::vector<Vec2i>& goals, int footprint) const {
    const MoveCaps caps = caps_of(id);
    if (airborne(id)) {
        const int abs_ft = abs_height_ft(id);
        return grid_.path(from, goals, occupied_except(id, abs_ft), footprint, caps, abs_ft);
    }
    if (burrowed(id)) return grid_.path(from, goals, occupied_except(id, abs_height_ft(id)), footprint, caps, kPathBurrowed);
    return grid_.path(from, goals, occupied_except(id), footprint, caps);
}
void Combat::step_altitude(const rules5e::ActionRequest& q, int from_ground_ft, int from_abs_ft, bool was_airborne) {
    const auto* c = rules5e::find(state_, q.actor);
    if (!c) return;
    if (q.alt_to != 0) { set_altitude(q.actor, int16_t(c->alt_ft + q.alt_to), kAltMove); return; }
    const int alt0 = c->alt_ft;
    // A fall: alt_ft ends at 0 on the new ground. The event is emitted even when alt was already 0 (a walker).
    // Then the SRD falling damage (rules5e::fall: 1d6 per 10 ft, max 20d6, lands prone).
    auto land = [&](int drop) {
        falls_.push_back({q.actor, drop});
        if (!set_altitude(q.actor, 0, kAltFall)) {
            SimEvent e;
            e.kind = SimEvent::Kind::AltitudeChanged;
            e.actor = q.actor;
            e.tile = pos(q.actor);
            e.rules.a = 0;
            e.rules.b = kAltFall;
            events_.push_back(e);
        }
        std::vector<rules5e::Event> fev;
        rules5e::fall(state_, q.actor, drop, fev);
        apply_rules_events(fev);
    };
    if (was_airborne) {
        if (!grid_.has_ground()) return;   // flat maps: an airborne step does not change alt_ft
        const int g1 = grid_.footprint_ground_ft(pos(q.actor), footprint_size(q.actor));
        set_altitude(q.actor, int16_t(std::max(0, from_abs_ft - g1)), kAltMove);
        return;
    }
    if (alt0 < 0) return;   // swimming / burrowing: the step keeps its depth
    if (alt0 > 0) {         // climbing: keep alt_ft on a wall; leaving it lands or falls
        const int fp = footprint_size(q.actor);
        const Vec2i at = pos(q.actor);
        if (on_climb_wall(at, fp)) return;
        const int g1 = grid_.has_ground() ? grid_.footprint_ground_ft(at, fp) : 0;
        const int drop = from_abs_ft - g1;
        if (drop > kWalkableStepFt) land(drop);
        else set_altitude(q.actor, 0, kAltMove);
        return;
    }
    if (!grid_.has_ground()) return;   // chunk@1 / chunk@2 maps are flat: alt_ft is unchanged by a step
    const int g1 = grid_.footprint_ground_ft(pos(q.actor), footprint_size(q.actor));
    const int drop = from_ground_ft - g1;
    if (drop <= kWalkableStepFt) return;
    const MoveCaps caps = caps_of(q.actor);
    if (caps.fly && !c->has(rules5e::Condition::Prone)) { set_altitude(q.actor, int16_t(drop), kAltMove); return; }
    land(drop);
}

MoveCaps Combat::caps_of(CombatantId id) const {
    MoveCaps m;
    if (const auto* c = rules5e::find(state_, id)) { m.fly = c->fly_speed() > 0; m.swim = c->swim_ft > 0; m.climb = c->climb_ft > 0; m.burrow = c->burrow_ft > 0; }
    return m;
}

// feat/move-modes: the move mode for one step (0 walk, 1 fly, 2 swim, 3 climb, 4 burrow while burrowed), 0xFF when no fitting speed has `cost`
// feet left, 0xFE when only flight fits and the mover is prone. The terrain picks the speed: open air needs flight; a
// destination that is on_climb_wall (climbable, and no walkable tile) uses a climb speed, else flight, else walking
// (extra cost already priced); a rise of more than 5 ft is a climb too; water likewise with a swim speed.
// On plain ground the walking speed, or flight when walking has too little left.
uint8_t Combat::step_mode(CombatantId mover, Vec2i from, Vec2i to, int cost, int fp_in) const {
    const auto* c = rules5e::find(state_, mover);
    if (!c) return 0xFF;
    const int fp = fp_in > 0 ? fp_in : footprint_size(mover);
    bool air = false, water = false;
    for (int dy = 0; dy < fp; ++dy)
        for (int dx = 0; dx < fp; ++dx) {
            const Vec2i t{to.x + dx, to.y + dy};
            if (fp > 1 && t.x >= from.x && t.x < from.x + fp && t.y >= from.y && t.y < from.y + fp) continue;
            if (grid_.open_air(t)) air = true;
            else if (grid_.water(t)) water = true;
        }
    const bool climb = on_climb_wall(to, fp);   // the whole destination, same predicate as subject_grounded
    std::vector<uint8_t> order;
    int g_from = grid_.footprint_ground_ft(from, fp);
    const int g_to = grid_.footprint_ground_ft(to, fp);
    if (c->alt_ft > 0 && !airborne(mover) && !burrowed(mover)) g_from += int(c->alt_ft);   // a climber's feet, not the wall's base
    const bool high = grid_.has_ground() && ledge_ft(g_from, g_to) > kWalkableStepFt;
    if (airborne(mover)) order = {1};   // altitude PR2: an airborne flyer keeps flying
    else if (burrowed(mover)) order = {4};   // altitude PR2: a burrowed mover tunnels on its burrow speed
    else if (air) order = {1};
    else if (climb || high) order = {3, 1, 0};   // altitude PR2: a rise of more than 5 ft is a climb
    else if (water) order = {2, 1, 0};
    else order = {0, 1};
    const bool prone = c->has(rules5e::Condition::Prone);
    bool fly_blocked = false;
    for (uint8_t m : order) {
        if (m == 1 && prone) { fly_blocked = true; continue; }
        const int allow = rules5e::move_allowance(state_, *c, m);
        if (allow < 0) continue;
        if (cost <= allow) return m;   // crawling / dragging multipliers: the rules' check (as before)
    }
    return fly_blocked && air ? 0xFE : 0xFF;
}

int Combat::step_cost_ft(CombatantId mover, Vec2i from, Vec2i to) const { return step_cost_ft(mover, from, to, footprint_size(mover)); }
int Combat::step_cost_ft(CombatantId mover, Vec2i from, Vec2i to, int fp, bool through_creature) const {
    const MoveCaps caps = caps_of(mover);
    // altitude PR2: an airborne flyer ignores difficult tiles and other creatures' space (zones still apply).
    // A burrowed mover tunnels at 5 ft per tile the same way (feat/rules-burrow-speed; zones still apply).
    const bool air = airborne(mover) || burrowed(mover);
    bool difficult = through_creature && !air, halve = false, zoned = false;
    if (!state_.zones.empty() && spells_)
        for (const auto& z : state_.zones) {
            const rules5e::SpellDef* d = spells_->find(z.spell_id);
            if (!d || !(d->zone.flags & (rules5e::kZoneDifficult | rules5e::kZoneHalveSpeed))) continue;
            if (std::binary_search(z.excluded.begin(), z.excluded.end(), mover)) continue;
            if (!zone_holds(z, mover, Spot{to, fp}, false)) continue;
            zoned = true;
            difficult = difficult || (d->zone.flags & rules5e::kZoneDifficult);
            halve = halve || (d->zone.flags & rules5e::kZoneHalveSpeed);
        }
    // §87: closer is measured to the caster's whole footprint, and only when the mover starts the step in the line.
    // The line is read from the caster's live footprint. This flag is not difficult terrain.
    bool gust_closer = false;
    if (!state_.zones.empty() && spells_)
        for (const auto& z : state_.zones) {
            const rules5e::SpellDef* d = spells_->find(z.spell_id);
            if (!d || !rules5e::zone_blast_line(d->zone) || z.owner == mover) continue;
            if (!zone_holds(z, mover, Spot{from, fp}, false)) continue;
            const Spot owner = spot(z.owner);
            const int before = rect_distance(from, fp, owner.p, owner.n);
            const int after = rect_distance(to, fp, owner.p, owner.n);
            if (after < before) gust_closer = true;
        }
    int cost = 0;
    if (!difficult) {
        cost = air ? kFeetPerTile : grid_.move_cost_ft(from, to, fp, caps);   // feat/move-modes: water / climb / open air
    } else {
        // Difficult terrain (a zone, another creature's space, a difficult tile) is +1 ft per ft once: it never stacks with
        // itself, but it stacks with swimming without a swim speed (+1 ft per ft), priced per newly entered tile: plain water
        // under a zone or a creature is 5 + 5 + 5 = 15 ft (SRD 5.1 Movement). Swimmers and flyers pay 10.
        for (int ty = 0; ty < fp; ++ty)
            for (int tx = 0; tx < fp; ++tx) {
                const Vec2i t{to.x + tx, to.y + ty};
                const bool was_inside = fp > 1 && t.x >= from.x && t.x < from.x + fp && t.y >= from.y && t.y < from.y + fp;
                if (was_inside) continue;
                int tile = 0;
                if (air) {
                    tile = 2 * kFeetPerTile;   // a zone's difficult terrain only
                } else if (!grid_.walkable(t)) {
                    tile = std::max(grid_.tile_cost_ft(t, caps), 2 * kFeetPerTile);
                } else {
                    const int base = grid_.step_cost_ft(t);
                    const int swim_extra = (grid_.water(t) && !caps.swim && !caps.fly) ? base : 0;   // as Grid::tile_cost_ft
                    tile = std::max(base, 2 * kFeetPerTile) + swim_extra;
                }
                cost = std::max(cost, tile);
            }
    }
    if (halve) cost *= 2;
    if (zoned) cost = std::min(cost, 20);
    // Gust of Wind: 2 feet per foot when moving closer. Difficult terrain's extra foot is already in `cost`, so a
    // closer step through difficult terrain adds one more foot per foot and is not capped back to 2.
    if (gust_closer) {
        // A plain step is 5 and becomes 10. A difficult tile or zone is already 10, and becomes 15.
        // Doubling a cost that already includes difficult terrain would charge 20.
        if (cost <= kFeetPerTile) cost *= 2;
        else cost += kFeetPerTile;
    }
    // altitude PR2 (chunk@3 ground; 0 on flat maps): a step up of 5 ft or less and descending are free (grid.hpp step_cost_ft);
    // an airborne flyer pays only for ground that rises above its absolute height.
    if (grid_.has_ground()) {
        const int g0 = grid_.footprint_ground_ft(from, fp);
        const int g1 = grid_.footprint_ground_ft(to, fp);
        const auto* mc = rules5e::find(state_, mover);
        const bool climbing = mc && mc->alt_ft > 0 && !airborne(mover) && !burrowed(mover);
        if (burrowed(mover)) {}   // stays at its depth below the ground: no ledge cost
        else if (airborne(mover)) cost += std::max(0, g1 - abs_height_ft(mover));
        else if (climbing) {
            // Along a wall the tile cost is the whole price. Leaving it, a rise of the new ground more than 5 ft
            // above the climber's feet is a climb; a drop (including a fall) is free.
            if (!on_climb_wall(to, fp)) {
                const int abs0 = g0 + int(mc->alt_ft);
                if (g1 - abs0 > kWalkableStepFt) cost += eng::sim::step_cost_ft(abs0, g1, caps);
            }
        } else cost += eng::sim::step_cost_ft(g0, g1, caps);
    }
    return cost;
}

// ---- R-G9 forced movement / teleport (FORCED_MOVEMENT.md §3) ----
void Combat::clear_forced() {
    forced_placed_.clear();
    forced_alt_.clear();
}
bool Combat::space_free(CombatantId id, Vec2i t) const {
    const int fp = footprint_size(id);
    if (!grid_.footprint_walkable(t, fp)) return false;
    const auto occ = occupied_except(id);
    for (int dy = 0; dy < fp; ++dy)
        for (int dx = 0; dx < fp; ++dx)
            if (std::find(occ.begin(), occ.end(), Vec2i{t.x + dx, t.y + dy}) != occ.end()) return false;
    return true;
}
Combat::LedgeAdj Combat::ledge_adjust(CombatantId id, Vec2i from, Vec2i to) const {
    LedgeAdj a;
    if (!grid_.has_ground()) return a;
    const auto* c = rules5e::find(state_, id);
    if (!c || c->alt_ft < 0) return a;                 // swimming / burrowing: depth unchanged
    const int fp = footprint_size(id);
    const int g0 = grid_.footprint_ground_ft(from, fp);
    const int g1 = grid_.footprint_ground_ft(to, fp);
    if (airborne(id)) {                                // keep absolute height; rising ground lands at 0, no damage
        const int neu = std::max(0, (g0 + int(c->alt_ft)) - g1);
        if (neu != int(c->alt_ft)) { a.set_alt = true; a.alt_ft = int16_t(neu); }
        return a;
    }
    if (c->alt_ft > 0) {                               // climbing: stay on a wall; otherwise land or fall
        if (on_climb_wall(to, fp)) return a;
        const int drop = (g0 + int(c->alt_ft)) - g1;
        if (drop > kWalkableStepFt) a.fell_ft = uint16_t(drop);
        else { a.set_alt = true; a.alt_ft = 0; }
        return a;
    }
    const int drop = g0 - g1;                          // on the ground (alt_ft == 0)
    if (drop <= kWalkableStepFt) return a;             // a short drop or a rise: stand on the new ground
    if (caps_of(id).fly && !c->has(rules5e::Condition::Prone)) {
        a.set_alt = true;                              // step off and fly: absolute height kept, no falling damage
        a.alt_ft = int16_t(drop);
        return a;
    }
    a.fell_ft = uint16_t(drop);
    return a;
}
void Combat::note_ledge(CombatantId id, Vec2i from, Vec2i to, rules5e::ForcedMoveResult& res) {
    const LedgeAdj adj = ledge_adjust(id, from, to);
    if (adj.fell_ft > 0) res.fell_ft = adj.fell_ft;
    if (adj.set_alt) forced_alt_.push_back({id, adj.alt_ft});
}
rules5e::ForcedMoveResult Combat::resolve_forced(const rules5e::ForcedMoveQuery& q) {
    rules5e::ForcedMoveResult res;
    if (shove_actor_ != 0 && q.source == shove_actor_ && q.mover == shove_target_ && !q.teleport) {
        res.feet_moved = q.feet;   // EC #104's shove placement stays in complete(); report the 5 ft as before
        // Same dest complete() will use. Altitude only when that tile is free; a blocked shove still reports the 5 ft.
        const Vec2i sp = pos(q.source), tp = pos(q.mover);
        const Vec2i d{(tp.x > sp.x) - (tp.x < sp.x), (tp.y > sp.y) - (tp.y < sp.y)};
        const Vec2i dest{tp.x + d.x, tp.y + d.y};
        if ((d.x != 0 || d.y != 0) && space_free(q.mover, dest)) note_ledge(q.mover, tp, dest, res);
        return res;
    }
    auto commit = [this](CombatantId id, Vec2i t) {
        if (TilePos* p = reg_->get<TilePos>(entity(id))) { p->x = t.x; p->y = t.y; }
        forced_placed_.push_back({id, t});
    };
    const Vec2i start = pos(q.mover);
    if (q.teleport) {
        if (!q.has_dest) { forced_placed_.push_back({q.mover, start}); return res; }
        commit(q.mover, {q.dest_x, q.dest_y});   // validated at submit
        res.feet_moved = q.feet;
        const Spot before{start, footprint_size(q.mover)}, after{Vec2i{q.dest_x, q.dest_y}, footprint_size(q.mover)};
        for (const auto& z : state_.zones) {   // R-G11: a teleport reports entered / left only
            if (z.owner == q.mover && zone_spec_anchor_creature(z)) continue;
            const bool was = zone_holds(z, q.mover, before, false), is = zone_holds(z, q.mover, after, false);
            if (!was && is) res.zones_entered.push_back(z.zone_id);
            if (was && !is) res.zones_left.push_back(z.zone_id);
        }
    } else {
        // direction: sign of (mover centre - source centre) in doubled coordinates; pull negates; overlap: +x
        const Spot ms = spot(q.mover), ss = spot(q.source);
        const int dx2 = (2 * ms.p.x + ms.n) - (2 * ss.p.x + ss.n), dy2 = (2 * ms.p.y + ms.n) - (2 * ss.p.y + ss.n);
        Vec2i d{(dx2 > 0) - (dx2 < 0), (dy2 > 0) - (dy2 < 0)};
        if (d.x == 0 && d.y == 0) d = {1, 0};
        if (q.mode == 2) d = {-d.x, -d.y};
        if (q.dir_x != 0 || q.dir_y != 0) d = {q.dir_x, q.dir_y};   // B10: the d8 direction, not away-from-centre
        const int fp = ms.n;
        const auto occ = occupied_except(q.mover);
        Vec2i cur = start;
        const int steps = int(q.feet) / kFeetPerTile;
        int moved = 0;
        std::vector<Vec2i> walked{start};
        for (; moved < steps; ++moved) {
            const Vec2i nx{cur.x + d.x, cur.y + d.y};
            if (q.impact_per_ft > 0) {   // B10: the source's tiles are the whirlwind, not a wall and not a creature
                if (!grid_.footprint_walkable(nx, fp)) { res.struck_object = true; break; }
                CombatantId struck = 0;
                for (int yy = 0; yy < fp; ++yy)
                    for (int xx = 0; xx < fp; ++xx) {
                        const CombatantId o = occupant_at({nx.x + xx, nx.y + yy}, q.mover);
                        if (o != 0 && o != q.source && (struck == 0 || o < struck)) struck = o;
                    }
                if (struck != 0) { res.struck = struck; break; }
            } else if (q.clear_of_source) {   // B11: leave the source's space. Its tiles are not a wall.
                bool free = grid_.footprint_walkable(nx, fp);
                for (int yy = 0; yy < fp && free; ++yy)
                    for (int xx = 0; xx < fp && free; ++xx) {
                        const CombatantId o = occupant_at({nx.x + xx, nx.y + yy}, q.mover);
                        if (o != 0 && o != q.source) free = false;
                    }
                if (!free) break;
                cur = nx;
                walked.push_back(cur);
                const bool overlap = cur.x < ss.p.x + ss.n && ss.p.x < cur.x + fp && cur.y < ss.p.y + ss.n && ss.p.y < cur.y + fp;
                if (!overlap) { ++moved; break; }   // this step counts; the for-increment does not run
                continue;
            } else {
                bool free = grid_.footprint_walkable(nx, fp);
                for (int yy = 0; yy < fp && free; ++yy)
                    for (int xx = 0; xx < fp && free; ++xx)
                        free = std::find(occ.begin(), occ.end(), Vec2i{nx.x + xx, nx.y + yy}) == occ.end();
                if (!free) break;
            }
            cur = nx;
            walked.push_back(cur);
        }
        // R-G11 (Q7): membership per tile walked; zones_within repeats a zone once per further 5 ft inside it.
        for (const auto& z : state_.zones) {
            if (z.owner == q.mover && zone_spec_anchor_creature(z)) continue;
            bool entered = false, left = false;
            for (std::size_t i = 1; i < walked.size(); ++i) {
                const bool was = zone_holds(z, q.mover, Spot{walked[i - 1], fp}, false), is = zone_holds(z, q.mover, Spot{walked[i], fp}, false);
                if (!was && is) entered = true;
                if (was && !is) left = true;
                if (was && is) res.zones_within.push_back(z.zone_id);
            }
            if (entered) res.zones_entered.push_back(z.zone_id);
            if (left) res.zones_left.push_back(z.zone_id);
        }
        res.feet_moved = uint16_t(moved * kFeetPerTile);
        res.stopped_short = moved < steps;
        // A drop of more than 5 ft: a non-flyer on the ground falls (fell_ft; rules lands it). A flyer that can fly
        // becomes airborne at that drop (applied in complete, cause kAltForced). Already airborne: absolute height kept.
        if (moved > 0) note_ledge(q.mover, start, cur, res);
        if (moved > 0) commit(q.mover, cur);
        else forced_placed_.push_back({q.mover, start});
    }
    // grapples (either direction) no longer within 5 ft
    for (const auto& sc : state_.sourced) {
        if (sc.condition != rules5e::Condition::Grappled || (sc.target != q.mover && sc.source != q.mover)) continue;
        const CombatantId other = sc.target == q.mover ? sc.source : sc.target;
        if (distance_tiles(sc.source, sc.target) > grapple_reach_tiles(state_, sc) &&
            std::find(res.out_of_reach_of.begin(), res.out_of_reach_of.end(), other) == res.out_of_reach_of.end())
            res.out_of_reach_of.push_back(other);
    }
    return res;
}

bool Combat::teleport_dest_ok(CombatantId actor, const rules5e::SpellDef& def, Vec2i dest) const {
    if (def.kind != rules5e::SpellEffectKind::Teleport || !rules5e::find(state_, actor)) return false;
    const Vec2i from = pos(actor);
    const int fp = footprint_size(actor);
    if (dest == from || !grid_.footprint_walkable(dest, fp)) return false;
    if (kFeetPerTile * std::max(std::abs(dest.x - from.x), std::abs(dest.y - from.y)) > int(def.teleport.max_feet)) return false;
    const auto occ = occupied_except(actor);
    for (int yy = 0; yy < fp; ++yy)
        for (int xx = 0; xx < fp; ++xx)
            if (std::find(occ.begin(), occ.end(), Vec2i{dest.x + xx, dest.y + yy}) != occ.end()) return false;
    if (def.teleport.needs_sight && !los_spots(spot(actor), spot_at(actor, dest))) return false;
    if (const CombatantId src = rules5e::condition_source(state_, actor, rules5e::Condition::Frightened)) {
        const Spot ss = spot(src);
        if (rect_distance(dest, fp, ss.p, ss.n) < rect_distance(from, fp, ss.p, ss.n)) return false;   // not closer
    }
    return true;
}

std::vector<Vec2i> Combat::legal_teleport_tiles(CombatantId actor, const rules5e::SpellDef& def) const {
    std::vector<Vec2i> out;
    if (def.kind != rules5e::SpellEffectKind::Teleport || !rules5e::find(state_, actor)) return out;
    const Vec2i from = pos(actor);
    const int r = int(def.teleport.max_feet) / kFeetPerTile;
    for (int y = from.y - r; y <= from.y + r; ++y)
        for (int x = from.x - r; x <= from.x + r; ++x)
            if (grid_.in_bounds({x, y}) && teleport_dest_ok(actor, def, {x, y})) out.push_back({x, y});
    return out;
}

std::optional<Combat> replay(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content, uint64_t seed,
                             const std::vector<LogEntry>& log, std::string* error, const std::vector<CombatantId>& surprised,
                             ScenarioEnd end) {
    return replay(reg, chunk, content, seed, CombatOptions{}, log, error, surprised, end);
}

std::optional<Combat> replay(ecs::Registry& reg, std::span<const world::Chunk* const> chunks, const ContentLibrary& content,
                             uint64_t seed, const std::vector<LogEntry>& log, std::string* error,
                             const std::vector<CombatantId>& surprised, ScenarioEnd end) {
    return replay(reg, chunks, content, seed, CombatOptions{}, log, error, surprised, end);
}

std::optional<Combat> replay(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content, uint64_t seed,
                             CombatOptions options, const std::vector<LogEntry>& log, std::string* error,
                             const std::vector<CombatantId>& surprised, ScenarioEnd end) {
    world::Chunk local = chunk;   // same chunk-local frame as the single-chunk create
    local.coord.x = 0;
    local.coord.y = 0;
    const world::Chunk* one[] = {&local};
    return replay(reg, std::span<const world::Chunk* const>(one), content, seed, options, log, error, surprised, end);
}

std::optional<Combat> replay(ecs::Registry& reg, std::span<const world::Chunk* const> chunks, const ContentLibrary& content,
                             uint64_t seed, CombatOptions options, const std::vector<LogEntry>& log, std::string* error,
                             const std::vector<CombatantId>& surprised, ScenarioEnd end) {
    auto c = Combat::create(reg, chunks, content, seed, options, error);
    if (!c) return std::nullopt;
    if (!surprised.empty() && !c->apply_surprise(surprised, error)) return std::nullopt;
    if (end.kind != ScenarioEndKind::Teams || end.round_cap != 0) c->set_scenario_end(end);
    for (std::size_t i = 0; i < log.size(); ++i) {
        const LogEntry& e = log[i];
        c->install_hooks();
        c->step_to_.reset();
        c->ready_to_.reset();
        if (e.step.request.kind == ActionKind::Move) c->step_to_ = e.to;
        if (e.step.request.kind == ActionKind::Ready) c->ready_to_ = e.to;
        c->clear_legendary_move();
        if (e.step.request.kind == ActionKind::LegendaryAction && e.to) {
            c->legendary_log_to_ = e.to;
            const auto* mv = rules5e::find(c->state_, e.step.request.actor);
            if (mv && e.step.request.feature_id > 0 && e.step.request.feature_id <= mv->legendary.size() &&
                mv->legendary[std::size_t(e.step.request.feature_id - 1)].use == rules5e::LegendaryUse::Move) {
                const Vec2i from = c->pos(e.step.request.actor);
                if (e.step.request.alt_to != 0 && *e.to == from) {
                    c->legendary_mover_ = e.step.request.actor;
                    c->legendary_to_ = from;
                    c->legendary_origin_ = from;
                    c->legendary_alt_ = e.step.request.alt_to;
                } else {
                    const int fp = c->footprint_size(e.step.request.actor);
                    const auto path = c->path_for(e.step.request.actor, from, {*e.to}, fp);
                    c->legendary_path_ = path;
                    c->legendary_origin_ = from;
                    c->legendary_stop_ = from;
                    c->legendary_mover_ = e.step.request.actor;
                    c->legendary_to_ = e.to;
                    c->bind_legendary_walk();
                }
            } else if (mv && e.step.request.feature_id > 0 && e.step.request.feature_id <= mv->legendary.size() &&
                       mv->legendary[std::size_t(e.step.request.feature_id - 1)].then_fly_half &&
                       e.step.request.move_mode != 0) {
                // Phase 1.2b: the flight re-derives its horizontal path from the logged destination.
                const Vec2i from = c->pos(e.step.request.actor);
                if (*e.to != from) c->legendary_path_ = c->path_for(e.step.request.actor, from, {*e.to}, c->footprint_size(e.step.request.actor));
                c->legendary_origin_ = from;
                c->legendary_stop_ = from;
                c->legendary_mover_ = e.step.request.actor;
                c->legendary_to_ = e.to;
                c->legendary_fly_alt_ = e.step.request.alt_to;
                c->legendary_flight_ = true;
                c->bind_legendary_walk();
            }
        }
        c->derived_area_ = e.step.request.kind == ActionKind::CastSpell && e.to;   // logged targets came from an aim tile
        // A checked long jump is one run of jump_kind 1 Moves. Every step but the last is a crossing
        // (no altitude, no landing check). The last settles altitude from the take-off ground and is
        // the landing. R&P reads the same run: take-off is the tile before the first TileMoved, landing
        // is the last TileMoved. No new tag. A lone Step followed by a non-jump is its own landing.
        {
            const auto& req = e.step.request;
            if (req.kind == ActionKind::Move && req.jump_kind == 1) {
                const bool prev = i > 0 && log[i - 1].step.request.kind == ActionKind::Move &&
                                  log[i - 1].step.request.jump_kind == 1 && log[i - 1].step.request.actor == req.actor;
                if (!prev)
                    c->jump_run_ground_ = c->grid_.footprint_ground_ft(c->pos(req.actor), c->footprint_size(req.actor));
                c->jump_takeoff_ground_ = c->jump_run_ground_;
                const bool next = i + 1 < log.size() && log[i + 1].step.request.kind == ActionKind::Move &&
                                  log[i + 1].step.request.jump_kind == 1 && log[i + 1].step.request.actor == req.actor;
                c->jump_crossing_ = next;
                c->jump_is_landing_ = !next;
            } else {
                c->jump_crossing_ = false;
                c->jump_is_landing_ = false;
                c->jump_takeoff_ground_ = -1;
            }
        }
        c->set_step_context(e.step.request);
        c->clear_forced();
        c->charge_begin();
        rules5e::LoggedStep st = e.step;   // C-CHG: charge_straight_ft is re-derived from the replayed steps, never trusted
        st.request.charge_straight_ft = c->charge_for_request(st.request);
        rules5e::StepResult sr = rules5e::replay_step(c->state_, st);   // rules' replay; no decider
        if (!sr.ok || sr.desync || sr.status != StepStatus::Done) {
            if (error) *error = "replay desync at entry " + std::to_string(i) + ": " +
                                (sr.ok ? std::string("logged decisions do not match") : std::string(sr.error));
            return std::nullopt;
        }
        c->derived_area_ = false;
        c->complete(*sr.logged, sr.events, e.to, sr.teardown_begin);
        c->charge_end(*sr.logged, sr.events, e.to);
        c->log_.push_back({*sr.logged, e.to});
    }
    return c;
}

// ---- R-G12 transforms (VERSION_BUMP_BATCH 7.2q hand-off) ----

const Archetype* Combat::form_archetype(CombatantId creature, rules5e::FormKind kind, uint32_t source, uint8_t index) const {
    if (!content_) return nullptr;
    if (kind == rules5e::FormKind::Polymorph) return index < beasts_.size() ? beasts_[index] : nullptr;
    const Archetype* own = archetype(creature);
    if (!own) return nullptr;
    const auto ff = own->form_features.find(source);
    if (ff == own->form_features.end() || ff->second.kind != uint8_t(kind)) return nullptr;
    // Classic shapechanger forms are shapes[] on the creature's own block, not archetype ids.
    // Change Shape MERGE stores the pool in forms[], the same way Wild Shape does.
    const bool pool = kind == rules5e::FormKind::WildShape ||
                      (kind == rules5e::FormKind::Shapechanger &&
                       (ff->second.sub_kind == Archetype::FormSubKind::ChangeShapeMerge ||
                        ff->second.sub_kind == Archetype::FormSubKind::ChangeShapeReplace));
    if (!pool || index >= ff->second.forms.size()) return nullptr;
    return content_->find(ff->second.forms[index]);
}

const Archetype* Combat::attack_archetype(CombatantId id) const {
    const auto* k = rules5e::find(state_, id);
    // Polymorph, Wild Shape, and Change Shape MERGE (D2): range and grapple_on_hit side tables are the form's.
    // A classic Shapechanger form resolves to no archetype, so the creature's own tables stay.
    if (k && k->form != rules5e::FormKind::None && k->form_archetype != 0)
        if (const Archetype* f = form_archetype(id, k->form, k->form_source, uint8_t(k->form_archetype - 1))) return f;
    return archetype(id);
}

namespace {
rules5e::FormStats stats_of(const rules5e::Combatant& c) {
    rules5e::FormStats f;
    f.abilities = c.abilities;
    f.hp = c.hp_max;
    f.hp_max = c.hp_max;
    f.ac = c.ac;
    f.proficiency_bonus = c.proficiency_bonus;
    f.speed_ft = c.speed_ft;
    f.save_proficiencies = c.save_proficiencies;
    f.skill_proficiencies = c.skill_proficiencies;
    f.resistances = c.resistances;
    f.immunities = c.immunities;
    f.vulnerabilities = c.vulnerabilities;
    f.condition_immunities = c.condition_immunities;
    f.resist_qualified = c.resist_qualified;
    f.immune_qualified = c.immune_qualified;
    f.attacks = c.attacks;
    f.multiattacks = c.multiattacks;
    f.attacks_per_action = c.attacks_per_action;
    f.size = c.size;
    f.creature_type = c.creature_type;
    f.roll_traits = c.roll_traits;
    f.triggers = c.triggers;
    f.reactions = c.reactions;
    f.bonus_attacks = c.bonus_attacks;
    f.fly_ft = c.fly_ft; f.swim_ft = c.swim_ft; f.climb_ft = c.climb_ft; f.burrow_ft = c.burrow_ft; f.hover = c.hover;   // feat/move-modes
    f.keen_senses = c.keen_senses;   // Keen Senses (§30): the beast's mask, restored from own_stats on revert
    // The live mental scores are the ghost's. A form's "statistics are the same" are the body's
    // own, which own_stats also writes into the true-form snapshot. reapply then puts the ghost back.
    if (c.possession_overlay) {
        f.abilities.score[std::size_t(rules5e::Ability::Int)] = c.possession_overlay->body_int;
        f.abilities.score[std::size_t(rules5e::Ability::Wis)] = c.possession_overlay->body_wis;
        f.abilities.score[std::size_t(rules5e::Ability::Cha)] = c.possession_overlay->body_cha;
        f.save_proficiencies = c.possession_overlay->save_proficiencies;
        f.skill_proficiencies = c.possession_overlay->skill_proficiencies;
        f.condition_immunities = c.possession_overlay->condition_immunities;
    }
    return f;
}
}  // namespace

std::optional<rules5e::FormStats> Combat::build_form(const rules5e::Combatant& who, rules5e::FormKind kind, uint32_t source,
                                                     uint8_t index, std::string* why) const {
    auto no = [why](const char* m) -> std::optional<rules5e::FormStats> {
        if (why) *why = m;
        return std::nullopt;
    };
    const Archetype* own = archetype(who.id);
    if (!own) return no("unknown creature");
    rules5e::FormStats f;
    if (kind == rules5e::FormKind::Shapechanger) {
        const auto ff = own->form_features.find(source);
        if (ff == own->form_features.end() || ff->second.kind != uint8_t(kind)) return no("unknown shapechanger form");
        if (ff->second.sub_kind == Archetype::FormSubKind::ChangeShapeMerge) {
            // MERGE (couatl sentence, D5/D7). A switch is built while the previous form is still worn, so the
            // "own" side is the true-form snapshot (who.base), not the live merged block.
            if (index >= ff->second.forms.size()) return no("unknown form archetype");
            const Archetype* fa = form_archetype(who.id, kind, source, index);
            if (!fa) return no("unknown form archetype");
            if (who.form != rules5e::FormKind::None && who.base) {
                f = *who.base;
            } else {
                f = stats_of(who);
                f.set_senses = true;
                f.darkvision_ft = who.darkvision_ft;
                f.blindsight_ft = who.blindsight_ft;
                f.tremorsense_ft = who.tremorsense_ft;
                f.truesight_ft = who.truesight_ft;
                f.ability_reduction = who.ability_reduction;
            }
            f.hp = who.hp;
            f.hp_max = (who.form != rules5e::FormKind::None && who.base) ? who.base->hp_max : who.hp_max;
            const rules5e::Combatant& fb = fa->base;
            f.ac = fb.ac;
            f.speed_ft = fb.speed_ft;
            f.fly_ft = fb.fly_ft;
            f.swim_ft = fb.swim_ft;
            f.climb_ft = fb.climb_ft;
            f.burrow_ft = fb.burrow_ft;
            f.hover = fb.hover;
            f.abilities.score[std::size_t(rules5e::Ability::Str)] = fb.abilities.score[std::size_t(rules5e::Ability::Str)];
            f.abilities.score[std::size_t(rules5e::Ability::Dex)] = fb.abilities.score[std::size_t(rules5e::Ability::Dex)];
            // size and creature_type stay own (D5). attacks are the form's rows only, so bonus-attack
            // indices address those rows and are not merged with the creature's own.
            f.attacks = fb.attacks;
            f.multiattacks = fb.multiattacks;
            f.attacks_per_action = fb.attacks_per_action;
            f.bonus_attacks = fb.bonus_attacks;
            if (own->magic_weapons)   // D7b: the kept trait follows the form's weapon attacks
                for (auto& at : f.attacks) at.qualifiers |= rules5e::kAttackMagical;
            f.resistances |= fb.resistances;
            f.immunities |= fb.immunities;
            f.vulnerabilities |= fb.vulnerabilities;
            f.condition_immunities |= fb.condition_immunities;
            f.save_proficiencies |= fb.save_proficiencies;   // D7: gains save proficiencies it lacks. Skills stay own (S-6).
            f.resist_qualified.nonmagical |= fb.resist_qualified.nonmagical;
            f.resist_qualified.nonmagical_not_silvered |= fb.resist_qualified.nonmagical_not_silvered;
            f.resist_qualified.nonmagical_not_adamantine |= fb.resist_qualified.nonmagical_not_adamantine;
            f.immune_qualified.nonmagical |= fb.immune_qualified.nonmagical;
            f.immune_qualified.nonmagical_not_silvered |= fb.immune_qualified.nonmagical_not_silvered;
            f.immune_qualified.nonmagical_not_adamantine |= fb.immune_qualified.nonmagical_not_adamantine;
            f.set_senses = true;
            f.darkvision_ft = std::max(f.darkvision_ft, fb.darkvision_ft);
            f.blindsight_ft = std::max(f.blindsight_ft, fb.blindsight_ft);
            f.tremorsense_ft = std::max(f.tremorsense_ft, fb.tremorsense_ft);
            f.truesight_ft = std::max(f.truesight_ft, fb.truesight_ft);
            f.keen_senses = uint8_t(f.keen_senses | fb.keen_senses);
            // M1: own on_hit riders are AttackIs predicates keyed by position in the own attack list.
            // The form replaced those rows, so the rider would fire on the form's attack at the same
            // index. Drop them before the form's riders are appended. The true-form snapshot still
            // has them, so revert puts them back.
            std::erase_if(f.triggers, [](const rules5e::Trigger& t) {
                return std::any_of(t.when.begin(), t.when.end(), [](const rules5e::Predicate& p) {
                    return p.kind == rules5e::PredicateKind::AttackIs;
                });
            });
            auto same_roll = [](const rules5e::RollTrait& x, const rules5e::RollTrait& y) {
                return x.roll == y.roll && x.mode == y.mode && x.when == y.when && x.target_conditions == y.target_conditions &&
                       x.target_types == y.target_types && x.save_abilities == y.save_abilities &&
                       x.save_vs_conditions == y.save_vs_conditions && x.save_vs_damage_types == y.save_vs_damage_types;
            };
            for (const auto& t : fb.roll_traits)
                if (std::none_of(f.roll_traits.begin(), f.roll_traits.end(), [&](const rules5e::RollTrait& h) { return same_roll(h, t); }))
                    f.roll_traits.push_back(t);
            for (const auto& t : fb.triggers)
                if (t.id == 0 || std::none_of(f.triggers.begin(), f.triggers.end(), [&](const rules5e::Trigger& h) { return h.id == t.id; }))
                    f.triggers.push_back(t);
            for (const auto& t : fb.reactions)
                if (t.id == 0 || std::none_of(f.reactions.begin(), f.reactions.end(), [&](const rules5e::Reaction& h) { return h.id == t.id; }))
                    f.reactions.push_back(t);
            // DEFERRED 15: an own Reaction whose use is an attack still carries attack_index into the
            // creature's own rows (the same family as an AttackIs rider). Whether own reactions count as
            // "other actions" is unsettled. No pool form has reactions[], and the couatl has none, so
            // MERGE still unions the rows. No behaviour change here.
            // A BonusAttack rider bound by AttackIs (an on_hit bonus_attack whose index is into the
            // owner's attack rows) is unreachable: no pool form has one, and the couatl has none. The
            // AttackIs erase above drops that rider with the other own on_hit riders.
            // DEFERRED 15, the other case: an own on_event trigger that is not AttackIs, whose
            // RiderKind::BonusAttack e.value indexes the live attacks (encounter.cpp effect_applies,
            // and the grant that stores e.value + 1). MERGE keeps that trigger, so the index
            // addresses the form's rows. The one shipped instance is the warhorse Trampling Charge
            // trait (C-PG, CONTENT_CONVENTIONS §75): hooves is index 0 in the form, and a couatl in
            // that form grants the bonus hooves. Gnoll and giant hyena Rampage stay out by D4(e).
            // Own-actions gate (R-a): only this creature's feature ids and its synthetic save-action spell ids.
            // Change Shape's own feature id is never on the list, so revert and switch still work. Real spells are not listed.
            f.own_actions_gate = true;
            f.blocked_features.clear();
            for (std::size_t i = 0; i < own->features.size(); ++i) {
                const uint32_t id = uint32_t(i + 1);
                if (id == source) continue;
                f.blocked_features.push_back(id);
            }
            for (const auto& sa : own->save_actions)
                if (std::find(f.blocked_features.begin(), f.blocked_features.end(), sa.spell_id) == f.blocked_features.end())
                    f.blocked_features.push_back(sa.spell_id);
        } else if (ff->second.sub_kind == Archetype::FormSubKind::ChangeShapeReplace) {
            // REPLACE (dragon sentence, §92). Size, type, AC, speeds, Str/Dex/Con, attacks, defenses,
            // senses, and reactions come from the form. Alignment is not a combat statistic. HP, Hit
            // Dice, Int/Wis/Cha, proficiencies, proficiency bonus, Legendary Resistance, and this
            // action stay the dragon's. Legendary actions are dropped. Attacks keep the form's printed
            // to-hit and damage. Rules' proficiency reading, for Design to confirm: the dragon's own
            // save and skill proficiencies apply at its own bonus to the form's Str/Dex/Con and its
            // own Int/Wis/Cha.
            if (index >= ff->second.forms.size()) return no("unknown form archetype");
            const Archetype* fa = form_archetype(who.id, kind, source, index);
            if (!fa) return no("unknown form archetype");
            if (who.form != rules5e::FormKind::None && who.base) {
                f.abilities = who.base->abilities;
                f.proficiency_bonus = who.base->proficiency_bonus;
                f.save_proficiencies = who.base->save_proficiencies;
                f.skill_proficiencies = who.base->skill_proficiencies;
                f.hp_max = who.base->hp_max;
            } else {
                f.abilities = who.abilities;
                f.proficiency_bonus = who.proficiency_bonus;
                f.save_proficiencies = who.save_proficiencies;
                f.skill_proficiencies = who.skill_proficiencies;
                f.hp_max = who.hp_max;
                if (who.possession_overlay) {
                    f.abilities.score[std::size_t(rules5e::Ability::Int)] = who.possession_overlay->body_int;
                    f.abilities.score[std::size_t(rules5e::Ability::Wis)] = who.possession_overlay->body_wis;
                    f.abilities.score[std::size_t(rules5e::Ability::Cha)] = who.possession_overlay->body_cha;
                    f.save_proficiencies = who.possession_overlay->save_proficiencies;
                    f.skill_proficiencies = who.possession_overlay->skill_proficiencies;
                }
            }
            f.hp = who.hp;
            const rules5e::Combatant& fb = fa->base;
            f.abilities.score[std::size_t(rules5e::Ability::Str)] = fb.abilities.score[std::size_t(rules5e::Ability::Str)];
            f.abilities.score[std::size_t(rules5e::Ability::Dex)] = fb.abilities.score[std::size_t(rules5e::Ability::Dex)];
            f.abilities.score[std::size_t(rules5e::Ability::Con)] = fb.abilities.score[std::size_t(rules5e::Ability::Con)];
            f.ac = fb.ac;
            f.speed_ft = fb.speed_ft;
            f.fly_ft = fb.fly_ft;
            f.swim_ft = fb.swim_ft;
            f.climb_ft = fb.climb_ft;
            f.burrow_ft = fb.burrow_ft;
            f.hover = fb.hover;
            f.size = fb.size;
            f.creature_type = fb.creature_type;
            f.attacks = fb.attacks;
            f.multiattacks = fb.multiattacks;
            f.attacks_per_action = fb.attacks_per_action;
            f.bonus_attacks = fb.bonus_attacks;
            f.resistances = fb.resistances;
            f.immunities = fb.immunities;
            f.vulnerabilities = fb.vulnerabilities;
            f.condition_immunities = fb.condition_immunities;
            f.resist_qualified = fb.resist_qualified;
            f.immune_qualified = fb.immune_qualified;
            f.roll_traits = fb.roll_traits;
            f.triggers = fb.triggers;
            f.reactions = fb.reactions;
            f.set_senses = true;
            f.darkvision_ft = fb.darkvision_ft;
            f.blindsight_ft = fb.blindsight_ft;
            f.tremorsense_ft = fb.tremorsense_ft;
            f.truesight_ft = fb.truesight_ft;
            f.keen_senses = fb.keen_senses;
            // Form traits the engine already implements. Drawbacks carry with the benefits.
            // Sneak Attack is already on fb.triggers. Illumination is the form archetype's
            // emits_light, read by creature_lights while this REPLACE form is worn.
            f.set_replace_traits = true;
            f.echolocation = fb.echolocation;
            f.sunlight_sensitive = fb.sunlight_sensitive;
            f.evasion = fb.evasion;
            f.ability_reduction = {};
            f.drop_legendary_actions = true;
            f.own_actions_gate = true;
            f.blocked_features.clear();
            for (std::size_t i = 0; i < own->features.size(); ++i) {
                const uint32_t id = uint32_t(i + 1);
                if (id == source) continue;
                f.blocked_features.push_back(id);
            }
            for (const auto& sa : own->save_actions)
                if (std::find(f.blocked_features.begin(), f.blocked_features.end(), sa.spell_id) == f.blocked_features.end())
                    f.blocked_features.push_back(sa.spell_id);
        } else {
        if (index >= ff->second.shapes.size()) return no("unknown shapechanger form");
        const auto& sh = ff->second.shapes[index];
        f = stats_of(who);   // abilities, saves, skills, resistances: the live creature ("statistics are the same")
        f.hp = who.hp;
        f.ability_reduction = who.ability_reduction;   // D3: a shapechanger form keeps the reduction (Wild Shape still starts unreduced)
        // Actions, traits, speeds, senses, size, AC and type come from the full stat block, not the true-form subset
        // the creature may already be wearing (B2). A shape then overrides only what it lists.
        f.attacks = own->base.attacks;
        f.multiattacks = own->base.multiattacks;
        f.triggers = own->base.triggers;
        f.speed_ft = own->base.speed_ft;
        f.fly_ft = own->base.fly_ft;
        f.swim_ft = own->base.swim_ft;
        f.climb_ft = own->base.climb_ft;
        f.burrow_ft = own->base.burrow_ft;
        f.hover = own->base.hover;
        f.size = own->base.size;
        f.ac = own->base.ac;
        f.creature_type = own->base.creature_type;
        f.set_senses = true;
        f.darkvision_ft = own->base.darkvision_ft;
        f.blindsight_ft = own->base.blindsight_ft;
        f.tremorsense_ft = own->base.tremorsense_ft;
        f.truesight_ft = own->base.truesight_ft;
        if (sh.size) f.size = rules5e::Size(uint8_t(*sh.size));
        if (sh.ac >= 0) f.ac = static_cast<int8_t>(sh.ac);
        if (sh.speed_ft >= 0) f.speed_ft = static_cast<uint8_t>(sh.speed_ft);
        if (sh.fly_ft >= 0) f.fly_ft = static_cast<uint8_t>(sh.fly_ft);
        if (sh.swim_ft >= 0) f.swim_ft = static_cast<uint8_t>(sh.swim_ft);
        if (sh.climb_ft >= 0) f.climb_ft = static_cast<uint8_t>(sh.climb_ft);
        if (sh.burrow_ft >= 0) f.burrow_ft = static_cast<uint8_t>(sh.burrow_ft);
        if (sh.hover >= 0) f.hover = sh.hover != 0;
        if (sh.creature_type) f.creature_type = *sh.creature_type;
        if (sh.darkvision_ft >= 0) f.darkvision_ft = static_cast<uint16_t>(sh.darkvision_ft);
        if (sh.blindsight_ft >= 0) f.blindsight_ft = static_cast<uint16_t>(sh.blindsight_ft);
        if (sh.tremorsense_ft >= 0) f.tremorsense_ft = static_cast<uint16_t>(sh.tremorsense_ft);
        if (sh.truesight_ft >= 0) f.truesight_ft = static_cast<uint16_t>(sh.truesight_ft);
        subset_form_block(f.attacks, f.multiattacks, f.triggers, sh.limit_actions, sh.blocked_actions, sh.limit_traits,
                          sh.blocked_traits);
        if (sh.weapon_dice_multiplier >= 1) {   // B5: weapon attacks only (weapon_dice_base 0 is a natural attack)
            for (auto& at : f.attacks) {
                if (at.weapon_dice_base == 0) continue;
                const int n = int(at.weapon_dice_base) * int(sh.weapon_dice_multiplier);
                at.damage.count = static_cast<uint8_t>(std::min(n, 255));
            }
        }
        f.form_cant_revert_at_zero = sh.cant_revert_at_zero;
        f.form_no_actions = sh.no_actions;
        f.form_immune_nonmagical = sh.immune_nonmagical;
        f.form_save_advantage = sh.save_advantage;
        }   // classic shapechanger (shapes[] on the creature's own block)
    } else if (kind == rules5e::FormKind::WildShape || kind == rules5e::FormKind::Polymorph) {
        const Archetype* fa = form_archetype(who.id, kind, source, index);
        if (!fa) return no("unknown form archetype");
        if (fa->schema_type != "monster" || fa->base.creature_type != rules5e::CreatureType::Beast) return no("form is not a beast");
        if (fa->cr_x8 < 0) return no("form has no challenge rating");
        if (kind == rules5e::FormKind::WildShape) {
            const auto& ff = own->form_features.at(source);
            if (fa->cr_x8 > ff.max_cr_x8) return no("form above the druid's max CR");
            if (fa->fly_ft > 0 && ff.level < ff.no_fly_below) return no("flying form below the druid level");
            if (fa->swim_ft > 0 && ff.level < ff.no_swim_below) return no("swimming form below the druid level");
        } else {   // Polymorph: CR <= the target's CR, or its level for a character
            const int limit = own->cr_x8 >= 0 ? own->cr_x8 : int(own->char_level) * 8;
            if (fa->cr_x8 > limit) return no("form above the target's level / CR");
        }
        f = stats_of(fa->base);   // natural weapons and AC only: gear melds (no equipment AC or attacks)
        f.size = fa->base.size;
        if (kind == rules5e::FormKind::WildShape) f.blocked_features = own->humanoid_only_features;
    } else {
        return no("not a transform");
    }
    // Footprint (SUMMONS_TRANSFORMS §3.1 checks at the creature's own anchor): a bigger form must fit where it stands, every
    // new tile walkable and free of other creatures; otherwise the form is not available. A smaller form always fits.
    const int side = int(footprint_of(CreatureSize(uint8_t(f.size))));
    if (side > footprint_size(who.id)) {
        const Vec2i at = pos(who.id);
        if (!grid_.footprint_walkable(at, side)) return no("form does not fit here");
        const auto occ = occupied_except(who.id);
        for (int dy = 0; dy < side; ++dy)
            for (int dx = 0; dx < side; ++dx)
                if (std::find(occ.begin(), occ.end(), Vec2i{at.x + dx, at.y + dy}) != occ.end()) return no("form does not fit here");
    }
    return f;
}

void Combat::form_footprint(const rules5e::Event& e, std::vector<SimEvent>& out) {
    const CombatantId id = e.actor;
    const Slot* sl = slot(id);
    if (!sl) return;
    int before = int(sl->archetype->footprint);
    if (auto it = form_side_.find(id); it != form_side_.end()) before = it->second;
    const int after = footprint_size(id);
    if (e.kind == rules5e::EventKind::Transformed) form_side_[id] = after;
    else form_side_.erase(id);
    if (after == before) return;
    if (after > before) {   // only a revert grows unchecked: move to the nearest free anchor (Chebyshev ring, row-major ties)
        auto fits = [&](Vec2i t) {
            if (!grid_.footprint_walkable(t, after)) return false;
            const auto occ = occupied_except(id);
            for (int dy = 0; dy < after; ++dy)
                for (int dx = 0; dx < after; ++dx)
                    if (std::find(occ.begin(), occ.end(), Vec2i{t.x + dx, t.y + dy}) != occ.end()) return false;
            return true;
        };
        const Vec2i at = pos(id);
        if (!fits(at)) {
            std::optional<Vec2i> best;
            for (int r = 1; r <= 8 && !best; ++r)
                for (int y = at.y - r; y <= at.y + r && !best; ++y)
                    for (int x = at.x - r; x <= at.x + r && !best; ++x)
                        if (std::max(std::abs(x - at.x), std::abs(y - at.y)) == r && grid_.in_bounds({x, y}) && fits({x, y}))
                            best = Vec2i{x, y};
            if (best) {   // none within 8 tiles: it stays where it is (overlap tolerated)
                if (TilePos* p = reg_->get<TilePos>(sl->entity)) { p->x = best->x; p->y = best->y; }
                SimEvent mv;
                mv.kind = SimEvent::Kind::TileMoved;
                mv.actor = id;
                mv.tile = *best;
                out.push_back(mv);
            }
        }
    }
    SimEvent fe;
    fe.kind = SimEvent::Kind::Footprint;
    fe.actor = id;
    fe.tile = pos(id);
    fe.rules.a = after;
    out.push_back(fe);
}

bool Combat::set_altitude(CombatantId id, int16_t alt_ft, uint8_t cause) {
    for (auto& c : state_.combatants) {
        if (c.id != id) continue;
        if (c.alt_ft == alt_ft) return false;
        c.alt_ft = alt_ft;
        SimEvent e;
        e.kind = SimEvent::Kind::AltitudeChanged;
        e.actor = id;
        e.tile = pos(id);
        e.rules.a = int32_t(uint16_t(alt_ft));
        e.rules.b = cause;
        events_.push_back(e);
        return true;
    }
    return false;
}

std::string_view Combat::current_shape_id(CombatantId id) const {
    const auto* c = rules5e::find(state_, id);
    const Slot* sl = slot(id);
    if (!c || !sl || c->form != rules5e::FormKind::Shapechanger || c->form_archetype == 0) return {};
    const auto it = sl->archetype->form_features.find(c->form_source);
    if (it == sl->archetype->form_features.end()) return {};
    const std::size_t i = std::size_t(c->form_archetype - 1);
    if (!it->second.shapes.empty()) {
        if (i >= it->second.shapes.size()) return {};
        return it->second.shapes[i].id;
    }
    if (i >= it->second.forms.size()) return {};
    return it->second.forms[i];
}

bool Combat::in_true_form(CombatantId id) const {
    const auto* c = rules5e::find(state_, id);
    // Unknown ids are not in true form. Polymorph and Wild Shape are forms, so they are not true form either.
    return c && c->form == rules5e::FormKind::None;
}

bool Combat::in_sunlight(CombatantId id) const {
    if (options_.sunlight) return true;
    if (!light_.d) return false;
    const auto frame = light_.d->latest();
    if (!frame) return false;
    const Vec2i tile = pos(id);
    const int cs = world::kChunkSize;
    const int cx = tile.x >= 0 ? tile.x / cs : -((-tile.x + cs - 1) / cs);
    const int cy = tile.y >= 0 ? tile.y / cs : -((-tile.y + cs - 1) / cs);
    for (const auto& ch : frame->chunks)
        if (ch.coord.x == cx && ch.coord.y == cy) {
            const int lx = tile.x - cx * cs, ly = tile.y - cy * cs;
            return (ch.samples[std::size_t(ly * cs + lx)].flags & light_flags::kSunlight) != 0;
        }
    return false;
}

bool Combat::force_shape_form(CombatantId id, std::string_view form_id, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    rules5e::Combatant* c = nullptr;
    for (auto& k : state_.combatants) if (k.id == id) c = &k;
    const Slot* sl = slot(id);
    if (!c || !sl) return fail("unknown combatant");
    if (sl->gone) return fail("creature is removed");
    if (c->dead) return fail("creature is dead");
    if (c->form_cant_revert_at_zero && c->hp <= 0) return fail("can't revert at 0 hit points");
    bool has_shapechanger = false;
    bool known_form = false;
    for (const auto& entry : sl->archetype->form_features) {
        const auto& ff = entry.second;
        if (ff.shapes.empty()) continue;
        has_shapechanger = true;
        for (const auto& sh : ff.shapes)
            if (sh.id == form_id) known_form = true;
    }
    if (!has_shapechanger) return fail("no shapechanger trait");
    if (!known_form) return fail("unknown form");
    install_hooks();   // shape_refused is empty until the first submit rebinds the hook table
    if (state_.hooks.shape_refused && state_.hooks.shape_refused(state_, *c))
        return fail("can't change shape in sunlight");
    auto note = [&](rules5e::EventKind kind, uint32_t source, int index, int32_t carried) {
        rules5e::Event e{};
        e.kind = kind;
        e.actor = id;
        e.a = int32_t(source);
        e.b = index;
        e.c = carried;   // Reverted c is overflow damage (0 here). Transformed c is FormKind.
        SimEvent se;
        se.kind = SimEvent::Kind::Rules;
        se.actor = id;
        se.rules = e;
        events_.push_back(se);
        std::vector<SimEvent> fe;
        form_footprint(e, fe);
        events_.insert(events_.end(), fe.begin(), fe.end());
    };
    for (const auto& [fid, ff] : sl->archetype->form_features) {
        for (std::size_t i = 0; i < ff.shapes.size(); ++i) {
            if (ff.shapes[i].id != form_id) continue;
            auto built = build_form(*c, rules5e::FormKind::Shapechanger, fid, uint8_t(i));
            if (!built) return fail("form not available");
            if (c->form != rules5e::FormKind::None) {
                const uint32_t old_src = c->form_source;
                rules5e::revert_form(*c);
                note(rules5e::EventKind::Reverted, old_src, 3, 0);
            }
            if (!rules5e::apply_form(*c, rules5e::FormKind::Shapechanger, *built)) return fail("form refused");
            c->form_source = fid;
            c->form_archetype = uint8_t(i + 1);
            state_.transforms += 1;
            note(rules5e::EventKind::Transformed, fid, int(i), int32_t(rules5e::FormKind::Shapechanger));
            return true;
        }
    }
    return fail("unknown form");
}
} // namespace eng::sim
