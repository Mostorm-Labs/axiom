// Private deterministic benchmark input generator. All snapshots go through the Semantic codec.
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/semantic/snapshot.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using namespace canvas;
using namespace canvas::semantic;
using Json = nlohmann::json;
using Path = std::filesystem::path;
const ResourceId font{ObjectId::fromUint64(0xF17E01)}, image{ObjectId::fromUint64(0xF17E02)};
const std::array<std::string, 8> types{"shape","image","table","text","connector","ink","chalk","crayon"};

std::string hexId(ObjectId id) {
    const char digits[] = "0123456789abcdef";
    std::string result;
    for (auto byte : id.bytes) { result += digits[byte >> 4]; result += digits[byte & 15]; }
    return result;
}

RichTextContent label(std::size_t index, const std::string& value) {
    TextStyle style;
    style.font_resource_id = font;
    style.font_size = 16;
    style.weight = 400;
    style.color = {.07F,.15F,.38F,1};
    Paragraph paragraph;
    paragraph.id = ObjectId::fromUint64(1000000 + index);
    paragraph.style.alignment = ParagraphAlignment::kLeft;
    paragraph.style.line_height = 1.2;
    paragraph.runs.push_back({value,style});
    RichTextContent result;
    result.document.paragraphs.push_back(std::move(paragraph));
    return result;
}

ObjectRecord entry(std::size_t index, unsigned kind, double x, double y, double scale) {
    ObjectRecord object;
    object.id = ObjectId::fromUint64(index + 1);
    object.placement.order_key = OrderKey({static_cast<std::uint8_t>(index >> 16),
        static_cast<std::uint8_t>(index >> 8), static_cast<std::uint8_t>(index), 128});
    object.kind_version = 1;
    object.transform = {scale,0,0,scale,x,y};
    if (kind == 0) {
        object.kind = ObjectKind::kShape;
        const bool ellipse = index >= 56 && index % 3 == 0;
        object.content = ShapeContent{ellipse ? 2U : 1U,32,24};
        object.properties.entries={{0x100U,FillStyleValue{SolidFill{{.15F,.55F,.82F,1}}}}};
    } else if (kind == 1) {
        object.kind = ObjectKind::kImage;
        object.content = ImageContent{image,16,16,std::nullopt,ImageContentMode::kStretch,32,24};
    } else if (kind == 2) {
        object.kind = ObjectKind::kTable;
        TableContent table;
        const auto start = 2000000 + index*4;
        table.rows={{ObjectId::fromUint64(start),32},{ObjectId::fromUint64(start+1),32}};
        table.columns={{ObjectId::fromUint64(start+2),40},{ObjectId::fromUint64(start+3),40}};
        for (unsigned i=0;i<4;++i) { TableCell cell; cell.text.layout=RichTextLayout{28}; table.cells.push_back(cell); }
        object.content=std::move(table);
    } else if (kind == 3) {
        object.kind = ObjectKind::kRichText;
        object.content = label(index, "Note " + std::to_string(index + 1));
    } else if (kind == 4) {
        object.kind = ObjectKind::kConnector;
        object.content = ConnectorContent{{FreePointEndpoint{{0,0}}},{FreePointEndpoint{{40,0}}},ConnectorRouting::kStraight};
    } else {
        static const std::array<foundation::InkBrushConfig,3> configs{
            *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4).package.compactConfig,
            *ink::BrushPackageCatalog{}.loadDefault("chalk-compact-v1",3).package.compactConfig,
            *ink::BrushPackageCatalog{}.loadDefault("crayon-wax-v1",3).package.compactConfig};
        object.kind = ObjectKind::kVectorStroke;
        object.kind_version = 3;
        CompactStrokeRecord stroke;
        stroke.config = configs.at(kind-5); stroke.seed = 100 + index;
        for(unsigned k=0;k<32;++k)
            stroke.knots.push_back({k*1.5,4*std::sin(k*.20),static_cast<std::uint16_t>(32000+k*50)});
        object.content = CompactStrokeContent{std::move(stroke)};
    }
    return object;
}

void generate(std::size_t count, const Path& dir) {
    if (count < 56 || count > 100000) throw std::runtime_error("object count must be in [56,100000]");
    SemanticSnapshot scene;
    scene.schema_version=3; scene.document_id=DocumentId{ObjectId::fromUint64(0xF17000+count)};
    scene.document_revision=1; scene.digest_algorithm=1;scene.recovery_frontier={8,1,16,1,24,1};
    scene.manifest_present=true;scene.manifest.manifest_revision=1;
    Json resources;
    std::ifstream(dir/"resources.json") >> resources;
    for (auto& r : resources) {
        const bool isFont = r.at("mime")=="font/ttf";
        ResourceManifestEntry e;
        e.resource_id=isFont?font:image;e.resource_kind=isFont?ResourceKind::kFont:ResourceKind::kImage;
        e.resource_revision=1;e.content_hash="sha256:"+r.at("sha256").get<std::string>();
        e.byte_length=r.at("bytes");e.decode_version=1;e.layout_version=isFont?1:0;
        e.metadata=isFont ? std::vector<std::uint8_t>{8,1,16,0,24,1} : std::vector<std::uint8_t>{8,1,16,16,24,16,32,1};
        r["id"]=hexId(e.resource_id.value);scene.manifest.entries.push_back(e);
    }
    const std::array<double,8> x{16,108,202,310,470,582,680,780};
    const std::array<double,8> y{24,24,18,16,54,52,52,52};
    const std::array<double,8> hitX{48,140,226,332,515,604,702,802};
    const std::array<double,8> hitY{48,48,44,36,54,52,52,52};
    const std::array<double,8> targetScale{2,2,1,2,2.25,1,1,1};
    Json result, group = Json::array();
    for (std::size_t i=0;i<count;++i) {
        unsigned k; double px,py,scale;
        if (i<8) {
            k=static_cast<unsigned>(i);px=x[i];py=y[i];scale=targetScale[i];
            result["targets"][types[k]]={{"id",hexId(ObjectId::fromUint64(i+1))},{"point",{hitX[i],hitY[i]}}};
        } else if (i<56) {
            k=0;px=20+(i-8)%8*22;py=134+(i-8)/8*22;scale=.45;
            group.push_back(hexId(ObjectId::fromUint64(i+1)));
        } else {
            const auto n=i-56;
            k=static_cast<unsigned>(n%8);
            // Keep the same visible workload as the document grows beyond the first 1,024 mixed objects.
            px=254+(n%32)*22;py=146+(n/32)*21;scale=.44;
        }
        scene.objects.push_back(entry(i,k,px,py,scale));
        auto& bucket=result["composition"][types[k]];bucket=bucket.is_null()?1:bucket.get<int>()+1;
    }
    result["marquee"]={{"start",{12,122}},{"end",{200,266}},{"count",48},{"ids",group},{"dragPoint",{26,139}}};
    if(!SnapshotCodec::populateRequirements(scene) || !SnapshotCodec::bindDigests(scene,SnapshotCapability::kCurrent))
        throw std::runtime_error("benchmark snapshot bind failed");
    const auto encoded=SnapshotCodec::encode(scene,SnapshotCapability::kCurrent);
    if(!encoded.ok())throw std::runtime_error("benchmark snapshot encode failed: "+std::to_string(unsigned(encoded.error)));
    const auto decoded=SnapshotCodec::decode(encoded.bytes,SnapshotCapability::kCurrent);
    if(!decoded.ok() || decoded.snapshot->objects.size()!=count || decoded.snapshot->document_digest!=scene.document_digest)
        throw std::runtime_error("benchmark snapshot round trip failed");
    result.update(Json{{"objects",count},{"documentId",hexId(scene.document_id.value())},{"documentRevision","1"},
        {"recoveryFrontier",scene.recovery_frontier},{"checkpointDigest",scene.checkpoint_digest},{"resourceBinding","1"},{"resources",resources}});
    std::ofstream file(dir/"fixture.axsnap",std::ios::binary);
    file.write(reinterpret_cast<const char*>(encoded.bytes.data()),encoded.bytes.size());
    file.close(); if(!file)throw std::runtime_error("snapshot write failed");
    std::ofstream meta(dir/"fixture.json");meta<<result.dump(2)<<'\n';
    meta.close(); if (!meta) throw std::runtime_error("metadata write failed");
}
}
int main(int argc,char** argv) {
    try {
        if(argc!=3) throw std::runtime_error("expected: object-count output-directory");
        generate(std::stoul(argv[1]),argv[2]);
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
