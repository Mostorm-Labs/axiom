#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace canvas::foundation {
inline constexpr std::string_view kInkMaterialResourceId="ink-compact-material-v1";
inline constexpr std::string_view kInkMaterialResourceSha256="de4f95eed22caea216ba99e425ef40f615b32c113801ff545d9d27e4be41ea29";
inline constexpr std::string_view kInkMaterialV2ResourceId="ink-compact-material-v2";
inline constexpr std::string_view kInkMaterialV2ResourceSha256="b0e6138c822bd95da1fdf6b6f87d4b3d3e55f83d7dbbbb2475a993b6e28db104";
inline constexpr std::string_view kInkCrayonV3ResourceId="ink-crayon-material-v3";
inline constexpr std::string_view kInkCrayonV3ResourceSha256="dd0b39a4689fa850609a71f3f8453ca318acd1850cc062ecda9bd0397a5db2e9";
inline constexpr std::string_view kInkDirectionalCrayonResourceId="ink-crayon-directional-v1";
inline constexpr std::string_view kInkDirectionalCrayonResourceSha256="fca4ea029824183ed9c68a38ffd5398778902691e282efc7dc6deb518f39c329";
inline constexpr std::string_view kInkDryEdgeCrayonResourceId="ink-crayon-dry-edge-v1";
inline constexpr std::string_view kInkDryEdgeCrayonResourceSha256="fbf7461e90956f56db3874b22722d60d4724dca430d1f191486a420a4fcaf6aa";
inline constexpr std::string_view kInkDryWetV3ResourceId="ink-chalk-watercolor-v3";
inline constexpr std::string_view kInkDryWetV3ResourceSha256="ad598308c466463170e0841ef6ecb0a144097763057d31cfd0fde1076a40d3e1";
inline constexpr std::string_view kInkChalkGrainEdgeResourceId="ink-chalk-grain-edge-v1";
inline constexpr std::string_view kInkChalkGrainEdgeResourceSha256="4cb821de0eeac6a936bf6367f3d2b9b00c777683020473ebed4dbe8f23d3709c";
inline constexpr std::string_view kInkPencilGraphiteResourceId="ink-pencil-graphite-v1";
inline constexpr std::string_view kInkPencilGraphiteResourceSha256="d2244a85602159dd7ba25bfb1a8c756798280682bdbb7bf0025b107fa8154486";
inline constexpr std::string_view kInkMottledCrayonResourceId="ink-crayon-mottled-v1";
inline constexpr std::string_view kInkMottledCrayonResourceSha256="2bbe666e27d38a6402f69f8c2624330cfac336fb193d64778f6525bf677d7394";
inline constexpr std::string_view kInkWatercolorWashResourceId="ink-watercolor-wash-v1";
inline constexpr std::string_view kInkWatercolorWashResourceSha256="4f2d69aee7483f1af4fe58b1ed8ca36eea3c613ac23e26ad4e0259a4d73a88df";
enum class InkFamily : std::uint32_t { kRound=1, kMarker=2, kChalk=3, kCrayon=4, kWatercolor=5, kLaser=6 };
enum class InkPressureSource : std::uint32_t { kSimulated=1, kDevice=2 };
enum class InkEasing : std::uint32_t { kLinear=1, kEaseIn=2, kEaseOut=3, kSmoothstep=4 };
enum class InkPressureModel : std::uint32_t { kTimedSpeed=1, kDistance=2 };
enum class InkRoundMode : std::uint32_t { kRegular=1, kHanddrawn=2 };
struct InkBrushConfig final {
    std::uint32_t version=1, algorithmVersion=1, signalVersion=1, materialVersion=1;
    InkFamily family=InkFamily::kRound;
    InkRoundMode roundMode=InkRoundMode::kHanddrawn;
    InkPressureSource pressureSource=InkPressureSource::kSimulated;
    double size=16, opacity=1;
    double thinning=.5, streamline=.5, smoothing=.5;
    InkEasing easing=InkEasing::kLinear;
    InkPressureModel pressureModel=InkPressureModel::kTimedSpeed;
    double startTaper=0, endTaper=0;
    bool startCap=true, endCap=true;
    std::array<double,4> color{.05,.1,.2,1};
    double markerAngle=.7853981633974483, markerFlatness=.25;
    double density=.65, textureScale=8, deposition=.8, wetEdge=.4;
    std::uint32_t laserFadeMs=1000;
    double laserTailLength=300;
    std::string materialResourceId{ kInkMaterialResourceId };
    std::string materialResourceSha256{ kInkMaterialResourceSha256 };
    std::uint32_t materialSamplingVersion=1;
    double minWidthRatio=0, maxWidthRatio=1;
    bool operator==(const InkBrushConfig&) const=default;
};
inline double compactStrokeSupportRadius(const InkBrushConfig& config) noexcept {
    // Keep the legacy margin for joins and culling, and cover wider v3 nibs.
    if (config.version == 3 && config.maxWidthRatio > 2)
        return config.size * .5 * config.maxWidthRatio;
    return config.size;
}
inline bool usesContinuousFountainJoin(const InkBrushConfig& c) noexcept {
    return c.family==InkFamily::kRound&&c.algorithmVersion==4&&(c.signalVersion==4||c.signalVersion==5);
}
inline bool validInkBrushConfig(const InkBrushConfig& c, bool persistent=false) noexcept {
    const auto unit=[](double x){return std::isfinite(x)&&x>=0&&x<=1;};
    const auto family=static_cast<unsigned>(c.family);
    const bool material = c.materialResourceId==kInkMaterialResourceId &&
        c.materialResourceSha256==kInkMaterialResourceSha256 && c.materialSamplingVersion==1 && c.materialVersion==1;
    const bool materialV2 = c.materialResourceId==kInkMaterialV2ResourceId &&
        c.materialResourceSha256==kInkMaterialV2ResourceSha256 && c.materialSamplingVersion==1 && c.materialVersion==2;
    const bool crayon=c.family==InkFamily::kCrayon&&c.algorithmVersion==5&&c.signalVersion==3&&c.smoothing==.5&&
        c.materialSamplingVersion==1&&
        ((c.materialVersion==3&&c.materialResourceId==kInkCrayonV3ResourceId&&c.materialResourceSha256==kInkCrayonV3ResourceSha256)||
         (c.materialVersion==5&&c.materialResourceId==kInkDirectionalCrayonResourceId&&c.materialResourceSha256==kInkDirectionalCrayonResourceSha256)||
         (c.materialVersion==6&&c.materialResourceId==kInkDryEdgeCrayonResourceId&&c.materialResourceSha256==kInkDryEdgeCrayonResourceSha256)||
         (c.materialVersion==9&&c.materialResourceId==kInkMottledCrayonResourceId&&c.materialResourceSha256==kInkMottledCrayonResourceSha256));
    const bool drywet=c.algorithmVersion==6&&c.signalVersion==3&&c.smoothing==.5&&c.materialSamplingVersion==1&&
        (((c.family==InkFamily::kChalk||c.family==InkFamily::kWatercolor)&&c.materialVersion==4&&
          c.materialResourceId==kInkDryWetV3ResourceId&&c.materialResourceSha256==kInkDryWetV3ResourceSha256)||
         (c.family==InkFamily::kChalk&&c.materialVersion==7&&
          c.materialResourceId==kInkChalkGrainEdgeResourceId&&c.materialResourceSha256==kInkChalkGrainEdgeResourceSha256)||
         (c.family==InkFamily::kWatercolor&&c.materialVersion==10&&
          c.materialResourceId==kInkWatercolorWashResourceId&&c.materialResourceSha256==kInkWatercolorWashResourceSha256));
    const bool legacy=c.version==1 && (c.algorithmVersion==1||c.algorithmVersion==2) && c.signalVersion==1 &&
        c.thinning==.5 && c.streamline==.5 && c.smoothing==.5 && c.easing==InkEasing::kLinear &&
        c.pressureModel==InkPressureModel::kTimedSpeed && c.startTaper==0 && c.endTaper==0 && c.startCap && c.endCap;
    const bool graphite=c.version==3&&c.family==InkFamily::kRound&&c.roundMode==InkRoundMode::kHanddrawn&&
        c.algorithmVersion==6&&c.signalVersion==3&&c.materialVersion==8&&c.materialSamplingVersion==1&&
        c.materialResourceId==kInkPencilGraphiteResourceId&&c.materialResourceSha256==kInkPencilGraphiteResourceSha256;
    const bool tuned=(c.version==2||c.version==3) && ((c.algorithmVersion==3 && c.signalVersion==2)||(c.algorithmVersion==4 && c.signalVersion==3)||
        usesContinuousFountainJoin(c)||crayon||drywet||graphite) &&
        (c.family==InkFamily::kRound||c.family==InkFamily::kMarker||crayon||drywet) &&
        std::isfinite(c.thinning)&&c.thinning>=-1&&c.thinning<=1 && unit(c.streamline)&&unit(c.smoothing) &&
        static_cast<unsigned>(c.easing)>=1&&static_cast<unsigned>(c.easing)<=4 &&
        (c.pressureModel==InkPressureModel::kTimedSpeed||c.pressureModel==InkPressureModel::kDistance) &&
        std::isfinite(c.startTaper)&&c.startTaper>=0&&c.startTaper<=4096 &&
        std::isfinite(c.endTaper)&&c.endTaper>=0&&c.endTaper<=4096;
    const bool widthRatios=c.version==3
        ? unit(c.minWidthRatio)&&std::isfinite(c.maxWidthRatio)&&c.maxWidthRatio<=3&&c.minWidthRatio<=c.maxWidthRatio
        : c.minWidthRatio==0&&c.maxWidthRatio==1;
    return (legacy||tuned) && widthRatios && (material||materialV2||crayon||drywet||graphite) &&
        family>=1 && family<=(persistent?5U:6U) &&
        (c.roundMode==InkRoundMode::kRegular||c.roundMode==InkRoundMode::kHanddrawn) &&
        (c.pressureSource==InkPressureSource::kSimulated||c.pressureSource==InkPressureSource::kDevice) &&
        std::isfinite(c.size)&&c.size>0&&c.size<=4096 && unit(c.opacity) &&
        unit(c.color[0])&&unit(c.color[1])&&unit(c.color[2])&&unit(c.color[3]) &&
        std::isfinite(c.markerAngle)&&std::abs(c.markerAngle)<=6.283185307179586 &&
        std::isfinite(c.markerFlatness)&&c.markerFlatness>=.05&&c.markerFlatness<=1 &&
        unit(c.density)&&std::isfinite(c.textureScale)&&c.textureScale>=.25&&c.textureScale<=1024 &&
        unit(c.deposition)&&unit(c.wetEdge)&&c.laserFadeMs>=50&&c.laserFadeMs<=10000 &&
        std::isfinite(c.laserTailLength)&&c.laserTailLength>0&&c.laserTailLength<=10000;
}
struct InkKnot final {
    double x=0,y=0;
    std::uint16_t pressure=32768;
    bool operator==(const InkKnot&) const=default;
};
} // namespace canvas::foundation
