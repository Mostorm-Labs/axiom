#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/validator.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
using namespace canvas::semantic;
ObjectId id(std::uint64_t n){return ObjectId::fromUint64(n);}
ObjectRecord shape(std::uint64_t n){ObjectRecord o;o.id=id(n);o.kind=ObjectKind::kShape;o.kind_version=1;o.placement.order_key=OrderKey({16});o.content=ShapeContent{1,20,20};return o;}
ObjectRecord stroke(std::uint64_t n){auto o=shape(n);o.kind=ObjectKind::kVectorStroke;StrokeRecord s{};s.brush.brush_family_id=1;s.brush.brush_version=1;s.brush.nominal_size=1;s.brush.opacity=1;s.data=VectorStrokeData{{StrokeSample{{0,0},1,{0,0}}}};o.content=VectorStrokeContent{s};return o;}
int main(int argc,char** argv){
 if(argc==3 && std::string(argv[1])=="reject_unknown") {
  std::ifstream f(argv[2],std::ios::binary);if(!f)return 12;std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(f),{}};
  if(SemanticCodec::decodeProtobufOperation(data).ok())return 13;
  std::cout<<"native SemanticCodec rejected unknown fields\n";return 0;
 }
 if(argc==3 && std::string(argv[1])=="verify_protocol") {
  for(int i=1;i<=21;++i) {
   auto path=std::filesystem::path(argv[2])/("kind_"+std::to_string(i)+".protocol.bin");
   std::ifstream f(path,std::ios::binary);if(!f)return 5;std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(f),{}};
   auto d=SemanticCodec::decodeProtobufOperation(data);
   if(!d.ok() || unsigned(d.operation.kind())!=unsigned(i) || !validateEnvelope(d.operation,d.presence).ok())return 6;
   auto encoded=SemanticCodec::encodeProtobufOperation(d.operation);if(!encoded.ok() || encoded.bytes!=data)return 7;
   auto originalPath=std::filesystem::path(argv[2])/("kind_"+std::to_string(i)+".bin");std::ifstream orig(originalPath,std::ios::binary);std::vector<std::uint8_t> original{std::istreambuf_iterator<char>(orig),{}};auto od=SemanticCodec::decodeProtobufOperation(original);
   if(!od.ok() || od.operation.payload!=d.operation.payload || d.operation.id==od.operation.id)return 8;
  }
  std::cout<<"21 edited operations verified by native SemanticCodec\n";return 0;
 }
 if(argc!=2)return 1;std::filesystem::create_directories(argv[1]);
 auto a=shape(1),st=stroke(7),st2=stroke(8);
 VectorPathGeometry path{FillRule::kNonZero,{MoveTo{{0,0}},LineTo{{1,1}}}};
 ImageContent image{ResourceId{id(800)},10,10,std::nullopt,ImageContentMode::kFit,10,10};
 EraseCubicSegment segment{EraseKnot{{0,0},1},EraseKnot{{1,1},1},{0.5,0.5},{0.5,0.5}};
 EraseMaskRecord mask{id(500),SweptCircleMask{{segment}}};
 TextStyle style{};style.font_resource_id=ResourceId{id(700)};style.font_size=12;style.weight=400;style.color=ColorValue{0,0,0,1};
 RichTextDelta delta{1U,{InsertTextStep{id(770),0U,"X",style}}};
 ConnectorContent c{};c.start.value=FreePointEndpoint{{0,0}};c.end.value=FreePointEndpoint{{1,1}};c.routing=ConnectorRouting::kStraight;
 ResourceManifestEntry entry;entry.resource_id=ResourceId{id(300)};entry.resource_revision=1;entry.content_hash="sha256:"+std::string(64,'a');entry.byte_length=1;entry.decode_version=1;entry.metadata={0x08,0x01,0x10,0x01,0x18,0x01,0x20,0x01};
 UpdateResourceManifestOp resource;resource.upserts={entry};resource.expectations={{entry.resource_id,ResourceExpectationState::kNeverUsed,0}};
 auto wrapper=shape(2);wrapper.kind=ObjectKind::kSection;wrapper.placement.order_key=OrderKey({32});wrapper.content=SectionContent{{0,0,100,80},"allocation",4,16};
 auto before=std::get<SectionContent>(wrapper.content);auto after=before;after.title="renamed";
 SetSectionContentOp section{{{wrapper.id,1,before,after}},{}};
 EditContainerTopologyOp topology;topology.guard.nodes={{a.id,a.kind,a.kind_version,a.placement,a.transform}};topology.guard.child_sets={{{},{{a.id,a.placement.order_key}}}};topology.relocations={{a.id,Placement{wrapper.id,OrderKey({16})},a.transform}};topology.effect=IntroduceWrappersEffect{{wrapper}};
 TableContent table;table.rows={{id(100),48},{id(101),60}};table.columns={{id(200),120},{id(201),160}};for(std::size_t i=0;i<4;++i){TableCell cell;cell.text.layout=RichTextLayout{table.columns[i%2].size-12};table.cells.push_back(cell);}auto next=table;next.rows[0].size=72;
 std::vector<OperationPayload> values={InsertObjectsOp{{a}},DeleteObjectsOp{{a.id}},RestoreObjectsOp{{a}},SetPlacementsOp{{{a.id,a.placement}}},SetTransformsOp{{{a.id,a.transform}}},PatchPropertiesOp{{{a.id,1,PropertyPatchAction::kSet,PropertyValue{false}}}},SetObjectSizeOp{{{a.id,21,22}}},SetVectorPathGeometryOp{a.id,path},SetImageContentOp{a.id,image},AddStrokeOp{st},SplitStrokesOp{{{st.id,{st2}}}},AddEraseMasksOp{{{st.id,{mask}}}},RemoveEraseMasksOp{{{st.id,{mask.id}}}},EditRichTextOp{a.id,delta},SetConnectorContentOp{a.id,c},resource,section,topology,SetDocumentBackgroundOp{},EditTableOp{a.id,TableEditKind::kResize,table,next},SetShapeKindOp{a.id,1,2}};
 for(std::size_t i=0;i<values.size();++i){Operation op{OperationId{id(1000+i)},DocumentId{id(3000)},1,1,values[i]};auto encoded=SemanticCodec::encodeProtobufOperation(op);if(!encoded.ok()){std::cerr<<"encode kind "<<i+1<<" failed "<<static_cast<int>(encoded.error)<<'\n';return 2;}auto d=SemanticCodec::decodeProtobufOperation(encoded.bytes);if(!d.ok() || unsigned(d.operation.kind())!=i+1)return 3;std::ofstream f(std::filesystem::path(argv[1])/("kind_"+std::to_string(i+1)+".bin"),std::ios::binary);f.write(reinterpret_cast<const char*>(encoded.bytes.data()),encoded.bytes.size());if(!f)return 4;std::cout<<i+1<<" "<<encoded.bytes.size()<<'\n';}
}
