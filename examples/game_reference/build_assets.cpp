#include "common.hpp"
#include "bundle/ed25519.hpp"
#include <iostream>

int main(int argc, char** argv) {
    try {
        if (argc != 3)
            throw std::runtime_error("usage: luax-reference-assets SOURCE_DIR OUTPUT_DIR");
        const std::filesystem::path sourceDir = argv[1], outputDir = argv[2];
        std::filesystem::create_directories(outputDir);
        // Demonstration key only. The executable host contains no signing seed or compiler.
        Lua::BundleCrypto::Ed25519Seed seed{};
        for (std::size_t i = 0; i < seed.size(); ++i)
            seed[i] = std::byte(71 + i);
        const auto key = Lua::BundleCrypto::ed25519PublicKey(seed);
        reference::write(outputDir / "reference.pub", key);
        reference::write(outputDir / "host-api.luaxapi", reference::take(reference::catalog().encode()));
        for (std::uint64_t epoch : {1ULL, 2ULL}) {
            auto bytes = reference::read(sourceDir / ("reward_v" + std::to_string(epoch) + ".lua"));
            const std::string_view source(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            auto runtime = reference::take(luax::Runtime::create());
            auto isolate = reference::take(runtime->createIsolate());
            auto module = reference::take(isolate.compile(source, "=reward-v" + std::to_string(epoch)));
            luax::Buffer payload;
            reference::check(
                isolate.writeBytecode(module, luax::BinarySink([&](std::span<const std::byte> part) -> luax::Status {
                                          payload.insert(payload.end(), part.begin(), part.end());
                                          return {};
                                      })));
            luax::BundleManifest manifest;
            manifest.compatibility = reference::compatibility();
            manifest.epoch = epoch;
            manifest.sourceDigest = luax::bundleDigest(bytes);
            manifest.bytecodeDigest = luax::bundleDigest(payload);
            manifest.keyId = luax::bundleKeyId(key);
            auto encoded = luax::encodeBundleManifest(manifest);
            manifest.signature = Lua::BundleCrypto::ed25519Sign(seed, luax::bundleManifestSigningBytes(encoded));
            encoded = luax::encodeBundleManifest(manifest);
            luax::Buffer bundle(encoded.begin(), encoded.end());
            bundle.insert(bundle.end(), payload.begin(), payload.end());
            reference::write(outputDir / ("reward_v" + std::to_string(epoch) + ".luxb"), bundle);
            reference::check(isolate.close());
            reference::check(runtime->shutdown());
        }
        Lua::BundleCrypto::secureWipe(seed);
        std::cout << "reference signed assets: " << outputDir << '\n';
        std::cout << "host_api_hash=" << reference::hex(reference::compatibility().hostApi.hash) << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
