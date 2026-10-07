#pragma once

namespace Lua {

class GarbageCollector;
class GCObject;

/** An independent, movable root reference. The collector must outlive the token. */
class GcRoot final {
public:
    GcRoot(GarbageCollector& gc, GCObject* object);
    GcRoot(const GcRoot&) = delete;
    GcRoot& operator=(const GcRoot&) = delete;
    GcRoot(GcRoot&& other) noexcept;
    GcRoot& operator=(GcRoot&&) = delete;
    ~GcRoot();

    /** Transfer an existing manual pin, such as the one returned by createRoot(). */
    [[nodiscard]] static GcRoot adopt(GarbageCollector& gc, GCObject* object);

private:
    GarbageCollector* gc_;
    GCObject* object_;
};

} // namespace Lua
