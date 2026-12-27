#include "managed_fonts.hpp"

#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "canvas/semantic/internal/managed_fonts.hpp"

#include <algorithm>

namespace canvas::sdk {
namespace {

using Access = runtime::RuntimePlatformAccess;
using Binding = runtime::ManagedFontBinding;

struct EmbeddedFont {
    std::string_view sha256;
    std::span<const std::uint8_t> bytes;
};

#include "embedded_fonts.inc"

std::span<const std::uint8_t> embeddedBytes(std::string_view hash) {
    const auto font = std::find_if(std::begin(embeddedFonts), std::end(embeddedFonts),
        [&](const auto& face) { return face.sha256 == hash; });
    return font == std::end(embeddedFonts) ? std::span<const std::uint8_t>{} : font->bytes;
}

std::string hexId(foundation::ObjectId id) {
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(32);
    for (const auto value : id.bytes) {
        result.push_back(hex[value >> 4U]);
        result.push_back(hex[value & 15U]);
    }
    return result;
}

foundation::ObjectId readId(const Json& json) {
    const auto& value = json.get_ref<const std::string&>();
    constexpr std::string_view hex = "0123456789abcdef";
    if (value.size() != 32) return {};
    foundation::ObjectId result{};
    for (std::size_t i = 0; i < result.bytes.size(); ++i) {
        const auto high = hex.find(value[2 * i]);
        const auto low = hex.find(value[2 * i + 1]);
        if (high == hex.npos || low == hex.npos) return {};
        result.bytes[i] = static_cast<std::uint8_t>((high << 4U) | low);
    }
    return result;
}

Json error(std::string_view code) { return {{"ok", false}, {"code", code}}; }

Json fontValue(const runtime::ManagedFontInfo& font) {
    return {{"key", font.key}, {"label", font.label}, {"fontId", hexId(font.id)}};
}

std::string_view reason(Binding result) {
    if (result == Binding::kUnsupported) return "unsupported";
    if (result == Binding::kBadBytes) return "download-failed";
    return "binding-failed";
}

} // namespace

std::span<const std::uint8_t> startupFontBytes(std::string_view hash) {
    return embeddedBytes(hash);
}

bool bindStartupFonts(runtime::RuntimeComposition& owner, bool alreadyConfigured) {
    if (!alreadyConfigured) Access::configureManagedFonts(owner);
    for (const auto& font : semantic::internal::managedFonts()) {
        if (!font.asset.empty() || font.entry.layout_version != 1) continue;
        const auto bytes = embeddedBytes(font.entry.content_hash);
        if (bytes.empty()) return false;
        const auto result = Access::bindManagedFont(owner, font.entry.resource_id.value,
                                                    {bytes.begin(), bytes.end()});
        // An explicit document resource or retirement with this identity wins.
        if (result != Binding::kBound && result != Binding::kReady && result != Binding::kUnsupported)
            return false;
    }
    return true;
}

Json FontTransport::call(runtime::RuntimeComposition& owner, const Json& request,
                         std::vector<std::uint8_t> bytes) {
    const auto& action = request.at("action").get_ref<const std::string&>();
    if (action == "list") {
        if (request.size() != 2 || !bytes.empty()) return error("INVALID_ARGUMENT");
        auto values = Json::array();
        for (const auto& font : Access::listManagedFonts(owner))
            values.push_back({{"key", font.key}, {"label", font.label}, {"loaded", font.loaded}});
        return {{"ok", true}, {"value", std::move(values)}};
    }
    if (action == "plan") {
        const bool keyed = request.contains("key");
        if (request.size() != (keyed ? 3U : 2U) || !bytes.empty()) return error("INVALID_ARGUMENT");
        const auto plan = Access::planManagedFonts(owner,
            keyed ? std::optional<std::string_view>{request.at("key").get_ref<const std::string&>()}
                  : std::nullopt);
        if (keyed && !plan.requested) return error("UNKNOWN_FONT");
        auto pending = Json::array(), failed = Json::array();
        for (const auto& asset : plan.pending) {
            auto value = fontValue(asset.font);
            value["path"] = asset.path.empty() ? Json(nullptr) : Json(asset.path);
            value["sha256"] = asset.sha256;
            value["byteLength"] = asset.byteLength;
            value["fallback"] = asset.fallback ? Json(hexId(*asset.fallback)) : Json(nullptr);
            pending.push_back(std::move(value));
        }
        for (const auto& [id, result] : plan.failed)
            failed.push_back({{"fontId", hexId(id)}, {"reason", reason(result)}});
        return {{"ok", true}, {"value", {{"requested", plan.requested ? fontValue(*plan.requested) : Json(nullptr)},
                                        {"pending", std::move(pending)}, {"failed", std::move(failed)}}}};
    }
    if (action != "bind" && action != "append") return error("UNSUPPORTED");
    const auto id = readId(request.at("fontId"));
    if (id.isZero()) return error("INVALID_ARGUMENT");

    const auto snapshot = owner.resourceSnapshot();
    const auto* entry = snapshot ? snapshot->find(id) : nullptr;
    if (!entry || !semantic::internal::managedFontFor(*entry)) return error("FONT_UNSUPPORTED");

    if (action == "append") {
        if (request.size() != 4 || !request.at("offset").is_number_unsigned() ||
            bytes.empty() || bytes.size() > 512U * 1024U) return error("INVALID_ARGUMENT");
        const auto offset = request.at("offset").get<std::uint64_t>();
        if (offset > entry->byte_length || bytes.size() > entry->byte_length - offset)
            return error("FONT_BYTES_REJECTED");
        if (offset == 0) {
            uploading_ = id;
            upload_.clear();
            upload_.reserve(static_cast<std::size_t>(entry->byte_length));
        }
        if (uploading_ != id || offset != upload_.size()) return error("FONT_BINDING_FAILED");
        upload_.insert(upload_.end(), bytes.begin(), bytes.end());
        return {{"ok", true}};
    }
    const bool staged = request.contains("staged");
    if (request.size() != (staged ? 4U : 3U)) return error("INVALID_ARGUMENT");
    if (staged) {
        if (request.at("staged") != true || !bytes.empty() || uploading_ != id)
            return error("INVALID_ARGUMENT");
        bytes = std::move(upload_);
        uploading_ = {};
    } else if (bytes.empty()) {
        const auto embedded = embeddedBytes(entry->content_hash);
        if (embedded.empty()) return error("FONT_BYTES_REJECTED");
        bytes.assign(embedded.begin(), embedded.end());
    }
    if (bytes.size() != entry->byte_length) return error("FONT_BYTES_REJECTED");
    switch (Access::bindManagedFont(owner, id, std::move(bytes))) {
        case Binding::kReady: return {{"ok", true}, {"value", false}};
        case Binding::kBound: return {{"ok", true}, {"value", true}};
        case Binding::kUnsupported: return error("FONT_UNSUPPORTED");
        case Binding::kBadBytes: return error("FONT_BYTES_REJECTED");
        case Binding::kRejected: return error("FONT_BINDING_FAILED");
    }
    return error("FONT_BINDING_FAILED");
}

} // namespace canvas::sdk
