#include "canvas/ink/brush_session.hpp"
#include "canvas/ink/chalk_dab_evaluator.hpp"
#include <limits>
#include <cmath>

namespace canvas::ink {
namespace {
bool validSample(const BrushSample& sample) {
    if (!std::isfinite(sample.x) || !std::isfinite(sample.y) ||
        (sample.pressurePresent && (!std::isfinite(sample.pressure) || sample.pressure < 0.0 || sample.pressure > 1.0))) return false;
    return true;
}

}

std::optional<BrushSample> BrushSession::normalize(const BrushSample& sample) const {
    if (!validSample(sample)) return std::nullopt;
    BrushSample normalized = sample;
    if (state_.package.vector.pressureSource == BrushPressureSource::kSimulated) {
        normalized.pressure = 0.0;
        normalized.pressurePresent = false;
        return normalized;
    }
    if (!normalized.pressurePresent) {
        if (state_.package.vector.missingPressure == BrushMissingPressure::kReject)
            return std::nullopt;
        normalized.pressure = 0.5;
        normalized.pressurePresent = true;
    }
    return normalized;
}

BrushSession::BrushSession(std::uint64_t id, ResolvedBrushState state) : id_(id), state_(std::move(state)) {}
bool BrushSession::begin() {
    if (active_ || id_ == 0) return false;
    if (state_.package.compactConfig && !compact_) {
        CompactBrushConfig c;
        c.geometryEpsilon = std::min(.25, state_.package.compactConfig->size / 32.);
        c.algorithmVersion = state_.package.compactConfig->algorithmVersion;
        const auto& config=*state_.package.compactConfig;
        c.pressureModel=config.pressureModel;c.size=config.size;c.streamline=config.streamline;
        c.smoothing=config.smoothing;c.endTaper=config.endTaper;c.geometryConfig=config;
        c.directionalPressure = state_.package.profileId == "fountain-pen-v1";
        c.roundDirectionalTurns = c.directionalPressure && state_.package.revision >= 2;
        c.simplifyDirectionalKnots = c.directionalPressure && state_.package.revision >= 9;
        c.delayDownstrokeWeight = c.directionalPressure && state_.package.revision == 3;
        if (c.directionalPressure && state_.package.revision >= 4)
            c.fountainCrestOverlap = state_.package.revision == 4 ? 1. : .27;
        c.pressureSource = state_.package.compactConfig->pressureSource == foundation::InkPressureSource::kDevice
            ? BrushPressureSource::kDevice : BrushPressureSource::kSimulated;
        compact_.emplace(c, state_.seed);
    }
    active_ = true;
    return true;
}
BrushSessionError BrushSession::append(std::span<const BrushSample> confirmed,
                                       std::span<const BrushSample> predicted,
                                       BrushPreviewDelta& out) {
    if (!active_) { error_ = BrushSessionError::kInvalid; return error_; }
    if(compact_){
        std::vector<TimedBrushSample> c,p;
        for(const auto& s:confirmed)c.push_back({s.x,s.y,s.pressure,s.pressurePresent,s.sequence,s.timestampNs,s.pressureCapability,s.terminal});
        for(const auto& s:predicted)p.push_back({s.x,s.y,s.pressure,s.pressurePresent,s.sequence,s.timestampNs,s.pressureCapability,s.terminal});
        if(!compact_->append(c,p))return error_=BrushSessionError::kPressure;
        out={};out.revision=++revision_;out.compactSeed=state_.seed;out.compactConfig=state_.package.compactConfig;out.compactChunks=compact_->chunks();
        out.hasPaint=true;const auto& paint=*out.compactConfig;
        out.red=static_cast<float>(paint.color[0]);out.green=static_cast<float>(paint.color[1]);out.blue=static_cast<float>(paint.color[2]);
        out.alpha=static_cast<float>(paint.color[3]);out.opacity=static_cast<float>(paint.opacity);
        metrics_.appendEvaluations++;metrics_.maxAppendInputSamples=std::max<std::uint64_t>(metrics_.maxAppendInputSamples,c.size()+p.size());
        return error_=BrushSessionError::kNone;
    }
    auto sequence = lastSequence_;
    std::vector<BrushSample> normalizedConfirmed;
    normalizedConfirmed.reserve(confirmed.size());
    for (const auto& sample : confirmed) {
        const auto normalized = normalize(sample);
        if (!normalized) { error_ = state_.package.vector.pressureSource == BrushPressureSource::kDevice &&
                                   state_.package.vector.missingPressure == BrushMissingPressure::kReject
                               ? BrushSessionError::kPressure : BrushSessionError::kInvalid; return error_; }
        if (sample.sequence == 0 || sample.sequence <= sequence) { error_ = BrushSessionError::kSequence; return error_; }
        sequence = sample.sequence;
        normalizedConfirmed.push_back(*normalized);
    }
    std::vector<BrushSample> normalizedPredicted;
    normalizedPredicted.reserve(predicted.size());
    for (const auto& sample : predicted) {
        const auto normalized = normalize(sample);
        if (!normalized) { error_ = BrushSessionError::kInvalid; return error_; }
        normalizedPredicted.push_back(*normalized);
    }

    // Preview publishes the complete retained geometry.  The outline is not
    // safely concatenable across tails because smoothing, thinning and caps
    // can change earlier vertices as new samples arrive.  Re-evaluating the
    // normalized confirmed history keeps preview, seal and replay on one
    // geometry authority; predicted samples remain preview-only.
    const auto oldSize = confirmed_.size();
    confirmed_.insert(confirmed_.end(), normalizedConfirmed.begin(), normalizedConfirmed.end());
    std::vector<reference::VectorStrokeInput> input;
    input.reserve(confirmed_.size() + normalizedPredicted.size());
    for (std::size_t i = 0; i < confirmed_.size(); ++i) {
        const auto& sample = confirmed_[i];
        input.push_back({sample.x, sample.y, sample.pressurePresent ? sample.pressure : std::numeric_limits<double>::quiet_NaN()});
    }
    for (const auto& sample : normalizedPredicted) input.push_back({sample.x, sample.y, sample.pressurePresent ? sample.pressure : std::numeric_limits<double>::quiet_NaN()});
    auto result = VectorPathNode(state_).evaluate(input, false);
    metrics_.appendEvaluations += 1;
    metrics_.maxAppendInputSamples = std::max<std::uint64_t>(metrics_.maxAppendInputSamples, input.size());
    metrics_.maxCopiedHistoricalSamples = std::max<std::uint64_t>(metrics_.maxCopiedHistoricalSamples, confirmed_.size());
    if (!result) { confirmed_.resize(oldSize); error_ = BrushSessionError::kInvalid; return error_; }
    if (!confirmed.empty()) lastSequence_ = confirmed.back().sequence;
    out.revision = ++revision_;
    out.hasPaint = true;
    out.red = static_cast<float>(state_.package.paint.red);
    out.green = static_cast<float>(state_.package.paint.green);
    out.blue = static_cast<float>(state_.package.paint.blue);
    out.alpha = static_cast<float>(state_.package.paint.alpha);
    out.opacity = static_cast<float>(state_.package.paint.opacity);
    out.outline = std::move(result.outline);
    if (state_.package.profileId == "chalk-grain-v1" &&
        (state_.package.revision >= 2U && state_.package.revision <= 4U)) {
        out.dabs = ChalkDabEvaluator::evaluate(state_, input);
    } else if (state_.package.profileId == "membrane-v1") {
        out.dabs = MembraneDabEvaluator::evaluate(state_, input);
    } else {
        out.dabs.clear();
    }
    return error_ = BrushSessionError::kNone;
}
BrushSessionError BrushSession::seal(BrushCommitIntent& out) {
    if(compact_){
        if(!active_||compact_->confirmedCount()==0)return error_=BrushSessionError::kEmpty;
        out={};out.session=id_;out.revision=++revision_;out.seed=state_.seed;out.compactConfig=state_.package.compactConfig;out.knots=compact_->knots();
        active_=false;metrics_.sealEvaluations++;return error_=BrushSessionError::kNone;
    }
    if (!active_ || confirmed_.empty()) { error_ = BrushSessionError::kEmpty; return error_; }
    std::vector<reference::VectorStrokeInput> input;
    for (const auto& sample : confirmed_) input.push_back({sample.x, sample.y, sample.pressurePresent ? sample.pressure : std::numeric_limits<double>::quiet_NaN()});
    auto result = VectorPathNode(state_).evaluate(input, true);
    metrics_.sealEvaluations += 1;
    if (!result) { error_ = BrushSessionError::kEmpty; return error_; }
    out.session = id_;
    out.revision = ++revision_;
    out.seed = state_.seed;
    out.confirmed = confirmed_;
    out.outline = std::move(result.outline);
    if (state_.package.profileId == "membrane-v1") {
        out.dabs = MembraneDabEvaluator::evaluate(state_, input);
    } else if (state_.package.profileId == "chalk-grain-v1" &&
               state_.package.revision >= 2U && state_.package.revision <= 4U) {
      out.dabs = ChalkDabEvaluator::evaluate(state_, input);
    } else {
      out.dabs.clear();
    }
    out.dabDigest = ChalkDabEvaluator::digest(out.dabs, state_.seed);
    active_ = false;
    return error_ = BrushSessionError::kNone;
}
void BrushSession::cancel() noexcept { active_ = false; confirmed_.clear(); compact_.reset(); }
}
