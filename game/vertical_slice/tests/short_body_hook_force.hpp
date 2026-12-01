#pragma once
// Test-only seam for the short-body hook. Not declared from equip_visuals.hpp, so a
// production include of that header does not expose it. Production does not construct
// this. short_body_hook_on() stays false unless eng::sim::kSizeShortRuntime is set
// (it is false) or a test forces the hook for this object's lifetime.
namespace slice {

class ShortBodyHookForce {
public:
    explicit ShortBodyHookForce(bool on = true);
    ~ShortBodyHookForce();
    ShortBodyHookForce(const ShortBodyHookForce&) = delete;
    ShortBodyHookForce& operator=(const ShortBodyHookForce&) = delete;

private:
    bool previous_ = false;
};

} // namespace slice
