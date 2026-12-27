#include "../src/design_operation_source_preflight.hpp"
#include "canvas/semantic/codec.hpp"
#include <string>

#if defined(CANVAS_SEMANTIC_PROTOBUF)
using namespace canvas::semantic;
using namespace canvas::semantic::internal;
bool rejectedWithoutOutput(const Operation& operation) {
    const auto encoded = SemanticCodec::encodeProtobufOperation(operation);
    const auto measured = SemanticCodec::measureProtobufOperation(operation);
    return encoded.error == SemanticError::kLimitExceeded && encoded.bytes.empty() &&
           measured.error == SemanticError::kLimitExceeded && measured.bytes == 0;
}
int main() {
    EditDesignStateOpV1 design;
    if (!preflightDesignOperationSource(design)) return 1;
    DesignTextTransitionV1 transition;
    transition.delta.steps.resize(4097);
    design.text_transitions = {transition};
    Operation operation{OperationId{ObjectId::fromUint64(1)}, DocumentId{ObjectId::fromUint64(2)}, 1, 1, design};
    if (!rejectedWithoutOutput(operation) ||
        std::get<EditDesignStateOpV1>(operation.payload).text_transitions[0].delta.steps.size() != 4097) return 2;
    transition.delta.steps.resize(2048);
    design.text_transitions = {transition, transition};
    if (!preflightDesignOperationSource(design)) return 5;
    design.text_transitions[1].delta.steps.emplace_back(InsertTextStep{});
    operation.payload = design;
    if (!rejectedWithoutOutput(operation)) return 6;
    design.text_transitions.clear();
    InsertTextStep insert;
    insert.text.assign(4U*1024U*1024U, 'a');
    transition.delta.steps = {std::move(insert)};
    auto second = transition;
    design.text_transitions.push_back(std::move(transition));
    design.text_transitions.push_back(std::move(second));
    if (!preflightDesignOperationSource(design)) return 7;
    std::get<InsertTextStep>(design.text_transitions[1].delta.steps[0]).text.push_back('a');
    operation.payload = std::move(design);
    if (!rejectedWithoutOutput(operation) ||
        std::get<InsertTextStep>(std::get<EditDesignStateOpV1>(operation.payload).text_transitions[0].delta.steps[0]).text.size()
            != 4U*1024U*1024U ||
        std::get<InsertTextStep>(std::get<EditDesignStateOpV1>(operation.payload).text_transitions[1].delta.steps[0]).text.size()
            != 4U*1024U*1024U+1U) return 3;
    auto& payload = std::get<EditDesignStateOpV1>(operation.payload);
    payload.text_transitions.clear();
    RichTextContent text;
    text.document.paragraphs.resize(1);
    text.document.paragraphs[0].runs.resize(1);
    text.document.paragraphs[0].runs[0].text.assign(16U*1024U*1024U+1U, 'b');
    ObjectRecord image; image.kind = ObjectKind::kRichText; image.content = std::move(text);
    DesignObjectTransitionV1 object; object.after = std::move(image);
    payload.objects.push_back(std::move(object));
    if (!rejectedWithoutOutput(operation) ||
        std::get<RichTextContent>(payload.objects[0].after->content).document.paragraphs[0].runs[0].text.size()
            != 16U*1024U*1024U+1U) return 4;
}
#else
int main() { return 0; }
#endif
