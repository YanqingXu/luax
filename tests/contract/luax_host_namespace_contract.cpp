#include <luax/Runtime.hpp>

#include <array>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <type_traits>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax Host namespace contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

void requireCode(const luax::Status& status, luax::ErrorCode code, const std::string& message) {
    require(!status && status.error().code() == code, message);
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

luax::HostFunction echoFunction(luax::TypeTag playerType, std::string name) {
    luax::HostFunctionDescriptor descriptor;
    descriptor.name = std::move(name);
    descriptor.compatibilityIdentity = 101;
    descriptor.signatures.push_back({
        .arguments = {{luax::HostValueShapeKind::tagged_scalar, playerType, false}},
        .results = {{luax::HostValueShapeKind::tagged_scalar, playerType, false}},
    });
    return luax::HostFunction(
        std::move(descriptor),
        [](luax::HostCallContext&, std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            require(arguments.size() == 1 && arguments.front().taggedScalarIf() != nullptr,
                    "echo receives one tagged scalar");
            return luax::HostStep::completed(
                {luax::OwnedValue::taggedScalar(*arguments.front().taggedScalarIf())});
        });
}

luax::HostFunction awaitFunction(luax::TypeTag playerType) {
    luax::HostFunctionDescriptor descriptor;
    descriptor.name = "rpc.await";
    descriptor.compatibilityIdentity = 102;
    descriptor.signatures.push_back({
        .arguments = {{luax::HostValueShapeKind::tagged_scalar, playerType, false}},
        .results = {{luax::HostValueShapeKind::tagged_scalar, playerType, false},
                    {luax::HostValueShapeKind::string, {}, false},
                    {luax::HostValueShapeKind::integer, {}, false}},
        .resultMode = luax::HostFunctionResultMode::structured_async,
    });
    return luax::HostFunction(
        std::move(descriptor),
        [](luax::HostCallContext&, std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            require(arguments.size() == 1 && arguments.front().taggedScalarIf() != nullptr,
                    "await receives one tagged scalar");
            return luax::HostStep::suspended({
                .request = luax::RpcAwait{
                    "profile", "read", luax::TransferValue::taggedScalar(*arguments.front().taggedScalarIf())},
                .retainedBytes = 7,
            });
        });
}

} // namespace

int main() {
    static_assert(!std::is_copy_constructible_v<luax::HostNamespace>);
    static_assert(std::is_nothrow_move_constructible_v<luax::HostNamespace>);

    constexpr luax::TypeTag playerType{0x504c4159U, 1};
    luax::RuntimeConfig config;
    config.taggedScalarTypes.push_back({playerType, "YanGame.PlayerId", 64});
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    auto module = isolate->compile(R"lua(
        function load(player_id) return db.load_player(player_id) end
        function load_async(player_id)
            local loaded_id, name, level = rpc.await(player_id)
            return loaded_id, name, level + 1
        end
        function constants()
            return Message.LoginRequest, Message.LoginResponse, Domain.MaxPlayer
        end
        function mutate_namespace() rpc.await = nil end
        function call_recovered(value) return recovered.echo(value) end
        return true
    )lua", "=(host-namespace)");
    require(module.has_value(), "module compilation");

    luax::HostNamespace message("Message");
    message.add(luax::HostNamespaceEntry::constant("LoginRequest", luax::OwnedValue::integer(1001)));
    message.add(luax::HostNamespaceEntry::constant("LoginResponse", luax::OwnedValue::integer(1002)));
    require(isolate->registerHostNamespace(*module, std::move(message)).has_value(),
            "message constants registration");

    luax::HostNamespace domain("Domain");
    domain.add(luax::HostNamespaceEntry::constant(
        "MaxPlayer", luax::OwnedValue::taggedScalar(playerType, 0xffff'ffff'ffff'ffffULL)));
    require(isolate->registerHostNamespace(*module, std::move(domain)).has_value(),
            "tagged scalar constant registration");

    luax::HostNamespace database("db");
    database.add(luax::HostNamespaceEntry::function("load_player", echoFunction(playerType, "db.load_player")));
    require(isolate->registerHostNamespace(*module, std::move(database)).has_value(),
            "database namespace registration");

    luax::HostNamespace rpc("rpc");
    rpc.add(luax::HostNamespaceEntry::function("await", awaitFunction(playerType)));
    require(isolate->registerHostNamespace(*module, std::move(rpc)).has_value(),
            "RPC namespace registration");

    luax::HostNamespace duplicate("recovered");
    duplicate.add(luax::HostNamespaceEntry::constant("echo", luax::OwnedValue::integer(1)));
    duplicate.add(luax::HostNamespaceEntry::constant("echo", luax::OwnedValue::integer(2)));
    requireCode(isolate->registerHostNamespace(*module, std::move(duplicate)), luax::ErrorCode::invalid_argument,
                "duplicate entry rejects the whole namespace");
    luax::HostNamespace recovered("recovered");
    recovered.add(luax::HostNamespaceEntry::function("echo", echoFunction(playerType, "recovered.echo")));
    require(isolate->registerHostNamespace(*module, std::move(recovered)).has_value(),
            "failed namespace leaves no partial publication");

    require(isolate->call(*module).has_value(), "module initialization");
    const luax::OwnedValue player = luax::OwnedValue::taggedScalar(playerType, 0xfedc'ba98'7654'3210ULL);
    const std::array arguments{player.view()};
    auto loaded = isolate->call(find(*isolate, *module, "load"), arguments);
    require(loaded && loaded->values.size() == 1 && loaded->values.front().taggedScalarIf() != nullptr &&
                *loaded->values.front().taggedScalarIf() == *player.taggedScalarIf(),
            "dotted Host function preserves full-width tagged scalar");

    auto step = isolate->dispatch(find(*isolate, *module, "load_async"), arguments);
    require(step.has_value(), "structured await dispatch");
    auto* suspended = std::get_if<luax::ExecutionSuspended>(&*step);
    require(suspended != nullptr, "dotted Host function suspends the VM");
    const auto* request = std::get_if<luax::RpcAwait>(&suspended->request);
    require(request != nullptr && request->service == "profile" && request->method == "read" &&
                request->payload.taggedScalarIf() != nullptr &&
                *request->payload.taggedScalarIf() == *player.taggedScalarIf(),
            "await request preserves canonical operation and tagged payload");
    const std::array completion{luax::TransferValue::taggedScalar(*player.taggedScalarIf()),
                                luax::TransferValue::string("Ada"), luax::TransferValue::integer(40)};
    auto resumed = isolate->resume(suspended->continuation, completion);
    require(resumed.has_value(), "structured await resume");
    auto* completed = std::get_if<luax::ExecutionCompleted>(&*resumed);
    require(completed != nullptr && completed->result.values.size() == 3 &&
                completed->result.values[0].taggedScalarIf() != nullptr &&
                *completed->result.values[0].taggedScalarIf() == *player.taggedScalarIf() &&
                completed->result.values[1].stringIf() != nullptr &&
                *completed->result.values[1].stringIf() == "Ada" &&
                completed->result.values[2].integerIf() != nullptr &&
                *completed->result.values[2].integerIf() == 41,
            "resumed namespace call completes the original frame");

    auto constants = isolate->call(find(*isolate, *module, "constants"));
    require(constants && constants->values.size() == 3 && constants->values[0].integerIf() != nullptr &&
                *constants->values[0].integerIf() == 1001 && constants->values[2].taggedScalarIf() != nullptr &&
                constants->values[2].taggedScalarIf()->bits == 0xffff'ffff'ffff'ffffULL,
            "readonly namespace constants retain exact value kinds");
    auto mutation = isolate->call(find(*isolate, *module, "mutate_namespace"));
    require(!mutation && mutation.error().code() == luax::ErrorCode::runtime_error,
            "namespace table rejects script mutation");
    auto recoveredCall = isolate->call(find(*isolate, *module, "call_recovered"), arguments);
    require(recoveredCall && recoveredCall->values.front().taggedScalarIf() != nullptr,
            "transactional retry publishes a usable namespace");

    require(isolate->unload(*module).has_value(), "module unload");
    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    return 0;
}
