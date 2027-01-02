#include "canvas/runtime/canvas_runtime_facade.hpp"
#include "canvas/interaction/sibling_order.hpp"

#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/render/image_crop_geometry.hpp"
#include "sha256_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace canvas::runtime {
namespace {
ImageCommandReceipt rejected(ImageFailureReason reason) {
  ImageCommandReceipt out{};
  out.reason = reason;
  return out;
}

ImageCommandReceipt applied(const semantic::ObjectId id,
                            const interaction::CanvasEditingRuntime& runtime,
                            const semantic::ImageContent& content,
                            bool historyChanged) {
  ImageCommandReceipt out{};
  out.state = ImageCommandState::kApplied;
  out.reason = ImageFailureReason::kNone;
  out.objectId = id;
  out.content = content;
  out.semanticGeneration = runtime.semanticGeneration().value();
  out.historyChanged = historyChanged;
  return out;
}

bool validRect(const semantic::NormalizedRect& rect) noexcept {
  return std::isfinite(rect.x) && std::isfinite(rect.y) &&
      std::isfinite(rect.width) && std::isfinite(rect.height) &&
      rect.x >= 0.0 && rect.y >= 0.0 && rect.width > 0.0 && rect.height > 0.0 &&
      rect.x + rect.width <= 1.0 && rect.y + rect.height <= 1.0;
}

std::optional<semantic::NormalizedRect> canonicalRect(
    const semantic::NormalizedRect& rect) noexcept {
  constexpr double epsilon = 1.0e-12;
  if (std::abs(rect.x) <= epsilon && std::abs(rect.y) <= epsilon &&
      std::abs(rect.width - 1.0) <= epsilon && std::abs(rect.height - 1.0) <= epsilon)
    return std::nullopt;
  return rect;
}

bool validImage(const semantic::ObjectRecord* object) noexcept {
  return object != nullptr && object->kind == semantic::ObjectKind::kImage &&
      std::holds_alternative<semantic::ImageContent>(object->content);
}
}  // namespace

ImageCommandReceipt CanvasRuntimeFacade::prepareImage(const std::vector<std::uint8_t>& bytes,
    const std::string& mimeType, semantic::ResourceId requested, render::PreparedImage& image) {
  if (bytes.empty()) return rejected(ImageFailureReason::kInvalidRequest);
  if (!runtime_.imageResolver_) return rejected(ImageFailureReason::kNotReady);
  const auto digest = semantic::internal::sha256(bytes);
  std::string hash = "sha256:";
  constexpr char hex[] = "0123456789abcdef";
  for (const auto b : digest) { hash += hex[b >> 4U]; hash += hex[b & 15U]; }
  auto id = requested.value;
  if (id.isZero()) {
    std::copy_n(digest.begin(), id.bytes.size(), id.bytes.begin());
    if (id.isZero()) id.bytes.back() = 1;
  }
  const auto* entry = composition_->resources().find(id);
  if (!entry && !requested.value.isZero()) return rejected(ImageFailureReason::kUnknownResource);
  if (entry && (entry->resource_kind != semantic::ResourceKind::kImage ||
                entry->content_hash != hash || entry->byte_length != bytes.size()))
    return rejected(ImageFailureReason::kResourceRejected);

  // Decode every new file fully before admitting it, including explicit-resource
  // requests. Only byte-identical, already decoded resources may skip the codec.
  image = runtime_.imageResolver_->prepare(semantic::ResourceId{id}, bytes, std::move(hash));
  const auto& decoded = *image.decoded;
  if (decoded.state != render::ImageResourceState::kReady)
    return rejected(ImageFailureReason::kDecodeFailed);
  if (decoded.mimeType.empty()) return rejected(ImageFailureReason::kUnsupportedFormat);
  if (!mimeType.empty() && decoded.mimeType != mimeType)
    return rejected(ImageFailureReason::kMimeMismatch);
  ImageCommandReceipt result{};
  result.state = ImageCommandState::kApplied;
  result.reason = ImageFailureReason::kNone;
  result.content.resource_id = decoded.resourceId;
  result.content.intrinsic_width = decoded.width;
  result.content.intrinsic_height = decoded.height;
  return result;
}

bool CanvasRuntimeFacade::publishImage(const render::PreparedImage& image, bool registerResource) {
  const auto& decoded = image.decoded;
  const auto id = decoded->resourceId.value;
  if (composition_->notifications_.size() >= 256U) return false;
  const bool newImage = registerResource && !composition_->resources().find(id);
  bool firstUse = false;
  if (newImage) {
    // A remote object may have arrived before its manifest. In that case
    // the old placeholder must be repainted, even for a matching local Insert.
    if (runtime_.sceneCoordinator_) {
      const auto records = runtime_.sceneCoordinator_->runtimeScene().records();
      firstUse = std::none_of(records.begin(), records.end(), [&](const auto& record) {
        if (record.kind != semantic::ObjectKind::kImage) return false;
        const auto* prior = std::get_if<semantic::ImageContent>(&record.content.get());
        return prior && prior->resource_id.value == id;
      });
    }
    const auto& manifest = composition_->resources().manifest;
    if (manifest.manifest_revision == std::numeric_limits<std::uint64_t>::max()) return false;
    const auto varint = [](std::vector<std::uint8_t>& out, std::uint32_t value) {
      do { const auto b = static_cast<std::uint8_t>(value & 127U); value >>= 7U;
        out.push_back(static_cast<std::uint8_t>(b | (value ? 128U : 0U))); } while (value);
    };
    std::vector<std::uint8_t> metadata{8, 1, 16};
    varint(metadata, static_cast<std::uint32_t>(decoded->width));
    metadata.push_back(24); varint(metadata, static_cast<std::uint32_t>(decoded->height));
    metadata.insert(metadata.end(), {32, 1});
    semantic::UpdateResourceManifestOp update{};
    update.expected_manifest_revision = manifest.manifest_revision;
    update.upserts.push_back({semantic::ResourceId{id}, semantic::ResourceKind::kImage,
        1, image.contentHash, image.bytes->size(), 1, 0, std::move(metadata)});
    update.expectations.push_back({semantic::ResourceId{id}, semantic::ResourceExpectationState::kNeverUsed, 0});
    const semantic::Operation operation{runtime_.allocateOperationId(), runtime_.textDocument(), 1, 1, update};
    if (!runtime_.applyResourceManifestOperation(operation))
      return false;
  }
  const auto token = composition_->currentResourceToken(id);
  if (!token || !composition_->publishResourceData(*token, image.bytes, false, &image, firstUse) ||
      !composition_->ownerPump()) return false;
  const auto receipt = composition_->resourceReceipt(id);
  return receipt && receipt->state == ResourceBindingState::kBytesValidated &&
      receipt->providerGeneration == composition_->provider_->resolve(id).generation &&
      composition_->imageResourceDecodeReady(id);
}

ImageCommandReceipt CanvasRuntimeFacade::importImage(const ImageImportRequest& request) {
  if (!ownerThread()) return rejected(ImageFailureReason::kWrongThread);
  if (composition_ == nullptr || !composition_->canMutate() || runtime_.closed() || !runtime_.surface().available)
    return rejected(ImageFailureReason::kNotReady);
  if (imageCrop_) return rejected(ImageFailureReason::kInvalidCropSession);
  const bool queued = runtime_.pendingLocalEnabled();
  const bool registerResource = request.resourceId.value.isZero();
  if (registerResource || queued) {
    if ((!queued && (readTextEditor().phase != TextPhase::kClosed ||
                     pendingWork_.load() != 0 || !runtime_.textReady())) ||
        !std::isfinite(request.width) || !std::isfinite(request.height) ||
        !std::isfinite(request.transform.a) || !std::isfinite(request.transform.b) ||
        !std::isfinite(request.transform.c) || !std::isfinite(request.transform.d) ||
        !std::isfinite(request.transform.tx) || !std::isfinite(request.transform.ty) ||
        std::abs(request.transform.a * request.transform.d - request.transform.b * request.transform.c) < 1e-12 ||
        (request.sourceRect && !validRect(*request.sourceRect)) ||
        (!request.objectId.isZero() && runtime_.textRecord(request.objectId)))
      return rejected(ImageFailureReason::kInvalidRequest);
  }
  std::optional<resources::ResourceLease> quota;
  if (queued) {
    if (runtime_.pendingHistoryBarrier() || request.bytes.empty() || request.bytes.size() > 16U * 1024U * 1024U)
      return rejected(ImageFailureReason::kNotReady);
    const auto decodedBytes = render::ImageResourceResolver::decodedRgbaBytes(request.bytes);
    if (!decodedBytes) return rejected(ImageFailureReason::kDecodeFailed);
    // Preserve the existing aggregate admission bound before allocating pixels.
    quota = runtime_.skiaRenderer_.reserveCpuPendingMetadata(*decodedBytes * 3 + request.bytes.size() * 4 + 65536);
    if (!quota) return rejected(ImageFailureReason::kResourceRejected);
  }
  render::PreparedImage image;
  const auto registered = prepareImage(request.bytes, request.mimeType, request.resourceId, image);
  if (registered.state != ImageCommandState::kApplied) return registered;
  // The resolver owns the file. Only placement, identity and dimensions travel
  // through the intent queue and the history preflight.
  ImageImportRequest prepared{registered.content.resource_id, {}, request.intrinsicWidth,
      request.intrinsicHeight, request.sourceRect, request.contentMode, request.width, request.height,
      request.transform, request.placement, request.objectId, {}, request.centerInViewport};
  if (registerResource || queued) {
    prepared.intrinsicWidth = registered.content.intrinsic_width;
    prepared.intrinsicHeight = registered.content.intrinsic_height;
    if (queued || prepared.placement.order_key.bytes().empty()) {
      auto order = runtime_.semanticObjects_.lastChildOrderBytes(prepared.placement.parent_id);
      if (queued) {
        const auto pending = runtime_.pendingLocalValue();
        for (const auto& intent : pending.intents) {
          for (const auto id : intent.objects) {
            const auto* prior = runtime_.pendingObject(id);
            if (prior && prior->placement.parent_id == prepared.placement.parent_id &&
                (order.empty() || semantic::OrderKey(order) < prior->placement.order_key))
              order.assign(prior->placement.order_key.bytes().begin(), prior->placement.order_key.bytes().end());
          }
        }
      }
      if (!interaction::nextSiblingOrderKey(order)) return rejected(ImageFailureReason::kObjectRejected);
      prepared.placement.order_key = semantic::OrderKey(std::move(order));
    }
    if (prepared.width <= 0 && prepared.height <= 0) {
      const auto scale = std::min({1.0, 480.0 / prepared.intrinsicWidth, 360.0 / prepared.intrinsicHeight});
      prepared.width = std::max(32.0, prepared.intrinsicWidth * scale);
      prepared.height = prepared.width * prepared.intrinsicHeight / prepared.intrinsicWidth;
    }
    if (prepared.centerInViewport) {
      const auto center=runtime_.viewToContent(runtime_.surface().logicalWidth*.5F,
                                               runtime_.surface().logicalHeight*.5F);
      prepared.transform.tx=center.first-(prepared.transform.a*prepared.width+prepared.transform.c*prepared.height)*.5;
      prepared.transform.ty=center.second-(prepared.transform.b*prepared.width+prepared.transform.d*prepared.height)*.5;
      prepared.centerInViewport=false;
    }
    if (prepared.objectId.isZero()) prepared.objectId = runtime_.allocateTextIdentity();
  }
  if (!queued) return commitImage(prepared, image, registerResource);
  semantic::ObjectRecord object{};
  object.id = prepared.objectId;
  object.kind = semantic::ObjectKind::kImage;
  object.kind_version = 1;
  object.placement = prepared.placement;
  object.transform = prepared.transform;
  object.content = semantic::ImageContent{prepared.resourceId, prepared.intrinsicWidth,
      prepared.intrinsicHeight, prepared.sourceRect, prepared.contentMode, prepared.width, prepared.height};
  auto retained = std::make_shared<resources::ResourceLease>(std::move(*quota));
  if (!runtime_.imageResolver_->retainPending(image, std::move(retained)))
    return rejected(ImageFailureReason::kResourceRejected);
  if (!runtime_.enqueuePendingImage(std::move(prepared), object)) {
    runtime_.imageResolver_->releasePending(registered.content.resource_id);
    return rejected(ImageFailureReason::kObjectRejected);
  }
  ImageCommandReceipt result;
  result.state = ImageCommandState::kPending;
  result.pendingSerial = runtime_.lastPendingLocalSerial();
  result.objectId = object.id;
  result.content = std::get<semantic::ImageContent>(object.content);
  result.reason = ImageFailureReason::kNone;
  return result;
}

ImageCommandReceipt CanvasRuntimeFacade::commitPendingImage(const ImageImportRequest& request) {
  if (!ownerThread() || !composition_ || !composition_->canMutate() || !runtime_.imageResolver_ ||
      runtime_.closed() || !runtime_.surface().available || imageCrop_ ||
      readTextEditor().phase != TextPhase::kClosed || pendingWork_.load() != 0 || !runtime_.textReady())
    return rejected(ImageFailureReason::kNotReady);
  const auto* image = runtime_.imageResolver_->pending(request.resourceId);
  if (!image) return rejected(ImageFailureReason::kResourceRejected);
  // Pin independently of the queue slot across publication callbacks.
  const auto held = *image;
  return commitImage(request, held, true);
}

ImageCommandReceipt CanvasRuntimeFacade::commitImage(const ImageImportRequest& request,
    const render::PreparedImage& image, bool registerResource) {
  if (!std::isfinite(request.intrinsicWidth) || !std::isfinite(request.intrinsicHeight) ||
      request.intrinsicWidth <= 0.0 || request.intrinsicHeight <= 0.0)
    return rejected(ImageFailureReason::kInvalidRequest);
  semantic::ObjectId objectId = request.objectId;
  if (objectId.isZero()) objectId = runtime_.allocateTextIdentity();
  if (objectId.isZero() || runtime_.qualificationObjectRecord(objectId) != nullptr)
    return rejected(ImageFailureReason::kObjectRejected);
  semantic::ImageContent content{};
  content.resource_id = request.resourceId;
  content.intrinsic_width = request.intrinsicWidth;
  content.intrinsic_height = request.intrinsicHeight;
  content.source_rect = request.sourceRect ? canonicalRect(*request.sourceRect) : std::nullopt;
  content.content_mode = request.contentMode;
  content.width = request.width > 0.0 ? request.width : request.intrinsicWidth;
  content.height = request.height > 0.0 ? request.height : request.intrinsicHeight;
  if (!std::isfinite(content.width) || !std::isfinite(content.height) ||
      content.width <= 0.0 || content.height <= 0.0 ||
      (content.source_rect && !validRect(*content.source_rect)))
    return rejected(ImageFailureReason::kInvalidRequest);

  semantic::ObjectRecord object{};
  object.id = objectId;
  object.kind = semantic::ObjectKind::kImage;
  object.kind_version = 1U;
  object.placement = request.placement;
  object.transform = request.transform;
  object.content = content;
  const auto forwardId = runtime_.allocateOperationId();
  const auto inverseId = runtime_.allocateOperationId();
  if (forwardId.isZero() || inverseId.isZero()) return rejected(ImageFailureReason::kObjectRejected);
  const semantic::Operation forward{forwardId, runtime_.textDocument(), 1U, 1U,
      semantic::InsertObjectsOp{{object}}};
  if (runtime_.prepareTextOperation(forward).disposition != semantic::PrepareDisposition::kPrepared)
    return rejected(ImageFailureReason::kObjectRejected);
  if (!publishImage(image, registerResource)) return rejected(ImageFailureReason::kResourceRejected);
  if (!runtime_.historySceneReady() && !runtime_.recoverHistoryScene())
    return rejected(ImageFailureReason::kObjectRejected);
  if (!runtime_.applyLocalHistoryOperation(
          forward,
          {inverseId, runtime_.textDocument(), 1U, 1U,
           semantic::DeleteObjectsOp{{objectId}}}))
  {
    return rejected(ImageFailureReason::kObjectRejected);
  }
  (void)composition_->ownerPump();
  if (registerResource && (!runtime_.cpuPendingBusy() || runtime_.selectedPrimaryObject() == objectId))
    runtime_.selectCreatedObject(objectId);
  return applied(objectId, runtime_, content, true);
}

ProgrammaticTextResult CanvasRuntimeFacade::replaceProgrammaticImage(const ImageReplaceRequest& request, std::uint64_t generation) {
  ProgrammaticTextResult result;
  if (!ownerThread() || !composition_ || !composition_->canMutate()) { result.error=ProgrammaticInkError::kBusy;return result; }
  if (!runtime_.multiSelectionPermissionAllowed_) { result.error=ProgrammaticInkError::kPermission;return result; }
  if (generation!=runtime_.semanticGeneration().value()) { result.error=ProgrammaticInkError::kStale;return result; }
  if (request.objectId.isZero() || request.bytes.empty() || !request.resourceId.value.isZero()) { result.error=ProgrammaticInkError::kInvalid;return result; }
  const auto* object=runtime_.textRecord(request.objectId);
  if (!validImage(object)) { result.error=ProgrammaticInkError::kStale;return result; }
  if (!runtime_.textWritable(request.objectId)) { result.error=ProgrammaticInkError::kPermission;return result; }
  if (imageCrop_ || readTextEditor().phase!=TextPhase::kClosed || pendingWork_.load()!=0 || !runtime_.textReady()) {
    result.error=ProgrammaticInkError::kBusy;return result;
  }
  render::PreparedImage image;
  const auto probe = prepareImage(request.bytes, request.mimeType, {}, image);
  if(probe.state!=ImageCommandState::kApplied)return result;
  const auto& prior=std::get<semantic::ImageContent>(object->content);
  if(probe.content.resource_id==prior.resource_id && probe.content.intrinsic_width==prior.intrinsic_width &&
     probe.content.intrinsic_height==prior.intrinsic_height) {result.error=ProgrammaticInkError::kNone;return result;}
  ImageReplaceRequest prepared{};
  prepared.objectId = request.objectId;
  prepared.content = prior;
  const auto receipt = replacePreparedImage(prepared, image);
  if (receipt.state!=ImageCommandState::kApplied || !receipt.historyChanged) return result;
  const auto outcome=runtime_.operationOutcome();
  if (!outcome.applied) return result;
  result.error=ProgrammaticInkError::kNone;result.changed=true;
  result.operationId=outcome.applied->operation_id.value();result.runtimeEpoch=outcome.applied->commit_stamp.runtime_epoch.value();
  result.ordinal=outcome.applied->commit_stamp.ordinal.value();return result;
}

ImageCommandReceipt CanvasRuntimeFacade::replaceImage(const ImageReplaceRequest& request) {
  if (!ownerThread()) return rejected(ImageFailureReason::kWrongThread);
  if (composition_ == nullptr || !composition_->canMutate()) return rejected(ImageFailureReason::kNotReady);
  if (imageCrop_) return rejected(ImageFailureReason::kInvalidCropSession);
  if (!validImage(runtime_.textRecord(request.objectId)) || !runtime_.textWritable(request.objectId))
    return rejected(ImageFailureReason::kObjectRejected);
  if (readTextEditor().phase != TextPhase::kClosed || pendingWork_.load() != 0 ||
      !runtime_.textReady() || !std::isfinite(request.content.width) || !std::isfinite(request.content.height) ||
      (request.content.source_rect && !validRect(*request.content.source_rect)))
    return rejected(ImageFailureReason::kInvalidRequest);
  render::PreparedImage image;
  const auto prepared = prepareImage(request.bytes, request.mimeType, request.resourceId, image);
  if (prepared.state != ImageCommandState::kApplied) return prepared;
  return replacePreparedImage(request, image);
}

ImageCommandReceipt CanvasRuntimeFacade::replacePreparedImage(
    const ImageReplaceRequest& request, const render::PreparedImage& image) {
  const auto* before = runtime_.textRecord(request.objectId);
  if (!validImage(before)) return rejected(ImageFailureReason::kObjectRejected);
  const auto prior = std::get<semantic::ImageContent>(before->content);
  semantic::ImageContent next = request.content;
  next.resource_id = image.decoded->resourceId;
  const bool registerResource = request.resourceId.value.isZero();
  if (registerResource) {
    next.intrinsic_width = image.decoded->width;
    next.intrinsic_height = image.decoded->height;
  }
  if (next.width <= 0.0) next.width = prior.width;
  if (next.height <= 0.0) next.height = prior.height;
  if (next.intrinsic_width <= 0.0) next.intrinsic_width = prior.intrinsic_width;
  if (next.intrinsic_height <= 0.0) next.intrinsic_height = prior.intrinsic_height;
  if (!std::isfinite(next.width) || !std::isfinite(next.height) || next.width <= 0.0 || next.height <= 0.0 ||
      (next.source_rect && !validRect(*next.source_rect))) return rejected(ImageFailureReason::kInvalidRequest);
  const auto forwardId = runtime_.allocateOperationId(), inverseId = runtime_.allocateOperationId();
  const semantic::Operation forward{forwardId, runtime_.textDocument(), 1U, 1U,
      semantic::SetImageContentOp{request.objectId, next}};
  if (forwardId.isZero() || inverseId.isZero() ||
      runtime_.prepareTextOperation(forward).disposition != semantic::PrepareDisposition::kPrepared)
    return rejected(ImageFailureReason::kObjectRejected);
  if (!publishImage(image, registerResource)) return rejected(ImageFailureReason::kResourceRejected);
  if (!runtime_.historySceneReady() && !runtime_.recoverHistoryScene())
    return rejected(ImageFailureReason::kObjectRejected);
  if (!runtime_.applyLocalHistoryOperation(forward,
          {inverseId, runtime_.textDocument(), 1U, 1U, semantic::SetImageContentOp{request.objectId, prior}}))
    return rejected(ImageFailureReason::kObjectRejected);
  return applied(request.objectId, runtime_, next, true);
}

ImageCommandReceipt CanvasRuntimeFacade::resizeImage(const ImageResizeRequest& request) {
  if (!ownerThread()) return rejected(ImageFailureReason::kWrongThread);
  if (!composition_ || !composition_->canMutate()) return rejected(ImageFailureReason::kNotReady);
  if (imageCrop_) return rejected(ImageFailureReason::kInvalidCropSession);
  const auto* before = runtime_.qualificationObjectRecord(request.objectId);
  if (!validImage(before) || !std::isfinite(request.width) || !std::isfinite(request.height) || request.width <= 0.0)
    return rejected(ImageFailureReason::kInvalidRequest);
  auto next = std::get<semantic::ImageContent>(before->content);
  if (request.policy == ImageResizePolicy::kPreserveAspect) {
    if (next.width <= 0.0 || next.height <= 0.0) return rejected(ImageFailureReason::kInvalidRequest);
    next.height = request.width * next.height / next.width;
  } else if (request.height <= 0.0) {
    return rejected(ImageFailureReason::kInvalidRequest);
  }
  next.width = request.width;
  if (request.policy == ImageResizePolicy::kFreeStretch) next.height = request.height;
  const auto f = runtime_.allocateOperationId(), i = runtime_.allocateOperationId();
  if (!runtime_.historySceneReady() && !runtime_.recoverHistoryScene())
    return rejected(ImageFailureReason::kObjectRejected);
  if (!runtime_.applyLocalHistoryOperation(
          {f, runtime_.textDocument(), 1U, 1U,
           semantic::SetObjectSizeOp{{{request.objectId, next.width, next.height}}}},
          {i, runtime_.textDocument(), 1U, 1U,
           semantic::SetObjectSizeOp{{{request.objectId,
               std::get<semantic::ImageContent>(before->content).width,
               std::get<semantic::ImageContent>(before->content).height}}}}))
    return rejected(ImageFailureReason::kObjectRejected);
  return applied(request.objectId, runtime_, next, true);
}

ImageCommandReceipt CanvasRuntimeFacade::beginImageCrop(const ImageCropBeginRequest& request) {
  if (!ownerThread()) return rejected(ImageFailureReason::kWrongThread);
  if (composition_ == nullptr || !composition_->canMutate()) return rejected(ImageFailureReason::kNotReady);
  const auto* object = runtime_.qualificationObjectRecord(request.objectId);
  if (!validImage(object) || !runtime_.textWritable(request.objectId) || !runtime_.textReady())
    return rejected(ImageFailureReason::kObjectRejected);
  if (imageCrop_) return rejected(ImageFailureReason::kInvalidCropSession);
  const auto content = std::get<semantic::ImageContent>(object->content);
  imageCrop_ = ImageCropSession{nextImageCropToken_++, request.objectId, content, content};
  runtime_.imageCropPresentation_ = *object;
  if(const auto* world=runtime_.sceneCoordinator_->runtimeScene().find(object->id))runtime_.imageCropPresentation_->transform=world->transform;
  runtime_.imageCropPointer_ = [this](const input::PointerSample& sample) { imageCropPointer(sample); };
  runtime_.markCanonicalPresentationDirty();
  ImageCommandReceipt out = applied(request.objectId, runtime_, content, false);
  out.cropToken = imageCrop_->token;
  return out;
}

ImageCommandReceipt CanvasRuntimeFacade::updateImageCrop(const ImageCropUpdateRequest& request) {
  if (!ownerThread()) return rejected(ImageFailureReason::kWrongThread);
  if (!imageCrop_) return rejected(ImageFailureReason::kInvalidCropSession);
  if (request.cropToken != imageCrop_->token) return rejected(ImageFailureReason::kStaleCropSession);
  const auto* current = runtime_.textRecord(imageCrop_->objectId);
  if (!composition_ || !composition_->canMutate() || !validImage(current) ||
      !runtime_.textWritable(imageCrop_->objectId) ||
      std::get<semantic::ImageContent>(current->content) != imageCrop_->original) {
    discardImageCrop(); return rejected(ImageFailureReason::kStaleCropSession);
  }
  if (request.contentScale) {
    const double scale = *request.contentScale;
    if (!std::isfinite(scale) || scale < .25 || scale > 4)
      return rejected(ImageFailureReason::kInvalidRequest);
    const auto previous = imageCrop_->current.source_rect.value_or(semantic::NormalizedRect{0,0,1,1});
    // Scale both axes around the current crop center, including any frame edits
    // made since entry. Stop zooming out when either axis reaches the source edge.
    const double factor = std::min(imageCrop_->contentScale / scale,
                                   1.0 / std::max(previous.width, previous.height));
    const double width = std::min(1.0, previous.width * factor);
    const double height = std::min(1.0, previous.height * factor);
    if (width <= 1.0/4096 || height <= 1.0/4096)
      return rejected(ImageFailureReason::kInvalidRequest);
    semantic::NormalizedRect rect{std::clamp(previous.x+previous.width/2-width/2,0.0,1-width),
        std::clamp(previous.y+previous.height/2-height/2,0.0,1-height),width,height};
    imageCrop_->current.source_rect = canonicalRect(rect);
    imageCrop_->contentScale /= factor;
    if (runtime_.imageCropPresentation_) runtime_.imageCropPresentation_->content = imageCrop_->current;
    runtime_.markCanonicalPresentationDirty();
    auto out=applied(imageCrop_->objectId,runtime_,imageCrop_->current,false);
    out.cropToken=imageCrop_->token; return out;
  }
  if (!validRect(request.sourceRect) || request.sourceRect.width <= 1.0/4096 ||
      request.sourceRect.height <= 1.0/4096 || !std::isfinite(request.width) || !std::isfinite(request.height) ||
      request.width <= 1.0 || request.height <= 1.0) return rejected(ImageFailureReason::kInvalidRequest);
  imageCrop_->current.source_rect = canonicalRect(request.sourceRect);
  imageCrop_->current.width = request.width;
  imageCrop_->current.height = request.height;
  if (runtime_.imageCropPresentation_) runtime_.imageCropPresentation_->content = imageCrop_->current;
  runtime_.markCanonicalPresentationDirty();
  auto out = applied(imageCrop_->objectId, runtime_, imageCrop_->current, false);
  out.cropToken = imageCrop_->token;
  return out;
}

ImageCommandReceipt CanvasRuntimeFacade::commitImageCrop(std::uint64_t token) {
  if (!ownerThread()) return rejected(ImageFailureReason::kWrongThread);
  if (!imageCrop_) return rejected(ImageFailureReason::kInvalidCropSession);
  if (token != imageCrop_->token) return rejected(ImageFailureReason::kStaleCropSession);
  const auto session = *imageCrop_;
  const auto* current = runtime_.textRecord(session.objectId);
  if (!composition_ || !composition_->canMutate() || !validImage(current) ||
      !runtime_.textWritable(session.objectId) ||
      std::get<semantic::ImageContent>(current->content) != session.original) {
    discardImageCrop(); return rejected(ImageFailureReason::kStaleCropSession);
  }
  if (session.current == session.original) {
    discardImageCrop(); return applied(session.objectId, runtime_, session.original, false);
  }
  const auto f = runtime_.allocateOperationId(), i = runtime_.allocateOperationId();
  if (!runtime_.applyLocalHistoryOperation(
          {f, runtime_.textDocument(), 1U, 1U, semantic::SetImageContentOp{session.objectId, session.current}},
          {i, runtime_.textDocument(), 1U, 1U, semantic::SetImageContentOp{session.objectId, session.original}}))
  {
    return rejected(ImageFailureReason::kObjectRejected);
  }
  discardImageCrop();
  return applied(session.objectId, runtime_, session.current, true);
}

ImageCommandReceipt CanvasRuntimeFacade::cancelImageCrop(std::uint64_t token) {
  if (!ownerThread()) return rejected(ImageFailureReason::kWrongThread);
  if (!imageCrop_) return rejected(ImageFailureReason::kInvalidCropSession);
  if (token != imageCrop_->token) return rejected(ImageFailureReason::kStaleCropSession);
  const auto session = *imageCrop_;
  discardImageCrop();
  return applied(session.objectId, runtime_, session.original, false);
}

ImageCropSnapshot CanvasRuntimeFacade::readImageCrop() const {
  ImageCropSnapshot out{};
  if (!imageCrop_) return out;
  out.active = true;
  out.cropToken = imageCrop_->token;
  out.objectId = imageCrop_->objectId;
  out.content = imageCrop_->current;
  out.contentScale = imageCrop_->contentScale;
  return out;
}

void CanvasRuntimeFacade::discardImageCrop() noexcept {
  imageCrop_.reset();
  runtime_.imageCropPresentation_.reset();
  runtime_.imageCropPointer_ = {};
  runtime_.markCanonicalPresentationDirty();
}

void CanvasRuntimeFacade::imageCropPointer(const input::PointerSample& sample) {
  if (!imageCrop_ || !runtime_.imageCropPresentation_ || sample.predicted) return;
  if (sample.phase == input::PointerPhase::kCancel) {
    if (imageCrop_->pointer == sample.key) discardImageCrop();
    return;
  }
  const auto world = runtime_.viewToContent(sample.x, sample.y);
  const auto t = runtime_.imageCropPresentation_->transform;
  const double det = t.a*t.d-t.b*t.c;
  if (std::abs(det) < 1e-12) return;
  const double x = (t.d*(world.first-t.tx)-t.c*(world.second-t.ty))/det;
  const double y = (-t.b*(world.first-t.tx)+t.a*(world.second-t.ty))/det;
  if (sample.phase == input::PointerPhase::kDown) {
    if (imageCrop_->pointer.valid()) return;
    const auto w = imageCrop_->current.width, h = imageCrop_->current.height;
    const auto camera = readRuntimeState().camera;
    const double radius = 12.0 / std::max(.001, static_cast<double>(camera.scale) * std::hypot(t.a,t.b));
    const auto sourceBounds = render::imageCropSourceBounds(imageCrop_->current);
    const bool overSource = x >= sourceBounds.left && x <= sourceBounds.right &&
        y >= sourceBounds.top && y <= sourceBounds.bottom;
    const bool overFrame = x >= -radius && y >= -radius && x <= w+radius && y <= h+radius;
    if (!overSource && !overFrame) return;
    const bool left = overFrame && std::abs(x) <= radius, right = overFrame && std::abs(x-w) <= radius;
    const bool top = overFrame && std::abs(y) <= radius, bottom = overFrame && std::abs(y-h) <= radius;
    using H = render::HandleKind;
    imageCrop_->handle = left && top ? H::kTopLeft : right && top ? H::kTopRight
        : left && bottom ? H::kBottomLeft : right && bottom ? H::kBottomRight
        : left ? H::kLeft : right ? H::kRight : top ? H::kTop : bottom ? H::kBottom : H::kNone;
    imageCrop_->pointer = sample.key; imageCrop_->downX = x; imageCrop_->downY = y;
    imageCrop_->dragStart = imageCrop_->current;
    return;
  }
  if (imageCrop_->pointer != sample.key) return;
  if (sample.phase == input::PointerPhase::kMove || sample.phase == input::PointerPhase::kUp) {
    const auto start = imageCrop_->dragStart;
    auto r = start.source_rect.value_or(semantic::NormalizedRect{0,0,1,1});
    const auto initial = r;
    const double dx = x-imageCrop_->downX, dy = y-imageCrop_->downY;
    using H = render::HandleKind;
    const auto handle = imageCrop_->handle;
    if (handle == H::kNone) {
      const auto sourceBounds = render::imageCropSourceBounds(start);
      r.x = std::clamp(r.x-dx/(sourceBounds.right-sourceBounds.left), 0.0, 1-r.width);
      r.y = std::clamp(r.y-dy/(sourceBounds.bottom-sourceBounds.top), 0.0, 1-r.height);
    } else {
      const double minimum = std::nextafter(1.0/4096, 1.0);
      const bool left = handle==H::kLeft || handle==H::kTopLeft || handle==H::kBottomLeft;
      const bool right = handle==H::kRight || handle==H::kTopRight || handle==H::kBottomRight;
      const bool top = handle==H::kTop || handle==H::kTopLeft || handle==H::kTopRight;
      const bool bottom = handle==H::kBottom || handle==H::kBottomLeft || handle==H::kBottomRight;
      if (left) { const auto end=r.x+r.width; r.x=std::clamp(r.x+dx/start.width*r.width,0.0,end-minimum); r.width=end-r.x; }
      if (right) r.width=std::clamp(r.width+dx/start.width*r.width,minimum,1-r.x);
      if (top) { const auto end=r.y+r.height; r.y=std::clamp(r.y+dy/start.height*r.height,0.0,end-minimum); r.height=end-r.y; }
      if (bottom) r.height=std::clamp(r.height+dy/start.height*r.height,minimum,1-r.y);
    }
    const auto token = imageCrop_->token;
    (void)updateImageCrop({token,r,
        handle==H::kNone ? start.width : std::max(1.01,start.width*r.width/initial.width),
        handle==H::kNone ? start.height : std::max(1.01,start.height*r.height/initial.height),std::nullopt});
  }
  if (imageCrop_ && sample.phase == input::PointerPhase::kUp) imageCrop_->pointer = {};
}

SelectedImageSnapshot CanvasRuntimeFacade::readSelectedImage() const {
  SelectedImageSnapshot out{};
  if (!ownerThread()) return out;
  const auto object = runtime_.selectedObjectRecord();
  if (!validImage(object ? &*object : nullptr)) return out;
  out.available = true; out.objectId = object->id;
  out.content = std::get<semantic::ImageContent>(object->content);
  out.transform = object->transform;
  if(const auto* world=runtime_.sceneCoordinator_->runtimeScene().find(object->id))out.transform=world->transform;
  out.editable = runtime_.editingAllowed() && composition_ && composition_->canMutate() && runtime_.textWritable(object->id);
  return out;
}

}  // namespace canvas::runtime
