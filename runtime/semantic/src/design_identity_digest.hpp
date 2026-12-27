#pragma once

#include "canvas/semantic/design_state.hpp"
#include "canvas/semantic/document_id.hpp"

#include <array>
#include <optional>

namespace canvas::semantic::internal {

[[nodiscard]] bool scopedIdentityExistsInObject(const IdentityKey&, IdentityRole, const ObjectRecord&);

// Computes only a domain-separated canonical preimage digest. The caller must
// still prove the document owner, current generation, graph, source path and
// accepted operation; equality to a supplied digest is not authorization.
// For a scoped source, object must be the source owner and state is null. For
// a document binding/range/endpoint, state is the guarded prestate and object
// is null. Inputs must already be canonical and bounded by the enclosing
// operation's 32 MiB preflight; this helper does not bound its temporary
// protobuf/domain copies before building them.
[[nodiscard]] std::optional<std::array<std::uint8_t, 32>> designIdentityCopyDigest(
    DocumentId document, const IdentityCopySource& source, IdentityRole sourceRole,
    const ObjectRecord* object, const DesignStateV1* state);

} // namespace canvas::semantic::internal
