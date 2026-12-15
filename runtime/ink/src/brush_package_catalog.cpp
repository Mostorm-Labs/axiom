#include "canvas/ink/brush_package_catalog.hpp"

#include <numbers>

namespace canvas::ink {
namespace {
constexpr std::string_view kManifest = R"json({
  "schemaVersion": 1,
  "packageId": "00000000000000000000000000000042",
  "revision": 1,
  "pipeline": "pipeline.json",
  "resources": [],
  "metadata": {"name": "Vector Ink"}
})json";
constexpr std::string_view kPipeline = R"json({
  "pipelineVersion": 1,
  "defaultsVersion": 1,
  "profile": "vector-solid-v1",
  "stages": {
    "input": {"mode": "on"}, "vector": {"mode": "on"},
    "taper": {"mode": "off"}, "shape": {"mode": "off"},
    "grain": {"mode": "off"}, "rendering": {"mode": "on"},
    "wetMix": {"mode": "off"}
  },
  "vector": {
    "size": 16, "thinning": 0.5, "smoothing": 0.5,
    "streamline": 0.5, "pressureSource": "simulated",
    "missingPressure": "reject", "easing": "linear",
    "startCap": true, "endCap": true, "startTaper": 0, "endTaper": 0
  },
  "paint": {"rgba": [0.05, 0.1, 0.2, 1], "opacity": 1,
            "blend": "source-over", "colorSpace": "srgb"}
})json";
constexpr std::string_view kMarkerManifest = R"json({
  "schemaVersion": 1, "packageId": "00000000000000000000000000000043", "revision": 1,
  "pipeline": "pipeline.json", "resources": [], "metadata": {"name": "Marker Flat"}
})json";
constexpr std::string_view kMarkerPipeline = R"json({
  "pipelineVersion": 1, "defaultsVersion": 1, "profile": "marker-flat-v1",
  "stages": {"input":{"mode":"on"},"vector":{"mode":"on"},"taper":{"mode":"off"},"shape":{"mode":"on"},"grain":{"mode":"off"},"rendering":{"mode":"on"},"wetMix":{"mode":"off"}},
  "vector": {"size": 16, "thinning": 0.5, "smoothing": 0.5, "streamline": 0.5, "pressureSource":"simulated", "missingPressure":"reject", "easing":"linear", "startCap":true, "endCap":true, "startTaper":0, "endTaper":0},
  "marker": {"headAngle": 0.78539816339, "headWidth": 1.0},
  "paint": {"rgba":[0.1,0.2,0.8,0.7],"opacity":0.7,"blend":"source-over","colorSpace":"srgb"}
})json";
constexpr std::string_view kChalkManifest = R"json({
  "schemaVersion": 1, "packageId": "00000000000000000000000000000044", "revision": 1,
  "pipeline": "pipeline.json", "resources": [{"id":"chalk-grain-default","sha256":"d5309d8989c2ad9bcfb0dd61a1ebc1306b706cabd00437ddcd9636599920f8c7","version":1}], "metadata": {"name": "Chalk Grain"}
})json";
constexpr std::string_view kChalkPipeline = R"json({
  "pipelineVersion": 1, "defaultsVersion": 1, "profile": "chalk-grain-v1",
  "stages": {"input":{"mode":"on"},"vector":{"mode":"on"},"taper":{"mode":"off"},"shape":{"mode":"off"},"grain":{"mode":"on"},"rendering":{"mode":"on"},"wetMix":{"mode":"off"}},
  "vector": {"size": 16, "thinning": 0.5, "smoothing": 0.5, "streamline": 0.5, "pressureSource":"simulated", "missingPressure":"reject", "easing":"linear", "startCap":true, "endCap":true, "startTaper":0, "endTaper":0},
  "grain": {"resourceId":"chalk-grain-default","sha256":"d5309d8989c2ad9bcfb0dd61a1ebc1306b706cabd00437ddcd9636599920f8c7","version":1,"density":0.65,"spacing":2.0,"opacity":0.55},
  "paint": {"rgba":[0.12,0.1,0.08,0.8],"opacity":0.8,"blend":"source-over","colorSpace":"srgb"}
})json";
constexpr std::string_view kChalkV2Manifest = R"json({
  "schemaVersion": 1, "packageId": "00000000000000000000000000000045", "revision": 2,
  "pipeline": "pipeline.json", "resources": [{"id":"chalk-grain-default","sha256":"d5309d8989c2ad9bcfb0dd61a1ebc1306b706cabd00437ddcd9636599920f8c7","version":1}], "metadata": {"name": "Chalk Grain Dab"}
})json";
constexpr std::string_view kChalkV3Manifest = R"json({
  "schemaVersion": 1, "packageId": "00000000000000000000000000000046", "revision": 3,
  "pipeline": "pipeline.json", "resources": [
    {"id":"chalk-shape-screenshot-extract-v1","sha256":"4171df4f399e11b7bc44fa9c688c19f7517622b95c845d63eadda91bbd8feaae","version":1,"kind":"shape"},
    {"id":"chalk-grain-screenshot-extract-v1","sha256":"d6c0834bd8e9992c3ca448ca5747b76db4ec7f79cd3d82167273c7d71e1bd520","version":1,"kind":"grain"}
  ], "metadata": {"name": "Chalk Grain Screenshot Extract (provisional)"}
})json";
constexpr std::string_view kChalkV3Pipeline = R"json({
  "pipelineVersion": 1, "defaultsVersion": 1, "profile": "chalk-grain-v1",
  "stages": {"input":{"mode":"on"},"vector":{"mode":"on"},"taper":{"mode":"on"},"shape":{"mode":"on"},"grain":{"mode":"on"},"rendering":{"mode":"on"},"wetMix":{"mode":"off"}},
  "vector": {"size": 16, "thinning": 0.5, "smoothing": 0.4314516, "streamline": 0.4314516, "pressureSource":"simulated", "missingPressure":"reject", "easing":"linear", "startCap":true, "endCap":true, "startTaper":0.3717391, "endTaper":0.2913043},
  "shape": {"resourceId":"chalk-shape-screenshot-extract-v1","sha256":"4171df4f399e11b7bc44fa9c688c19f7517622b95c845d63eadda91bbd8feaae","version":1},
  "grain": {"resourceId":"chalk-grain-screenshot-extract-v1","sha256":"d6c0834bd8e9992c3ca448ca5747b76db4ec7f79cd3d82167273c7d71e1bd520","version":1,"density":0.90,"spacing":2.0,"opacity":0.80},
  "paint": {"rgba":[0.12,0.1,0.08,0.8],"opacity":0.8,"blend":"source-over","colorSpace":"srgb"}
})json";
constexpr std::string_view kChalkV4Manifest = R"json({
  "schemaVersion": 1, "packageId": "00000000000000000000000000000047", "revision": 4,
  "pipeline": "pipeline.json", "resources": [
    {"id":"chalk-shape-screenshot-extract-v2","sha256":"d88a0c58d904a5041bed7f1d79273f4dadcbd92b31e0bb76a0c5dc376ecf594a","version":2,"kind":"shape"},
    {"id":"chalk-grain-screenshot-extract-v2","sha256":"b0770b02eaaf52869ea4dbe16b034c32d59149fbece1a9abf21fec55712a8fe6","version":2,"kind":"grain"}
  ], "metadata": {"name": "Chalk Grain Continuous Coverage"}
})json";
constexpr std::string_view kChalkV4Pipeline = R"json({
  "pipelineVersion": 1, "defaultsVersion": 1, "profile": "chalk-grain-v1",
  "stages": {"input":{"mode":"on"},"vector":{"mode":"on"},"taper":{"mode":"on"},"shape":{"mode":"on"},"grain":{"mode":"on"},"rendering":{"mode":"on"},"wetMix":{"mode":"off"}},
  "vector": {"size": 16, "thinning": 0.5, "smoothing": 0.4314516, "streamline": 0.4314516, "pressureSource":"simulated", "missingPressure":"reject", "easing":"linear", "startCap":true, "endCap":true, "startTaper":0.3717391, "endTaper":0.2913043},
  "shape": {"resourceId":"chalk-shape-screenshot-extract-v2","sha256":"d88a0c58d904a5041bed7f1d79273f4dadcbd92b31e0bb76a0c5dc376ecf594a","version":2},
  "grain": {"resourceId":"chalk-grain-screenshot-extract-v2","sha256":"b0770b02eaaf52869ea4dbe16b034c32d59149fbece1a9abf21fec55712a8fe6","version":2,"density":0.90,"spacing":2.0,"opacity":0.80},
  "paint": {"rgba":[0.12,0.1,0.08,0.8],"opacity":0.8,"blend":"source-over","colorSpace":"srgb"}
})json";
constexpr std::string_view kMembraneManifest = R"json({
  "schemaVersion": 1, "packageId": "00000000000000000000000000000048", "revision": 1,
  "pipeline": "pipeline.json", "resources": [
    {"id":"membrane-shape","sha256":"5660f0e297ff65ccab4e8e9ffcf918523bb44157ff8770c1dffd0379e1e7b34e","version":1,"kind":"shape"},
    {"id":"membrane-grain","sha256":"1e25a30049035541827d7e7b9ea24a785f707a3b9f877a363abcb4efd8ed5007","version":1,"kind":"grain"}
  ], "metadata": {"name": "Membrane"}
})json";
constexpr std::string_view kMembranePipeline = R"json({
  "pipelineVersion": 1, "defaultsVersion": 1, "profile": "membrane-v1",
  "stages": {"input":{"mode":"on"},"vector":{"mode":"on"},"taper":{"mode":"off"},"shape":{"mode":"on"},"grain":{"mode":"on"},"rendering":{"mode":"on"},"wetMix":{"mode":"off"}},
  "vector": {"size":16,"thinning":0,"smoothing":0,"streamline":0,"pressureSource":"device","missingPressure":"half","easing":"linear","startCap":true,"endCap":true,"startTaper":0,"endTaper":0},
  "shape": {"resourceId":"membrane-shape","sha256":"5660f0e297ff65ccab4e8e9ffcf918523bb44157ff8770c1dffd0379e1e7b34e","version":1},
  "grain": {"resourceId":"membrane-grain","sha256":"1e25a30049035541827d7e7b9ea24a785f707a3b9f877a363abcb4efd8ed5007","version":1,"density":1,"spacing":0.017490354098603473,"opacity":1},
  "paint": {"rgba":[0.05,0.1,0.2,1],"opacity":0.5,"blend":"source-over","colorSpace":"srgb"}
})json";
}  // namespace

BrushPackageResult BrushPackageCatalog::loadDefault(std::string_view profile,
                                                     std::uint32_t revision) const {
  if (profile == "pencil-compact-v1" && revision >= 1 && revision <= 4) {
    auto result = loadDefault("round-handdrawn", 5);
    if (!result) return result;
    auto& package = result.package;
    package.profileId = profile;
    package.packageId = "0000000000000000000000000000005a";
    package.revision = revision;
    auto& config = *package.compactConfig;
    config.version = 3;
    config.thinning = 1;
    config.minWidthRatio = .1;
    if (revision >= 2) {
      config.algorithmVersion = 6;
      config.materialVersion = 8;
      config.materialResourceId = foundation::kInkPencilGraphiteResourceId;
      config.materialResourceSha256 = foundation::kInkPencilGraphiteResourceSha256;
    }
    if (revision >= 3) config.pressureModel = foundation::InkPressureModel::kTimedSpeed;
    if (revision == 4) config.size = package.vector.size = 12;
    result.canonicalDigest = brushPackageCanonicalDigest(package);
    return result;
  }
  if (profile == "fountain-pen-v1" && revision >= 1 && revision <= 10) {
    auto result = loadDefault("round-handdrawn", 5);
    if (!result) return result;
    auto& package = result.package;
    package.profileId = profile;
    package.packageId = "00000000000000000000000000000059";
    package.revision = revision;
    auto& config = *package.compactConfig;
    config.size = package.vector.size = 10;
    config.thinning = .86;
    config.smoothing = .28;
    if (revision >= 6) config.signalVersion = revision >= 8 ? 5 : 4;
    if (revision >= 7) {
      config.size = package.vector.size = revision == 10 ? 4 : 8;
      config.color = {0, 0, 0, 1};
      package.paint = {0, 0, 0, 1, config.opacity};
    }
    result.canonicalDigest = brushPackageCanonicalDigest(package);
    return result;
  }
  if (profile == "highlighter-compact-v1" && revision == 1) {
    auto result = loadDefault("marker-compact-v1", 4);
    if (!result) return result;
    auto& package = result.package;
    package.profileId = profile;
    package.packageId = "00000000000000000000000000000058";
    package.revision = revision;
    auto& config = *package.compactConfig;
    config.size = 24;
    config.opacity = .45;
    config.color = {1., 235. / 255, 59. / 255, 1.};
    config.thinning = 0;
    config.streamline = 0;
    config.smoothing = .5;
    config.startTaper = config.endTaper = 0;
    config.markerAngle = std::numbers::pi / 4;
    config.markerFlatness = .60;
    config.startCap = config.endCap = false;
    package.vector.size = config.size;
    package.paint = {config.color[0], config.color[1], config.color[2], config.color[3], config.opacity};
    result.canonicalDigest = brushPackageCanonicalDigest(package);
    return result;
  }
  if(profile=="round-regular"||profile=="round-handdrawn"||profile=="laser-transient"||
     profile=="marker-compact-v1"||profile=="chalk-compact-v1"||
     profile=="crayon-wax-v1"||profile=="watercolor-lite-v1"){
    const bool vectorPreset = profile=="round-regular"||profile=="round-handdrawn"||profile=="marker-compact-v1";
    const bool supported = revision==1 || revision==2 ||
        revision==3 ||
        (revision==4 && (vectorPreset||profile=="chalk-compact-v1"||profile=="watercolor-lite-v1")) ||
        (revision>=5 && revision<=7 && profile=="round-handdrawn") ||
        (revision==5 && profile=="round-regular") ||
        ((revision==5 || revision==6) && profile=="chalk-compact-v1") || (revision>=4 && revision<=8 && profile=="crayon-wax-v1");
    if(!supported)return {{},{},{},"unknown_profile_or_revision"};
    BrushPackage p;p.profileId=profile;p.packageId=profile=="round-regular"?"00000000000000000000000000000051":profile=="round-handdrawn"?"00000000000000000000000000000052":"00000000000000000000000000000053";
    p.compactConfig=foundation::InkBrushConfig{};
    p.revision=revision;
    if(revision>=2&&profile!="laser-transient"){
        p.compactConfig->algorithmVersion=2;p.compactConfig->materialVersion=2;
        p.compactConfig->materialResourceId=foundation::kInkMaterialV2ResourceId;
        p.compactConfig->materialResourceSha256=foundation::kInkMaterialV2ResourceSha256;
    }
    p.compactConfig->roundMode=profile=="round-regular"?foundation::InkRoundMode::kRegular:foundation::InkRoundMode::kHanddrawn;
    if(profile=="laser-transient"){
        auto& c=*p.compactConfig;
        c.family=foundation::InkFamily::kLaser;
        c.color={1,.1,.05,1};
        c.size=9;
        if(revision>=2){
            c.color={1.,27./255,12./255,1.};
            c.size=16;
            c.opacity=.75;
            c.laserTailLength=revision==3?4000:1500;
            c.laserFadeMs=revision==3?4000:1500;
        }
    }
    if(profile=="marker-compact-v1"){p.packageId="00000000000000000000000000000054";p.compactConfig->family=foundation::InkFamily::kMarker;p.compactConfig->opacity=.5;}
    if(profile=="chalk-compact-v1"){p.packageId="00000000000000000000000000000055";p.compactConfig->family=foundation::InkFamily::kChalk;}
    if(profile=="crayon-wax-v1"){p.packageId="00000000000000000000000000000056";p.compactConfig->family=foundation::InkFamily::kCrayon;}
    if(profile=="watercolor-lite-v1"){p.packageId="00000000000000000000000000000057";p.compactConfig->family=foundation::InkFamily::kWatercolor;p.compactConfig->size=32;p.compactConfig->opacity=.65;}
    if(revision==2&&profile=="chalk-compact-v1"){p.compactConfig->size=24;p.compactConfig->density=.72;p.compactConfig->textureScale=6;}
    if(revision==2&&profile=="watercolor-lite-v1"){p.compactConfig->size=40;p.compactConfig->wetEdge=.85;p.compactConfig->textureScale=12;}
    if(revision==3&&(profile=="round-regular"||profile=="round-handdrawn"||profile=="marker-compact-v1")){auto& c=*p.compactConfig;c.version=2;c.algorithmVersion=3;c.signalVersion=2;
        c.thinning=profile=="round-regular"?0:profile=="marker-compact-v1"?.5:.99;
        c.streamline=.13;c.smoothing=.61;c.pressureModel=foundation::InkPressureModel::kDistance;
        c.endTaper=profile=="round-handdrawn"?16:0;
    }
    // Keep the fixed-width round preset on the same evaluator as round-regular v2.
    if((revision==4&&vectorPreset)||(revision>=5&&profile=="round-handdrawn")){auto& c=*p.compactConfig;c.version=2;c.algorithmVersion=4;c.signalVersion=3;
        c.thinning=profile=="round-regular"?0:profile=="marker-compact-v1"?.5:.99;
        c.streamline=.13;c.smoothing=.61;c.pressureModel=foundation::InkPressureModel::kDistance;c.endTaper=0;
    }
    if(revision>=5&&profile=="round-handdrawn"){
        auto& c=*p.compactConfig;
        c.thinning=.5;
        c.streamline=0;
        c.smoothing=.5;
        c.color=revision>=6?std::array<double,4>{10./255,62./255,219./255,1}:
            std::array<double,4>{16./255,26./255,49./255,1};
    }
    if(profile=="round-handdrawn" && revision==7) {
        p.compactConfig->size=4;
        p.compactConfig->thinning=0;
    }
    if(profile=="round-regular" && revision==5) p.compactConfig->size=4;
    if(revision>=3&&profile=="crayon-wax-v1"){auto& c=*p.compactConfig;
        c.version=2;c.algorithmVersion=5;c.signalVersion=3;c.materialVersion=3;
        c.materialResourceId=foundation::kInkCrayonV3ResourceId;c.materialResourceSha256=foundation::kInkCrayonV3ResourceSha256;
        c.size=16;c.thinning=.65;c.streamline=.25;c.smoothing=.5;c.pressureModel=foundation::InkPressureModel::kDistance;
        c.textureScale=6;c.deposition=.75;c.endTaper=0;
        if(revision==4){
            c.materialVersion=5;
            c.materialResourceId=foundation::kInkDirectionalCrayonResourceId;
            c.materialResourceSha256=foundation::kInkDirectionalCrayonResourceSha256;
        }
        if(revision>=5){
            c.materialVersion=6;
            c.materialResourceId=foundation::kInkDryEdgeCrayonResourceId;
            c.materialResourceSha256=foundation::kInkDryEdgeCrayonResourceSha256;
        }
        if(revision>=6)c.color={224./255,49./255,49./255,1};
        if(revision>=7){
            c.materialVersion=9;
            c.materialResourceId=foundation::kInkMottledCrayonResourceId;
            c.materialResourceSha256=foundation::kInkMottledCrayonResourceSha256;
        }
        if(revision==8)c.size=18;
    }
    if(revision>=3&&(profile=="chalk-compact-v1"||profile=="watercolor-lite-v1")){auto& c=*p.compactConfig;
        c.version=2;c.algorithmVersion=6;c.signalVersion=3;c.materialVersion=4;
        c.materialResourceId=foundation::kInkDryWetV3ResourceId;c.materialResourceSha256=foundation::kInkDryWetV3ResourceSha256;
        c.size=profile=="chalk-compact-v1"?24:40;c.opacity=profile=="chalk-compact-v1"?1:.65;
        c.thinning=.55;c.streamline=.25;c.smoothing=.5;c.pressureModel=foundation::InkPressureModel::kDistance;
        c.textureScale=profile=="chalk-compact-v1"?6:12;c.density=.72;c.wetEdge=.4;
        if(revision>=4&&profile=="chalk-compact-v1"){
            c.materialVersion=7;
            c.materialResourceId=foundation::kInkChalkGrainEdgeResourceId;
            c.materialResourceSha256=foundation::kInkChalkGrainEdgeResourceSha256;
        }
        if(revision>=5)c.color={47./255,158./255,68./255,1};
        if(revision==6)c.size=12;
        if(revision==4&&profile=="watercolor-lite-v1"){
            c.materialVersion=10;
            c.materialResourceId=foundation::kInkWatercolorWashResourceId;
            c.materialResourceSha256=foundation::kInkWatercolorWashResourceSha256;
            c.color={115./255,185./255,239./255,1};
            c.opacity=.8;
            c.thinning=0;
            c.streamline=.15;
        }
    }
    p.vector.size=p.compactConfig->size;
    p.paint={p.compactConfig->color[0],p.compactConfig->color[1],p.compactConfig->color[2],p.compactConfig->color[3],p.compactConfig->opacity};
    return {p,{},brushPackageCanonicalDigest(p),{}};
  }
  if ((revision != 1U && !(profile == "chalk-grain-v1" && (revision == 2U || revision == 3U || revision == 4U))) ||
      (profile != "vector-solid-v1" && profile != "marker-flat-v1" && profile != "chalk-grain-v1" && profile != "membrane-v1")) {
    return {{}, {}, {}, "unknown_profile_or_revision"};
  }
  if (profile == "marker-flat-v1") return parseBrushPackage(kMarkerManifest, kMarkerPipeline);
  if (profile == "membrane-v1") return parseBrushPackage(kMembraneManifest, kMembranePipeline);
  if (profile == "chalk-grain-v1" && revision == 2U) return parseBrushPackage(kChalkV2Manifest, kChalkPipeline);
  if (profile == "chalk-grain-v1" && revision == 3U) return parseBrushPackage(kChalkV3Manifest, kChalkV3Pipeline);
  if (profile == "chalk-grain-v1" && revision == 4U) return parseBrushPackage(kChalkV4Manifest, kChalkV4Pipeline);
  if (profile == "chalk-grain-v1") return parseBrushPackage(kChalkManifest, kChalkPipeline);
  return parseBrushPackage(kManifest, kPipeline);
}

BrushPackageResult BrushPackageCatalog::loadDirectory(const std::string& manifestPath,
                                                       const std::string& pipelinePath) const {
  return loadBrushPackageFiles(manifestPath, pipelinePath);
}

}  // namespace canvas::ink
