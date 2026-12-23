#define main axiom_unused_benchmark_main
#include "operation_codec_bench.cpp"
#undef main
#include <filesystem>
#include <fstream>
#include <tuple>
int main(int argc,char** argv) {
  if(argc==3 && std::string(argv[1])=="verify") {
    std::ifstream in(argv[2],std::ios::binary); if(!in) return 1;
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in),{}};
    auto d=SemanticCodec::decodeProtobufOperation(bytes);
    if(!d.ok() || !validateEnvelope(d.operation,d.presence).ok() || !validatePayloadStructure(d.operation).ok()) return 2;
    const double expected=d.operation.kind()==OperationKind::kSetObjectSize?22:1;
    if(changed(d.operation)!=expected) return 3;
    auto encoded=SemanticCodec::encodeProtobufOperation(d.operation); if(!encoded.ok()) return 4;
    const auto file=std::filesystem::path(argv[2]).filename().string();
    std::size_t count=0; bool stroke=false;
    if(file.starts_with("size_single")) count=1;
    else if(file.starts_with("size_batch")) count=100;
    else if(file.starts_with("stroke_128")) {count=128;stroke=true;}
    else if(file.starts_with("stroke_2048")) {count=2048;stroke=true;}
    else if(file.starts_with("stroke_16384")) {count=16384;stroke=true;}
    else return 5;
    auto expectedOp=sample(count,stroke);change(expectedOp);
    const auto expectedBytes=SemanticCodec::encodeProtobufOperation(expectedOp);
    if(!expectedBytes.ok() || expectedBytes.bytes!=encoded.bytes) return 6;
    std::cout << "accepted original_bytes=" << bytes.size() << " canonical_bytes=" << encoded.bytes.size() << " byte_identical=" << (bytes==encoded.bytes) << '\n'; return 0;
  }
  if(argc!=2) return 1;
  std::filesystem::create_directories(argv[1]);
  for(const auto& spec:std::vector<std::tuple<const char*,std::size_t,bool>>{{"size_single",1,false},{"size_batch",100,false},{"stroke_128",128,true},{"stroke_2048",2048,true},{"stroke_16384",16384,true}}) {
    auto op=sample(std::get<1>(spec),std::get<2>(spec)); auto e=SemanticCodec::encodeProtobufOperation(op);if(!e.ok())return 2;
    std::ofstream out(std::filesystem::path(argv[1])/(std::string(std::get<0>(spec))+".bin"),std::ios::binary); out.write(reinterpret_cast<const char*>(e.bytes.data()),e.bytes.size()); if(!out) return 3;
    std::cout<<std::get<0>(spec)<<' '<<e.bytes.size()<<'\n';
  }
}
