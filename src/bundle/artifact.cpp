#include <luax/Bundle.hpp>

#include "bundle/ed25519.hpp"
#include "common/sha256.hpp"

#include <algorithm>
#include <span>

namespace luax {

BundleDigest bundleDigest(luax::Span<const std::byte> bytes) noexcept {
    return luax::core::sha256(bytes);
}

BundleKeyId bundleKeyId(const BundlePublicKey& publicKey) noexcept {
    const BundleDigest digest = bundleDigest(publicKey);
    BundleKeyId result{};
    std::copy_n(digest.begin(), result.size(), result.begin());
    return result;
}

BundleManifestResult verifySignedBundle(luax::Span<const std::byte> encodedBundle,
                                        const BundlePublicKey& publicKey) noexcept {
    if (encodedBundle.size() < bundleManifestEncodedBytes) {
        return luax::Unexpect<luax::BundleManifestError>(
            BundleManifestError{BundleManifestErrorCode::invalid_size, BundleManifestField::manifest});
    }
    if (encodedBundle.size() == bundleManifestEncodedBytes) {
        return luax::Unexpect<luax::BundleManifestError>(
            BundleManifestError{BundleManifestErrorCode::missing_payload, BundleManifestField::bytecode_digest});
    }
    const auto encodedManifest = encodedBundle.first(bundleManifestEncodedBytes);
    auto decoded = decodeBundleManifest(encodedManifest);
    if (!decoded) {
        return luax::Unexpect<luax::BundleManifestError>(decoded.error());
    }
    if (auto valid = validateBundleManifest(*decoded); !valid) {
        return luax::Unexpect<luax::BundleManifestError>(valid.error());
    }
    if (bundleDigest(encodedBundle.subspan(bundleManifestEncodedBytes)) != decoded->bytecodeDigest) {
        return luax::Unexpect<luax::BundleManifestError>(BundleManifestError{BundleManifestErrorCode::bytecode_digest_mismatch,
                                                   BundleManifestField::bytecode_digest});
    }
    if (bundleKeyId(publicKey) != decoded->keyId) {
        return luax::Unexpect<luax::BundleManifestError>(
            BundleManifestError{BundleManifestErrorCode::key_id_mismatch, BundleManifestField::key_id});
    }
    if (!luax::core::BundleCrypto::ed25519Verify(publicKey, encodedManifest.first(bundleManifestSignatureOffset),
                                          decoded->signature)) {
        return luax::Unexpect<luax::BundleManifestError>(
            BundleManifestError{BundleManifestErrorCode::invalid_signature, BundleManifestField::signature});
    }
    return decoded;
}

} // 命名空间 luax
