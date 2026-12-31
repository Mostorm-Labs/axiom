#include "canvas/interaction/touch_stabilizer.hpp"
#include <algorithm>
#include <cmath>

namespace canvas::interaction {
namespace {
constexpr std::size_t kSampleLimit = 16;
constexpr std::uint64_t kChordWindowNs = 250'000'000ULL;
bool measured(const input::PointerSample& s) noexcept {
  return s.contact.available && std::isfinite(s.contact.width) && std::isfinite(s.contact.height) &&
         s.contact.width > 0 && s.contact.height > 0;
}
}
std::vector<StabilizedTouch> TouchStabilizer::submit(const input::PointerSample& sample,
                                                      const TouchPolicy& policy) {
  std::vector<StabilizedTouch> out;
  auto it=pending_.find(sample.key);
  if (sample.phase==input::PointerPhase::kDown && !sample.predicted &&
      sample.capabilities.tool==input::PointerTool::kFinger && measured(sample) &&
      (policy.penFingerMode!=PenFingerMode::kUnified || policy.palmMode!=PalmMode::kOff)) {
    Candidate candidate;candidate.policy=policy;candidate.kind=classifyTouchContact(sample,policy);
    candidate.consecutive=1;candidate.samples.push_back(sample);
    pending_.emplace(sample.key,std::move(candidate));
    return out;
  }
  if (it==pending_.end()) {out.push_back({sample,false,TouchContactKind::kOther,{}});return out;}
  if (sample.predicted) return out;
  if (sample.phase==input::PointerPhase::kCancel) {pending_.erase(it);return out;}
  auto& candidate=it->second;
  candidate.samples.push_back(sample);
  if (sample.phase==input::PointerPhase::kMove) {
    const auto next=measured(sample)?classifyTouchContact(sample,candidate.policy):TouchContactKind::kFinger;
    if (next==candidate.kind) ++candidate.consecutive;
    else {candidate.kind=next;candidate.consecutive=1;}
    candidate.ready=candidate.consecutive>=2;
  }
  const bool terminal=sample.phase==input::PointerPhase::kUp;
  const auto started=candidate.samples.front().timestampNs;
  const bool timedOut=sample.timestampNs>=started && sample.timestampNs-started>=kChordWindowNs;
  const bool force=terminal || timedOut || candidate.samples.size()>=kSampleLimit;
  if (force) candidate.ready=true;
  if (!candidate.ready) return out;
  // Hold a pair of ordinary fingers until both have enough observations so
  // their Downs reach the existing chord arbiter before either Move does.
  if (candidate.kind==TouchContactKind::kFinger && !force) {
    for(const auto& [key,other]:pending_) if(key!=sample.key && other.kind==TouchContactKind::kFinger && !other.ready)
      return out;
  }
  std::vector<input::PointerKey> released;
  for (const auto& [key,value]:pending_) {
    const bool paired=candidate.kind==TouchContactKind::kFinger && value.kind==TouchContactKind::kFinger;
    if(key==sample.key || (paired && (value.ready || force))) released.push_back(key);
  }
  for(const auto& key:released) {
    auto found=pending_.find(key);auto& value=found->second;
    if(value.consecutive<2 && value.kind!=TouchContactKind::kPalm) value.kind=TouchContactKind::kFinger;
    bool first=true;
    for(const auto& observation:value.samples) {
      out.push_back({observation,first,value.kind,value.policy});first=false;
    }
    pending_.erase(found);
  }
  std::stable_sort(out.begin(),out.end(),[](const auto& a,const auto& b){
    return a.sample.timestampNs!=b.sample.timestampNs?a.sample.timestampNs<b.sample.timestampNs:
           a.sample.sequence<b.sample.sequence;
  });
  return out;
}
}  // namespace canvas::interaction
