#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr luax::TypeTag playerType{0x434c'5301U, 1};
constexpr luax::TypeTag otherType{0x434c'5302U, 1};
constexpr std::uint32_t ownerShard = 7;
constexpr std::uint32_t moduleEpoch = 11;
constexpr std::uint64_t capability = 0x20;

struct Player {
    std::int64_t id = 41;
    std::string name = "original";
    std::int64_t experience = 10;

    [[nodiscard]] const std::string& getName() const noexcept {
        return name;
    }

    void setName(std::string value) {
        name = std::move(value);
    }

    [[nodiscard]] std::int64_t addExperience(std::int64_t amount) {
        experience += amount;
        return experience;
    }
};

using PlayerHandle = luax::bind::ActorObjectHandle<Player>;
using SharedPlayerHandle = luax::bind::SharedServiceHandle<Player>;
using ImmutablePlayerHandle = luax::bind::ImmutableResourceHandle<Player>;

template <typename Builder>
concept CanBindMutablePlayerMethod = requires(Builder& builder) {
    builder.method("mutate", &Player::addExperience);
};

template <typename Builder>
concept CanBindNonHandleFactory = requires(Builder& builder) {
    builder.factory("invalid", [] { return std::int64_t{1}; });
};

template <typename Builder>
concept CanBindResultFactory = requires(Builder& builder) {
    builder.factory("valid", []() -> luax::Result<PlayerHandle> { return PlayerHandle{}; });
};

void require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Luax Bind class contract failed: " << message << '\n';
        std::exit(1);
    }
}

template <typename T> void requireCode(const luax::Result<T>& result, luax::ErrorCode code, std::string_view message) {
    require(!result && result.error().code() == code, message);
}

[[nodiscard]] luax::Result<luax::CallResult> callWith(const luax::Isolate& isolate, luax::FunctionHandle function,
                                                      std::vector<luax::OwnedValue> arguments = {}) {
    std::vector<luax::ValueView> views;
    views.reserve(arguments.size());
    for (const luax::OwnedValue& argument : arguments) {
        views.emplace_back(argument);
    }
    return isolate.call(function, views);
}

[[nodiscard]] luax::ObjectHandle object(std::uint32_t generation = 3, std::uint32_t owner = ownerShard,
                                        std::uint32_t epoch = moduleEpoch,
                                        std::uint64_t granted = capability,
                                        luax::TypeTag type = playerType) noexcept {
    return {type, 0, generation, owner, epoch, granted};
}

} // namespace

template <> struct luax::bind::ObjectHandleTraits<Player> {
    static constexpr luax::TypeTag type = playerType;
};

namespace {

static_assert(luax::bind::ValueDecodable<PlayerHandle>);
static_assert(luax::bind::ValueEncodable<PlayerHandle>);
static_assert(luax::bind::ValueDecodable<SharedPlayerHandle>);
static_assert(luax::bind::ValueEncodable<SharedPlayerHandle>);
static_assert(luax::bind::ValueDecodable<ImmutablePlayerHandle>);
static_assert(luax::bind::ValueEncodable<ImmutablePlayerHandle>);
static_assert(CanBindMutablePlayerMethod<luax::bind::ClassBuilder<PlayerHandle>>);
static_assert(!CanBindMutablePlayerMethod<luax::bind::ClassBuilder<ImmutablePlayerHandle>>);
static_assert(!CanBindNonHandleFactory<luax::bind::ClassBuilder<PlayerHandle>>);
static_assert(CanBindResultFactory<luax::bind::ClassBuilder<PlayerHandle>>);
static_assert(!luax::bind::ValueDecodable<luax::ObjectHandle>);
static_assert(!luax::bind::ValueEncodable<luax::ObjectHandle>);
static_assert(!luax::bind::ValueDecodable<Player*>);
static_assert(!luax::bind::ValueEncodable<Player*>);
static_assert(!luax::bind::ValueDecodable<std::shared_ptr<Player>>);
static_assert(!luax::bind::ValueEncodable<std::shared_ptr<Player>>);

} // namespace

int main() {
    Player player;
    std::uint32_t liveGeneration = 3;
    const auto resolver = [&](const PlayerHandle& handle) -> luax::Result<std::reference_wrapper<Player>> {
        if (handle.handle().slot != 0 || handle.handle().generation != liveGeneration) {
            return std::unexpected(luax::Error(luax::ErrorCode::stale_handle, luax::ErrorPhase::execution,
                                               "object slot or generation is stale"));
        }
        return std::ref(player);
    };
    const luax::bind::ClassOptions options{ownerShard, moduleEpoch, capability};

    auto firstBuilder = luax::bind::class_<PlayerHandle>("Player", options, resolver);
    firstBuilder.field("id", &Player::id)
        .property("name", &Player::getName, &Player::setName)
        .method("add_exp", &Player::addExperience)
        .factory("find", []([[maybe_unused]] std::int64_t slot) { return PlayerHandle(object()); })
        .factory("bad", []([[maybe_unused]] std::int64_t slot) {
            return PlayerHandle(object(3, ownerShard + 1));
        });
    luax::HostClass playerClass = firstBuilder.build();

    auto secondBuilder = luax::bind::class_<PlayerHandle>("Player", options, resolver);
    secondBuilder.factory("find", []([[maybe_unused]] std::int64_t slot) { return PlayerHandle(object()); })
        .factory("bad", []([[maybe_unused]] std::int64_t slot) {
            return PlayerHandle(object(3, ownerShard + 1));
        })
        .method("add_exp", &Player::addExperience)
        .property("name", &Player::getName, &Player::setName)
        .field("id", &Player::id);
    luax::HostClass reordered = secondBuilder.build();
    require(playerClass.descriptor().compatibilityIdentity != 0 &&
                playerClass.descriptor().compatibilityIdentity == reordered.descriptor().compatibilityIdentity,
            "class compatibility identity is member-order independent");

    luax::RuntimeConfig config;
    config.maxArguments = 8;
    config.maxResults = 8;
    config.maxRetainedValuesPerModule = 1;
    config.maxRetainedValueBytesPerModule = 33;
    auto invalidClassConfig = config;
    invalidClassConfig.maxClassesPerModule = 0;
    requireCode(luax::Runtime::create(invalidClassConfig), luax::ErrorCode::invalid_argument,
                "zero class capacity is rejected");
    auto invalidMemberConfig = config;
    invalidMemberConfig.maxClassMembers = 0;
    requireCode(luax::Runtime::create(invalidMemberConfig), luax::ErrorCode::invalid_argument,
                "zero class member capacity is rejected");
    auto invalidRetainedCountConfig = config;
    invalidRetainedCountConfig.maxRetainedValuesPerModule = 0;
    requireCode(luax::Runtime::create(invalidRetainedCountConfig), luax::ErrorCode::invalid_argument,
                "zero retained-value capacity is rejected");
    auto invalidRetainedConfig = config;
    invalidRetainedConfig.maxRetainedValueBytesPerModule = 0;
    requireCode(luax::Runtime::create(invalidRetainedConfig), luax::ErrorCode::invalid_argument,
                "zero retained-value budget is rejected");
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        function exercise()
            local player = Player.find(0)
            local id = player.id
            local old_name = player.name
            player.name = 'renamed'
            local experience = player:add_exp(5)
            return id, old_name, player.name, experience, player
        end

        function invoke(player)
            return player:add_exp(1)
        end

        function invoke_as_player(player)
            return Player.add_exp(player, 1)
        end

        function retain_once(player)
            remember(player)
            return true
        end

        function has_player_class()
            return Player ~= nil
        end

        function write_readonly_field()
            local player = Player.find(0)
            player.id = 42
        end

        function invoke_bad_factory()
            return Player.bad(0)
        end
        return true
    )lua",
                                   "=(bind-class-contract)");
    require(module.has_value(), "module compilation");
    require(isolate->call(*module).has_value(), "module initialization");

    auto duplicateBuilder = luax::bind::class_<PlayerHandle>("Player", options, resolver);
    duplicateBuilder.field("duplicate", &Player::id).field("duplicate", &Player::id);
    requireCode(isolate->registerHostClass(*module, duplicateBuilder.build()),
                luax::ErrorCode::invalid_argument, "duplicate member registration is transactional");
    auto hasPlayerClass = isolate->findFunction(*module, "has_player_class");
    require(hasPlayerClass.has_value(), "class publication probe lookup");
    auto unpublished = isolate->call(*hasPlayerClass);
    require(unpublished && unpublished->values.size() == 1 && unpublished->values[0].booleanIf() &&
                !*unpublished->values[0].booleanIf(),
            "failed class registration publishes no partial class table");
    require(isolate->registerHostClass(*module, std::move(playerClass)).has_value(), "class registration");

    std::optional<luax::RetainedValueHandle> retained;
    luax::HostFunctionDescriptor retainDescriptor;
    retainDescriptor.signatures.push_back(
        {{{luax::HostValueShapeKind::object_handle, playerType, false}}, {}});
    retainDescriptor.compatibilityIdentity = 0x434c'5352U;
    auto remember = isolate->registerHostFunction(
        *module, "remember",
        luax::HostFunction(
            std::move(retainDescriptor),
            [&](luax::HostCallContext& context,
                std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
                if (arguments.size() != 1) {
                    return std::unexpected(luax::Error(luax::ErrorCode::invalid_argument,
                                                       luax::ErrorPhase::execution, "retain arity"));
                }
                auto handle = context.retainObject(arguments.front());
                if (!handle) {
                    return std::unexpected(std::move(handle).error());
                }
                retained = *handle;
                return luax::HostStep::completed();
            }));
    require(remember.has_value(), "retained-value Host function registration");

    auto exercise = isolate->findFunction(*module, "exercise");
    auto invoke = isolate->findFunction(*module, "invoke");
    auto invokeAsPlayer = isolate->findFunction(*module, "invoke_as_player");
    auto retainOnce = isolate->findFunction(*module, "retain_once");
    auto writeReadonlyField = isolate->findFunction(*module, "write_readonly_field");
    auto invokeBadFactory = isolate->findFunction(*module, "invoke_bad_factory");
    require(exercise && invoke && invokeAsPlayer && retainOnce && writeReadonlyField && invokeBadFactory,
            "script function lookup");

    auto result = isolate->call(*exercise);
    require(result && result->values.size() == 5, "class call result arity");
    require(result->values[0].integerIf() && *result->values[0].integerIf() == 41,
            "readonly field access");
    require(result->values[1].stringIf() && *result->values[1].stringIf() == "original" &&
                result->values[2].stringIf() && *result->values[2].stringIf() == "renamed" &&
                player.name == "renamed",
            "getter and setter property access");
    require(result->values[3].integerIf() && *result->values[3].integerIf() == 15,
            "member method invocation");
    require(result->values[4].objectHandleIf() && *result->values[4].objectHandleIf() == object(),
            "opaque object handle round trip");
    requireCode(isolate->call(*writeReadonlyField), luax::ErrorCode::invalid_state,
                "readonly field mutation rejects deterministically");
    requireCode(isolate->call(*invokeBadFactory), luax::ErrorCode::wrong_thread,
                "factory output authority rejects before publication");

    auto success = callWith(*isolate, *invoke, {luax::OwnedValue::objectHandle(object())});
    require(success && success->values.size() == 1 && success->values[0].integerIf() &&
                *success->values[0].integerIf() == 16,
            "Host supplied object handle invocation");

    requireCode(callWith(*isolate, *invoke, {luax::OwnedValue::objectHandle(object(3, ownerShard + 1))}),
                luax::ErrorCode::wrong_thread, "wrong owner rejects deterministically");
    requireCode(callWith(*isolate, *invoke, {luax::OwnedValue::objectHandle(object(0))}),
                luax::ErrorCode::stale_handle, "structurally stale object rejects deterministically");
    requireCode(callWith(*isolate, *invoke, {luax::OwnedValue::objectHandle(object(3, ownerShard, moduleEpoch, 0))}),
                luax::ErrorCode::invalid_state, "wrong capability rejects deterministically");
    requireCode(callWith(*isolate, *invoke,
                         {luax::OwnedValue::objectHandle(object(3, ownerShard, moduleEpoch + 1))}),
                luax::ErrorCode::stale_handle, "wrong module epoch rejects deterministically");
    liveGeneration = 4;
    requireCode(callWith(*isolate, *invoke, {luax::OwnedValue::objectHandle(object(3))}),
                luax::ErrorCode::stale_handle, "stale object generation rejects through resolver");
    requireCode(callWith(*isolate, *invokeAsPlayer,
                         {luax::OwnedValue::objectHandle(object(4, ownerShard, moduleEpoch, capability, otherType))}),
                luax::ErrorCode::unsupported_value, "wrong object type rejects through approved codec");

    auto retainedCall = callWith(*isolate, *retainOnce, {luax::OwnedValue::objectHandle(object(4))});
    require(retainedCall && retained && retained->valid() && retainedCall->hostBoundary.retainedBytes == 33,
            "explicit retention charges the shared invocation meter");
    const luax::RetainedValueHandle firstRetained = *retained;
    auto retainedMetrics = isolate->metricsSnapshot();
    require(retainedMetrics && retainedMetrics->host.retainedValueCount == 1 &&
                retainedMetrics->host.retainedValueBytes == 33 &&
                retainedMetrics->host.retainedValuePeakCount == 1 &&
                retainedMetrics->host.retainedValuePeakBytes == 33,
            "retained object live and peak metrics");
    requireCode(callWith(*isolate, *retainOnce, {luax::OwnedValue::objectHandle(object(4))}),
                luax::ErrorCode::resource_limit, "retained object count limit fails closed");

    std::optional<luax::ErrorCode> foreignResolve;
    std::thread foreign([&] {
        auto resolvedOnForeignThread = isolate->resolveRetained(firstRetained);
        if (!resolvedOnForeignThread) {
            foreignResolve = resolvedOnForeignThread.error().code();
        }
    });
    foreign.join();
    require(foreignResolve == luax::ErrorCode::wrong_thread,
            "retained object resolution preserves owner-thread authority");
    auto resolved = isolate->resolveRetained(firstRetained);
    require(resolved && resolved->objectHandleIf() && *resolved->objectHandleIf() == object(4),
            "retained object resolves to detached identity");
    require(isolate->releaseRetained(firstRetained).has_value(), "explicit retained object release");
    requireCode(isolate->releaseRetained(firstRetained), luax::ErrorCode::stale_handle,
                "released retained handle is stale");
    require(callWith(*isolate, *retainOnce, {luax::OwnedValue::objectHandle(object(4))}).has_value(),
            "released retained slot is retryable");
    const luax::RetainedValueHandle unloadRetained = *retained;

    require(isolate->unload(*module).has_value(), "module unload");
    retainedMetrics = isolate->metricsSnapshot();
    require(retainedMetrics && retainedMetrics->host.retainedValueCount == 0 &&
                retainedMetrics->host.retainedValueBytes == 0 &&
                retainedMetrics->host.retainedValueReleases == 2 &&
                retainedMetrics->host.retainedValueRejections == 1 &&
                retainedMetrics->host.descriptorBytes == 0,
            "unload reclaims retained identities without retaining Host objects");
    requireCode(isolate->resolveRetained(unloadRetained), luax::ErrorCode::stale_handle,
                "module unload invalidates retained handles");
    require(player.experience == 16, "script handles never own or destroy the Host object");
    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    return 0;
}
