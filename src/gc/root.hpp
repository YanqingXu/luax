#pragma once

namespace luax::core {

class GarbageCollector;
class GCObject;

/** 独立且可移动的根引用；收集器的生命周期必须长于此令牌。 */
class GcRoot final {
public:
    GcRoot(GarbageCollector& gc, GCObject* object);
    GcRoot(const GcRoot&) = delete;
    GcRoot& operator=(const GcRoot&) = delete;
    GcRoot(GcRoot&& other) noexcept;
    GcRoot& operator=(GcRoot&&) = delete;
    ~GcRoot();

    /** 接管现有手动固定根，例如 createRoot() 返回的根。 */
    [[nodiscard]] static GcRoot adopt(GarbageCollector& gc, GCObject* object);

private:
    GarbageCollector* gc_;
    GCObject* object_;
};

} // 命名空间 luax::core
