#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax Host-boundary meter contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        fail(message);
    }
}

template <typename T> void requireCode(const luax::Result<T>& result, luax::ErrorCode code, std::string_view message) {
    require(!result && result.error().code() == code, message);
}

[[nodiscard]] luax::ModuleHandle loadModule(const luax::Isolate& isolate, std::string_view name) {
    auto module = isolate.compile("return 1", name);
    require(module.has_value(), "module compilation");
    require(isolate.call(*module).has_value(), "module initialization");
    return *module;
}

[[nodiscard]] luax::HostFunction emptyHostFunction() {
    return luax::HostFunction([](luax::HostCallContext&, std::span<const luax::ValueView>)
                                  -> luax::Result<luax::HostStep> { return luax::HostStep::completed(); });
}

void verifyDescriptorBudgetIsTransactional() {
    luax::RuntimeConfig config;
    config.hostBoundary.descriptorBytes = 32;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "descriptor runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "descriptor isolate creation");
    const luax::ModuleHandle module = loadModule(*isolate, "=(descriptor-meter)");

    auto rejected = isolate->registerHostFunction(module, "too_large", emptyHostFunction());
    requireCode(rejected, luax::ErrorCode::resource_limit, "descriptor budget rejection");
    require(!isolate->findFunction(module, "too_large"), "rejected descriptor is not published");
    auto afterRejection = isolate->metricsSnapshot();
    require(afterRejection && afterRejection->host.descriptorBytes == 0 &&
                afterRejection->host.rejectedCharges == 1,
            "descriptor rejection leaves no live descriptor bytes");

    auto retried = isolate->registerHostFunction(module, "x", emptyHostFunction());
    require(retried.has_value(), "smaller descriptor retry succeeds");
    auto afterRetry = isolate->metricsSnapshot();
    require(afterRetry && afterRetry->host.descriptorBytes == 25 &&
                afterRetry->host.descriptorPeakBytes == 25,
            "descriptor retry publishes one exact logical descriptor");

    require(isolate->unload(module).has_value(), "descriptor module unload");
    auto afterUnload = isolate->metricsSnapshot();
    require(afterUnload && afterUnload->host.descriptorBytes == 0 &&
                afterUnload->host.descriptorPeakBytes == 25,
            "module unload releases live descriptor bytes without erasing the peak");
    require(isolate->close().has_value(), "descriptor isolate close");
    require((*runtime)->shutdown().has_value(), "descriptor runtime shutdown");
}

void verifyConversionBudgetRejectsBeforeCallable() {
    luax::RuntimeConfig config;
    config.hostBoundary.conversionBytes = 20;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "conversion runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "conversion isolate creation");
    const luax::ModuleHandle module = loadModule(*isolate, "=(conversion-meter)");

    bool called = false;
    auto function = isolate->registerHostFunction(
        module, "bound", luax::bind::function([&](std::int64_t value) {
            called = true;
            return value;
        }));
    require(function.has_value(), "conversion function registration");
    const luax::OwnedValue argument = luax::OwnedValue::integer(7);
    const std::array arguments{argument.view()};
    auto rejected = isolate->call(*function, arguments);
    require(!rejected && rejected.error().code() == luax::ErrorCode::resource_limit &&
                rejected.error().stopReason() == luax::StopReason::memory_limit && rejected.error().budget() &&
                rejected.error().budget()->limit == 20 && !called,
            "conversion budget rejects before the typed callable");
    auto snapshot = isolate->lastHostBoundarySnapshot();
    require(snapshot && snapshot->conversionBytes == 18 && snapshot->argumentBytes == 18 &&
                snapshot->rejectedCharges == 1,
            "failed conversion publishes the exact shared boundary ledger");

    require(isolate->close().has_value(), "conversion isolate close");
    require((*runtime)->shutdown().has_value(), "conversion runtime shutdown");
}

} // namespace

int main() {
    luax::RuntimeConfig invalidConfig;
    invalidConfig.hostBoundary.copyBytes = 0;
    auto invalidRuntime = luax::Runtime::create(invalidConfig);
    requireCode(invalidRuntime, luax::ErrorCode::invalid_argument,
                "zero Host-boundary limit fails Runtime configuration closed");

    const auto integer = [](std::int64_t value) { return value; };
    const auto string = [](std::string value) { return value; };
    const luax::HostFunction first = luax::bind::overload(integer, string);
    const luax::HostFunction second = luax::bind::overload(string, integer);
    require(first.descriptor().signatures.size() == 2 && second.descriptor().signatures.size() == 2 &&
                first.descriptor().compatibilityIdentity != 0 &&
                first.descriptor().compatibilityIdentity == second.descriptor().compatibilityIdentity,
            "Bind descriptor compatibility identity is independent of overload order");
    require(first.descriptor().signatures[0].arguments.size() == 1 &&
                first.descriptor().signatures[0].results.size() == 1,
            "Bind descriptor publishes argument and result shapes");

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");
    const luax::ModuleHandle module = loadModule(*isolate, "=(host-boundary-meter)");

    bool descriptorObserved = false;
    luax::HostFunctionDescriptor manualDescriptor;
    manualDescriptor.signatures.push_back(
        {{{luax::HostValueShapeKind::integer, {}, false}},
         {{luax::HostValueShapeKind::string, {}, false}}});
    manualDescriptor.capability = 77;
    manualDescriptor.baseNativeWork = 3;
    manualDescriptor.compatibilityIdentity = 123;
    luax::HostFunction manual(
        std::move(manualDescriptor),
        [&](luax::HostCallContext& context, std::span<const luax::ValueView> arguments)
            -> luax::Result<luax::HostStep> {
            descriptorObserved = context.functionName() == "manual" && context.descriptor().name == "manual" &&
                                 context.descriptor().capability == 77 &&
                                 context.descriptor().baseNativeWork == 3 &&
                                 context.descriptor().compatibilityIdentity == 123 && arguments.size() == 1;
            if (auto status = context.consumeNativeWork(2); !status) {
                return std::unexpected(std::move(status).error());
            }
            if (auto status = context.consumeConversionBytes(13); !status) {
                return std::unexpected(std::move(status).error());
            }
            if (auto status = context.reserveRetainedBytes(7); !status) {
                return std::unexpected(std::move(status).error());
            }
            if (auto status = context.consumeEffectBytes(11); !status) {
                return std::unexpected(std::move(status).error());
            }
            return luax::HostStep::completed({luax::OwnedValue::string("ok")});
        });
    auto manualHandle = isolate->registerHostFunction(module, "manual", std::move(manual));
    require(manualHandle.has_value(), "manual Host function registration");

    auto bound = luax::bind::function([](std::int64_t value) { return std::to_string(value); });
    require(bound.descriptor().signatures.size() == 1 && bound.descriptor().signatures[0].arguments.size() == 1 &&
                bound.descriptor().signatures[0].arguments[0].kind == luax::HostValueShapeKind::integer &&
                bound.descriptor().signatures[0].results[0].kind == luax::HostValueShapeKind::string,
            "Bind creates an immutable typed descriptor before registration");
    auto boundHandle = isolate->registerHostFunction(module, "bound", std::move(bound));
    require(boundHandle.has_value(), "Bind Host function registration");

    luax::HostFunctionDescriptor equivalentDescriptor;
    equivalentDescriptor.signatures.push_back(
        {{{luax::HostValueShapeKind::integer, {}, false}},
         {{luax::HostValueShapeKind::string, {}, false}}});
    auto equivalentHandle = isolate->registerHostFunction(
        module, "manual_equivalent",
        luax::HostFunction(
            std::move(equivalentDescriptor),
            [](luax::HostCallContext& context,
               std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                if (auto status = context.consumeNativeWork(2); !status) {
                    return std::unexpected(std::move(status).error());
                }
                if (auto status = context.consumeConversionBytes(19); !status) {
                    return std::unexpected(std::move(status).error());
                }
                return luax::HostStep::completed({luax::OwnedValue::string("7")});
            }));
    require(equivalentHandle.has_value(), "equivalent manual Host function registration");

    const luax::OwnedValue seven = luax::OwnedValue::integer(7);
    const std::array arguments{seven.view()};
    auto beforeManual = isolate->metricsSnapshot();
    auto manualResult = isolate->call(*manualHandle, arguments);
    auto afterManual = isolate->metricsSnapshot();
    require(manualResult && manualResult->values.size() == 1 && manualResult->values[0].stringIf() &&
                *manualResult->values[0].stringIf() == "ok" && descriptorObserved,
            "manual Host descriptor is bound before callback publication");
    const luax::HostBoundarySnapshot& manualMeter = manualResult->hostBoundary;
    require(manualMeter.argumentBytes == 18 && manualMeter.resultBytes == 22 && manualMeter.copyBytes == 4 &&
                manualMeter.conversionBytes == 53 && manualMeter.retainedBytes == 7 &&
                manualMeter.effectBytes == 11 && manualMeter.nativeWorkUnits == 5 &&
                manualMeter.rejectedCharges == 0,
            "manual Host call uses exact stable logical units");
    require(beforeManual && afterManual &&
                afterManual->host.argumentBytes - beforeManual->host.argumentBytes == manualMeter.argumentBytes &&
                afterManual->host.resultBytes - beforeManual->host.resultBytes == manualMeter.resultBytes &&
                afterManual->host.nativeWorkUnits - beforeManual->host.nativeWorkUnits == 5 &&
                afterManual->host.completedInvocations - beforeManual->host.completedInvocations == 1,
            "cumulative Host metrics equal the per-invocation ledger delta");
    auto lastManual = isolate->lastHostBoundarySnapshot();
    require(lastManual && lastManual->conversionBytes == manualMeter.conversionBytes &&
                lastManual->nativeWorkUnits == manualMeter.nativeWorkUnits,
            "last Host snapshot preserves a completed manual invocation");

    auto boundResult = isolate->call(*boundHandle, arguments);
    require(boundResult && boundResult->values[0].stringIf() && *boundResult->values[0].stringIf() == "7" &&
                boundResult->hostBoundary.argumentBytes == 18 && boundResult->hostBoundary.resultBytes == 20 &&
                boundResult->hostBoundary.copyBytes == 2 && boundResult->hostBoundary.conversionBytes == 57 &&
                boundResult->hostBoundary.nativeWorkUnits == 3,
            "Bind decode and return construction share the manual Host boundary meter");
    auto equivalentResult = isolate->call(*equivalentHandle, arguments);
    require(equivalentResult &&
                equivalentResult->hostBoundary.argumentBytes == boundResult->hostBoundary.argumentBytes &&
                equivalentResult->hostBoundary.resultBytes == boundResult->hostBoundary.resultBytes &&
                equivalentResult->hostBoundary.copyBytes == boundResult->hostBoundary.copyBytes &&
                equivalentResult->hostBoundary.conversionBytes == boundResult->hostBoundary.conversionBytes &&
                equivalentResult->hostBoundary.nativeWorkUnits == boundResult->hostBoundary.nativeWorkUnits,
            "an equivalently accounted manual HostFunction matches Bind exactly");

    luax::ExecutionOptions insufficientWork;
    insufficientWork.limits.nativeWorkBudget = 2;
    auto nativeRejected = isolate->call(*boundHandle, arguments, std::move(insufficientWork));
    require(!nativeRejected && nativeRejected.error().code() == luax::ErrorCode::resource_limit &&
                nativeRejected.error().stopReason() == luax::StopReason::native_work_limit,
            "Bind base, decode, and encode work share ExecutionLimits native work");
    auto failedNative = isolate->lastHostBoundarySnapshot();
    require(failedNative && failedNative->nativeWorkUnits == 2,
            "failed native-work invocation publishes only consumed work");
    auto failedInvocationMemory = isolate->lastInvocationMemorySnapshot();
    require(failedInvocationMemory && failedInvocationMemory->liveBytes == 0,
            "failed Host invocation releases its physical invocation ledger");

    const luax::OwnedValue bad = luax::OwnedValue::string("bad");
    const std::array badArguments{bad.view()};
    auto decodeRejected = isolate->call(*boundHandle, badArguments);
    requireCode(decodeRejected, luax::ErrorCode::unsupported_value, "Bind decode rejection");
    auto failedDecode = isolate->lastHostBoundarySnapshot();
    require(failedDecode && failedDecode->diagnosticBytes > 0 && failedDecode->diagnosticBytes <= 4096 &&
                failedDecode->nativeWorkUnits == 2,
            "Bind diagnostics exist only on the bounded failure path");

    auto liveDescriptors = isolate->metricsSnapshot();
    require(liveDescriptors && liveDescriptors->host.descriptorBytes > 0 &&
                liveDescriptors->host.descriptorPeakBytes >= liveDescriptors->host.descriptorBytes,
            "registered manual and Bind descriptors are visible in Isolate metrics");
    require(isolate->unload(module).has_value(), "module unload");
    auto releasedDescriptors = isolate->metricsSnapshot();
    require(releasedDescriptors && releasedDescriptors->host.descriptorBytes == 0,
            "module unload releases all Host descriptor bytes");

    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");

    verifyDescriptorBudgetIsTransactional();
    verifyConversionBudgetRejectsBeforeCallable();
    std::cout << "Luax Host-boundary meter contract passed\n";
    return 0;
}
