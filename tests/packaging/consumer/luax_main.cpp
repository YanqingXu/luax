#include <luax/Types.hpp>
#include <luax/Runtime.hpp>
#include <luax/DevelopmentServices.hpp>
#include <luax/bind/Bind.hpp>

#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

static_assert(std::same_as<luax::u8, std::uint8_t>);
static_assert(std::same_as<luax::u16, std::uint16_t>);
static_assert(std::same_as<luax::u32, std::uint32_t>);
static_assert(std::same_as<luax::u64, std::uint64_t>);
static_assert(std::same_as<luax::i8, std::int8_t>);
static_assert(std::same_as<luax::i16, std::int16_t>);
static_assert(std::same_as<luax::i32, std::int32_t>);
static_assert(std::same_as<luax::isize, std::ptrdiff_t>);
static_assert(std::same_as<luax::f32, float>);
static_assert(std::same_as<luax::Str, std::string>);
static_assert(std::same_as<luax::Vec<luax::i32>, std::vector<std::int32_t>>);
static_assert(std::same_as<luax::Span<const luax::i32, 3>, std::span<const std::int32_t, 3>>);
static_assert(std::same_as<luax::HashMap<luax::Str, luax::i32>, std::unordered_map<std::string, std::int32_t>>);
static_assert(std::same_as<luax::Func<luax::i32(luax::StrView)>, std::function<std::int32_t(std::string_view)>>);
static_assert(std::same_as<luax::UPtr<luax::i32>, std::unique_ptr<std::int32_t>>);
static_assert(std::same_as<luax::WPtr<luax::i32>, std::weak_ptr<std::int32_t>>);
static_assert(std::same_as<luax::Ptr<const luax::i64>, std::shared_ptr<const std::int64_t>>);
static_assert(std::same_as<luax::Var<luax::i64, luax::StrView>, std::variant<std::int64_t, std::string_view>>);
static_assert(std::same_as<luax::Expect<luax::i64, luax::u32>, std::expected<std::int64_t, std::uint32_t>>);
static_assert(std::same_as<luax::Expect<void, luax::u32>, std::expected<void, std::uint32_t>>);
static_assert(std::same_as<luax::Unexpect<luax::u32>, std::unexpected<std::uint32_t>>);
static_assert(std::same_as<decltype(luax::Unexpect<luax::u32>(luax::u32{7})), std::unexpected<std::uint32_t>>);
static_assert(std::same_as<luax::Expect<luax::i64, luax::Error>, luax::Result<luax::i64>>);
static_assert(std::same_as<luax::Expect<void, luax::Error>, luax::Status>);
static_assert(!luax::bind::ValueEncodable<luax::Ptr<int>>);
static_assert(!luax::bind::ValueDecodable<luax::Ptr<int>>);
static_assert(std::same_as<luax::usize, std::size_t>);
static_assert(std::same_as<luax::i64, std::int64_t>);
static_assert(std::same_as<luax::f64, double>);
static_assert(std::same_as<luax::CharPtr, const char*>);
static_assert(std::same_as<luax::StrView, std::string_view>);
static_assert(std::same_as<luax::Opt<luax::i64>, std::optional<std::int64_t>>);
static_assert(std::same_as<luax::Arr<luax::i64, 3>, std::array<std::int64_t, 3>>);

struct InstalledPlayer {
    std::int64_t value = 40;

    std::int64_t add(std::int64_t amount) {
        value += amount;
        return value;
    }
};

template <> struct luax::bind::ObjectHandleTraits<InstalledPlayer> {
    static constexpr luax::TypeTag type{0x504c'4159U, 1};
};

static_assert(luax::currentBytecodeFormat == luax::BytecodeFormatVersion::lux3);
static_assert(luax::bytecodeEndianness == luax::BytecodeEndianness::little);
static_assert(luax::bytecodeWordBytes == 4 && luax::bytecodeIntegerBytes == 8);
static_assert(luax::bytecodeBufferConstantTag == 11);
static_assert(luax::continuationTerminalKindName(luax::ContinuationTerminalKind::timed_out) == "timed_out");
static_assert(std::is_trivially_copyable_v<luax::ExecutionSnapshot>);
static_assert(std::is_trivially_copyable_v<luax::HostBoundarySnapshot>);
static_assert(std::is_trivially_copyable_v<luax::MemoryLedgerSnapshot>);
static_assert(luax::ExecutionSnapshot{}.remainingInstructionBudget == luax::ExecutionLimits::unlimited);
static_assert(luax::HostBoundarySnapshot{}.retainedBytes == 0);
static_assert(luax::MemoryLedgerSnapshot{}.hardLimitBytes == luax::MemoryBudgetLimits::unlimited);
using InstalledTerminalCancel = luax::Status (luax::Isolate::*)(luax::ContinuationHandle, luax::Error) const noexcept;
static_assert(
    std::is_same_v<decltype(static_cast<InstalledTerminalCancel>(&luax::Isolate::cancel)), InstalledTerminalCancel>);

int main() {
    auto transfer = luax::TransferValue::object({
        {"answer", luax::TransferValue::integer(42)},
        {"values", luax::TransferValue::array({luax::TransferValue::boolean(true)})},
    });
    if (!transfer || !luax::validateTransferValue(*transfer)) {
        return 39;
    }
    const luax::AwaitRequest await = luax::RepositoryAwait{"players", "load", luax::TransferValue::integer(7)};
    if (auto validated = luax::validateAwaitRequest(await);
        !validated || validated->kind != luax::AwaitKind::repository) {
        return 40;
    }
    luax::RuntimeConfig runtimeConfig;
    auto completionLimits = luax::bind::AsyncCompletionLimits::fromRuntimeConfig(runtimeConfig);
    if (!completionLimits) {
        return 47;
    }
    auto runtime = luax::Runtime::create(runtimeConfig);
    if (!runtime) {
        return 1;
    }
    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        return 2;
    }
    auto libraries = isolate->compile(R"lua(
        local input=json.decode('{"id":9007199254740993}')
        assert(json.encode(input)=='{"id":9007199254740993}')
        assert(utf8.len(utf8.char(20013,25991))==2)
        assert(buffer.tostring(codec.hexdecode(codec.hexencode('sdk')))=='sdk')
        local stream=random.new(1) local copy=random.clone(stream)
        assert(random.integer(stream,1,100)==random.integer(copy,1,100))
        assert(time.format_utc(0)=='1970-01-01T00:00:00.000Z')
        assert(type(time.now_ms())=='integer')
        assert(debug.info(1).line>0)
        log.info('installed-sdk',{id=input.id})
        return input.id
    )lua",
                                      "=(installed-standard-libraries)");
    if (!libraries || !isolate->configureStandardServices(*libraries, luax::makeDevelopmentStandardServices()))
        return 51;
    auto librariesResult = isolate->call(*libraries);
    if (!librariesResult || librariesResult->values.size() != 1 || !librariesResult->values[0].integerIf() ||
        *librariesResult->values[0].integerIf() != 9007199254740993LL)
        return 52;
    if (!isolate->unload(*libraries))
        return 53;
    auto initialMemory = isolate->memorySnapshot();
    if (!initialMemory || initialMemory->generation.liveBytes == 0 ||
        initialMemory->generation.peakBytes < initialMemory->generation.liveBytes ||
        initialMemory->process.liveBytes != initialMemory->generation.liveBytes) {
        return 25;
    }
    auto initialMetrics = isolate->metricsSnapshot();
    if (!initialMetrics || initialMetrics->memory.generation.liveBytes != initialMemory->generation.liveBytes ||
        luax::memoryCategoryName(luax::MemoryCategory::compiler) != "compiler" ||
        initialMetrics->memory.generation.categories.size() != luax::memoryCategoryCount ||
        initialMetrics->continuation.activeContinuations != 0 ||
        initialMetrics->continuation.lastWinner != luax::ContinuationTerminalKind::none) {
        return 30;
    }
    constexpr luax::StrView program =
        "function add(left, right) return left + right end "
        "function integer_add(left, right) return integer.add(left, right) end "
        "function bit32_not(value) return bit32.bnot(value) end "
        "function base_probe(value) local ok, text = pcall(function() return tostring(value) end) "
        "return type(value), tonumber('2a', 16), ok, text, math.max(value, 40), math.sqrt(81), "
        "string.upper('installed'), string.format('%04d', value), "
        "(function() local values = {3, 1, 2}; table.sort(values); return table.concat(values, '') end)() end "
        "function call_host(value) return installed_host(value) end "
        "function call_host_text(value) return installed_host(value) end "
        "function await_probe() local value = installed_suspend(); return value + 1 end "
        "function class_probe() local player = InstalledPlayer.find(0); "
        "return player.value, player:add(2) end "
        "function buffer_probe(input) local value = buffer.create(8); buffer.writei64(value, 0, 42); "
        "return buffer.readi64(value, 0), buffer.len(input), value end "
        "return installed_host(41)";
    auto module =
        isolate->compile(luax::SourceProvider::fromBytes(std::as_bytes(luax::Span<const char>{program})),
                         "=(installed-consumer)");
    if (!module) {
        return 3;
    }
    luax::Vec<std::byte> bytecode;
    auto written =
        isolate->writeBytecode(*module, luax::BinarySink([&bytecode](luax::Span<const std::byte> bytes) -> luax::Status {
            bytecode.insert(bytecode.end(), bytes.begin(), bytes.end());
            return {};
        }));
    if (!written) {
        return 4;
    }
    auto loaded = isolate->loadBytecode(bytecode, "=(installed-bytecode-consumer)");
    if (!loaded) {
        return 5;
    }
    const auto makeHost = [] {
        return luax::bind::overload([](std::int64_t value) { return value + 1; },
                                    [](luax::Str value) { return value + "-installed"; });
    };
    auto host = isolate->registerHostFunction(*module, "installed_host", makeHost());
    if (!host) {
        return 6;
    }
    auto loadedHost = isolate->registerHostFunction(*loaded, "installed_host", makeHost());
    if (!loadedHost) {
        return 7;
    }
    auto installedSuspend = isolate->registerHostFunction(
        *module, "installed_suspend", luax::bind::function([]() -> luax::bind::AsyncReturn<std::int64_t> {
            return luax::bind::AsyncReturn<std::int64_t>(luax::AwaitRequest{luax::TimerAwait{1}}, 11);
        }));
    if (!installedSuspend) {
        return 41;
    }
    using InstalledPlayerHandle = luax::bind::ActorObjectHandle<InstalledPlayer>;
    InstalledPlayer installedPlayer;
    auto playerBuilder = luax::bind::class_<InstalledPlayerHandle>(
        "InstalledPlayer", {5, 7, 0x10},
        [&installedPlayer](
            const InstalledPlayerHandle& handle) -> luax::Result<std::reference_wrapper<InstalledPlayer>> {
            if (handle.handle().slot != 0 || handle.handle().generation != 1) {
                return std::unexpected(luax::Error(luax::ErrorCode::stale_handle, luax::ErrorPhase::execution,
                                                   "installed player is stale"));
            }
            return std::ref(installedPlayer);
        });
    playerBuilder.field("value", &InstalledPlayer::value)
        .method("add", &InstalledPlayer::add)
        .factory("find", []([[maybe_unused]] std::int64_t slot) {
            return InstalledPlayerHandle({{0x504c'4159U, 1}, 0, 1, 5, 7, 0x10});
        });
    if (!isolate->registerHostClass(*module, playerBuilder.build())) {
        return 36;
    }
    auto initialized = isolate->call(*module);
    if (!initialized || initialized->values.size() != 1 || initialized->values[0].integerIf() == nullptr ||
        *initialized->values[0].integerIf() != 42) {
        return 8;
    }
    auto loadedInitialized = isolate->call(*loaded);
    if (!loadedInitialized || loadedInitialized->values.size() != 1 ||
        loadedInitialized->values[0].integerIf() == nullptr || *loadedInitialized->values[0].integerIf() != 42) {
        return 9;
    }
    auto add = isolate->findFunction(*module, "add");
    if (!add) {
        return 10;
    }
    const std::array argumentValues{luax::OwnedValue::number(20), luax::OwnedValue::number(22)};
    const std::array arguments{argumentValues[0].view(), argumentValues[1].view()};
    auto result = isolate->call(*add, arguments);
    if (!result || result->values.size() != 1 || result->values[0].numberIf() == nullptr ||
        std::abs(*result->values[0].numberIf() - 42.0) > 0.000001) {
        return 11;
    }
    auto callHost = isolate->findFunction(*module, "call_host");
    if (!callHost) {
        return 12;
    }
    const auto hostArgument = luax::OwnedValue::integer(99);
    const std::array hostArguments{hostArgument.view()};
    auto hostResult = isolate->call(*callHost, hostArguments);
    if (!hostResult || hostResult->values.size() != 1 || hostResult->values[0].integerIf() == nullptr ||
        *hostResult->values[0].integerIf() != 100) {
        return 13;
    }
    auto callHostText = isolate->findFunction(*module, "call_host_text");
    if (!callHostText) {
        return 28;
    }
    const auto hostTextArgument = luax::OwnedValue::string("typed");
    const std::array hostTextArguments{hostTextArgument.view()};
    auto hostTextResult = isolate->call(*callHostText, hostTextArguments);
    if (!hostTextResult || hostTextResult->values.size() != 1 || hostTextResult->values[0].stringIf() == nullptr ||
        *hostTextResult->values[0].stringIf() != "typed-installed") {
        return 29;
    }
    auto classProbe = isolate->findFunction(*module, "class_probe");
    if (!classProbe) {
        return 37;
    }
    auto classResult = isolate->call(*classProbe);
    if (!classResult || classResult->values.size() != 2 || classResult->values[0].integerIf() == nullptr ||
        *classResult->values[0].integerIf() != 40 || classResult->values[1].integerIf() == nullptr ||
        *classResult->values[1].integerIf() != 42 || installedPlayer.value != 42) {
        return 38;
    }
    auto integerAdd = isolate->findFunction(*module, "integer_add");
    if (!integerAdd) {
        return 14;
    }
    const std::array integerValues{luax::OwnedValue::integer(20), luax::OwnedValue::integer(22)};
    const std::array integerArguments{integerValues[0].view(), integerValues[1].view()};
    auto integerResult = isolate->call(*integerAdd, integerArguments);
    if (!integerResult || integerResult->values.size() != 1 || integerResult->values[0].integerIf() == nullptr ||
        *integerResult->values[0].integerIf() != 42) {
        return 15;
    }
    auto typedIntegerResult =
        luax::bind::callAs<std::int64_t>(*isolate, *integerAdd, std::int64_t{20}, std::int64_t{22});
    if (!typedIntegerResult || *typedIntegerResult != 42) {
        return 27;
    }
    auto bit32Not = isolate->findFunction(*module, "bit32_not");
    if (!bit32Not) {
        return 16;
    }
    const auto bit32Value = luax::OwnedValue::integer(0);
    const std::array bit32Arguments{bit32Value.view()};
    auto bit32Result = isolate->call(*bit32Not, bit32Arguments);
    if (!bit32Result || bit32Result->values.size() != 1 || bit32Result->values[0].integerIf() == nullptr ||
        *bit32Result->values[0].integerIf() != 4294967295LL) {
        return 17;
    }
    auto baseProbe = isolate->findFunction(*module, "base_probe");
    if (!baseProbe) {
        return 18;
    }
    const auto baseValue = luax::OwnedValue::integer(42);
    const std::array baseArguments{baseValue.view()};
    auto baseResult = isolate->call(*baseProbe, baseArguments);
    if (!baseResult || baseResult->values.size() != 9 || baseResult->values[0].stringIf() == nullptr ||
        *baseResult->values[0].stringIf() != "integer" || baseResult->values[1].integerIf() == nullptr ||
        *baseResult->values[1].integerIf() != 42 || baseResult->values[2].booleanIf() == nullptr ||
        !*baseResult->values[2].booleanIf() || baseResult->values[3].stringIf() == nullptr ||
        *baseResult->values[3].stringIf() != "42" || baseResult->values[4].integerIf() == nullptr ||
        *baseResult->values[4].integerIf() != 42 || baseResult->values[5].numberIf() == nullptr ||
        *baseResult->values[5].numberIf() != 9.0 || baseResult->values[6].stringIf() == nullptr ||
        *baseResult->values[6].stringIf() != "INSTALLED" || baseResult->values[7].stringIf() == nullptr ||
        *baseResult->values[7].stringIf() != "0042" || baseResult->values[8].stringIf() == nullptr ||
        *baseResult->values[8].stringIf() != "123") {
        return 19;
    }

    auto bufferProbe = isolate->findFunction(*module, "buffer_probe");
    if (!bufferProbe) {
        return 34;
    }
    const auto bufferValue = luax::OwnedValue::buffer(luax::Buffer{std::byte{1}, std::byte{2}, std::byte{3}});
    const std::array bufferArguments{bufferValue.view()};
    auto bufferResult = isolate->call(*bufferProbe, bufferArguments);
    if (!bufferResult || bufferResult->values.size() != 3 || bufferResult->values[0].integerIf() == nullptr ||
        *bufferResult->values[0].integerIf() != 42 || bufferResult->values[1].integerIf() == nullptr ||
        *bufferResult->values[1].integerIf() != 3 || bufferResult->values[2].bufferIf() == nullptr ||
        bufferResult->values[2].bufferIf()->size() != 8) {
        return 35;
    }

    auto awaitProbe = isolate->findFunction(*module, "await_probe");
    if (!awaitProbe) {
        return 42;
    }
    auto installedDispatch = isolate->dispatch(*awaitProbe);
    auto* installedSuspension =
        installedDispatch ? std::get_if<luax::ExecutionSuspended>(&*installedDispatch) : nullptr;
    if (installedSuspension == nullptr || !installedSuspension->continuation.valid()) {
        return 43;
    }
    luax::bind::AsyncCompletionEncoder<luax::bind::AsyncReturn<std::int64_t>> completionEncoder(
        std::move(*completionLimits));
    auto installedCompletion = completionEncoder.encode(41);
    if (!installedCompletion.succeeded()) {
        return 48;
    }
    auto installedResume = isolate->resume(installedSuspension->continuation, installedCompletion.values());
    auto* installedCompleted = installedResume ? std::get_if<luax::ExecutionCompleted>(&*installedResume) : nullptr;
    if (installedCompleted == nullptr || installedCompleted->result.values.size() != 1 ||
        installedCompleted->result.values[0].integerIf() == nullptr ||
        *installedCompleted->result.values[0].integerIf() != 42) {
        return 44;
    }
    auto installedCancelDispatch = isolate->dispatch(*awaitProbe);
    auto* installedCancelPending =
        installedCancelDispatch ? std::get_if<luax::ExecutionSuspended>(&*installedCancelDispatch) : nullptr;
    if (installedCancelPending == nullptr || !isolate->cancel(installedCancelPending->continuation)) {
        return 45;
    }
    auto installedContinuationMetrics = isolate->metricsSnapshot();
    if (!installedContinuationMetrics || installedContinuationMetrics->continuation.activeContinuations != 0 ||
        installedContinuationMetrics->continuation.completedWins != 1 ||
        installedContinuationMetrics->continuation.cancelledWins != 1 ||
        installedContinuationMetrics->continuation.continuationReleases != 2) {
        return 46;
    }

    auto cancellation = isolate->cancellationHandle();
    if (!cancellation || !static_cast<bool>(*cancellation)) {
        return 20;
    }
    auto debugInterrupt = isolate->debugInterruptHandle();
    if (!debugInterrupt || !static_cast<bool>(*debugInterrupt)) {
        return 32;
    }
    debugInterrupt->requestInterrupt();
    std::uint64_t safepoints = 0;
    bool observedDebugInterrupt = false;
    luax::ExecutionOptions observed;
    observed.limits.instructionBudget = 100;
    observed.limits.finalizerBudgetPerDrain = 4;
    observed.observerInterval = 1;
    observed.observer =
        luax::ExecutionObserver([&safepoints, &observedDebugInterrupt](
                                    const luax::Safepoint& safepoint) -> luax::Result<luax::SafepointAction> {
            ++safepoints;
            observedDebugInterrupt |= safepoint.kind == luax::SafepointKind::debug_interrupt;
            return luax::SafepointAction::continue_execution;
        });
    auto observedResult = isolate->call(*add, arguments, std::move(observed));
    auto execution = isolate->executionSnapshot();
    if (!observedResult || safepoints == 0 || !observedDebugInterrupt || !execution ||
        execution->consumedInstructions == 0 || execution->debugInterruptSafepoints != 1 ||
        execution->observerNotifications != safepoints || execution->debugInterruptRequested ||
        execution->stopReason != luax::StopReason::none) {
        return 21;
    }
    auto finalMemory = isolate->memorySnapshot();
    if (!finalMemory ||
        finalMemory->generation.successfulAllocations <= initialMemory->generation.successfulAllocations ||
        finalMemory->generation.peakBytes < finalMemory->generation.liveBytes) {
        return 26;
    }
    auto finalMetrics = isolate->metricsSnapshot();
    const auto& compilerCategory =
        finalMetrics
            ? finalMetrics->memory.generation.categories[luax::memoryCategoryIndex(luax::MemoryCategory::compiler)]
            : initialMetrics->memory.generation.categories[0];
    if (!finalMetrics || finalMetrics->memory.generation.liveBytes != finalMemory->generation.liveBytes ||
        finalMetrics->gc.totalWorkUnits !=
            finalMetrics->gc.markWorkUnits + finalMetrics->gc.sweepWorkUnits + finalMetrics->gc.finalizerWorkUnits ||
        compilerCategory.peakBytes == 0 || compilerCategory.successfulAllocations == 0 ||
        finalMetrics->host.completedInvocations == 0 || finalMetrics->host.argumentBytes == 0 ||
        finalMetrics->host.descriptorBytes == 0) {
        return 31;
    }
    if (!isolate->close()) {
        return 22;
    }
    if (static_cast<bool>(*cancellation)) {
        return 23;
    }
    if (static_cast<bool>(*debugInterrupt)) {
        return 33;
    }
    return (*runtime)->shutdown() ? 0 : 24;
}
