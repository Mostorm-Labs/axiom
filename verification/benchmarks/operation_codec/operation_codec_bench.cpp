#include "canvas/semantic/codec.hpp"
#include "canvas/semantic/validator.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using namespace canvas::semantic;
using Clock = std::chrono::steady_clock;
static volatile std::size_t sink = 0;
static void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
static Operation sample(std::size_t count, bool stroke) {
    Operation op; op.id=OperationId(ObjectId::fromUint64(11)); op.document_id=DocumentId(ObjectId::fromUint64(12)); op.schema_version=1; op.payload_version=stroke?3:1;
    if (!stroke) { SetObjectSizeOp p; for(std::size_t i=0;i<count;++i) p.items.push_back({ObjectId::fromUint64(i+100),21.0+i,22.0+i}); op.payload=std::move(p); }
    else { ObjectRecord obj; obj.id=ObjectId::fromUint64(13); obj.kind=ObjectKind::kVectorStroke; obj.kind_version=3; obj.placement.order_key=OrderKey({128}); CompactStrokeContent c; c.stroke.knots.reserve(count); for(std::size_t i=0;i<count;++i) c.stroke.knots.push_back({double(i)*0.25,std::sin(double(i)*0.01)*20.0,static_cast<std::uint16_t>(20000+i%30000)}); obj.content=std::move(c); op.payload=AddStrokeOp{std::move(obj)}; }
    return op;
}
static void change(Operation& op) { if(op.kind()==OperationKind::kSetObjectSize) std::get<SetObjectSizeOp>(op.payload).items.front().width+=1; else std::get<CompactStrokeContent>(std::get<AddStrokeOp>(op.payload).object.content).stroke.knots.front().x+=1; }
static double changed(const Operation& op) { if(op.kind()==OperationKind::kSetObjectSize) return std::get<SetObjectSizeOp>(op.payload).items.front().width; return std::get<CompactStrokeContent>(std::get<AddStrokeOp>(op.payload).object.content).stroke.knots.front().x; }
static void run(const char* name, std::size_t count, bool stroke, int iterations) {
    auto op=sample(count,stroke); auto encoded=SemanticCodec::encodeProtobufOperation(op); require(encoded.ok(),"sample encode"); auto d=SemanticCodec::decodeProtobufOperation(encoded.bytes); require(d.ok(),"sample decode"); require(validateEnvelope(d.operation,d.presence).ok() && validatePayloadStructure(d.operation).ok(),"invalid sample"); require(d.operation.payload==op.payload,"roundtrip mismatch"); auto edited=d.operation; change(edited); auto e=SemanticCodec::encodeProtobufOperation(edited); require(e.ok(),"edited encode"); auto dd=SemanticCodec::decodeProtobufOperation(e.bytes); require(dd.ok() && dd.operation.payload==edited.payload && changed(dd.operation)==changed(op)+1,"edit mismatch");
    for(int mode=0;mode<3;++mode) { std::size_t acc=0; auto loop=[&](int n){for(int i=0;i<n;++i) { if(mode==0){auto r=SemanticCodec::encodeProtobufOperation(op);require(r.ok(),"encode");acc+=r.bytes.size()+r.bytes[0];} else {auto r=SemanticCodec::decodeProtobufOperation(encoded.bytes);require(r.ok(),"decode"); if(mode==1) acc+=static_cast<std::size_t>(r.operation.kind()); else {change(r.operation);auto out=SemanticCodec::encodeProtobufOperation(r.operation);require(out.ok(),"edit encode");acc+=out.bytes.size()+out.bytes[0];}}}}; loop(std::max(5,iterations/10)); std::vector<double> samples; for(int r=0;r<31;++r){auto start=Clock::now();loop(iterations);auto stop=Clock::now();samples.push_back(std::chrono::duration<double,std::micro>(stop-start).count()/iterations);} sink=acc; std::sort(samples.begin(),samples.end()); double med=samples[15],p95=samples[29]; std::cout<<name<<','<<count<<','<<encoded.bytes.size()<<','<<(mode==0?"encode":mode==1?"decode":"edit_encode")<<','<<iterations<<','<<std::fixed<<std::setprecision(3)<<med<<','<<p95<<','<<1000000.0/med<<','<<(encoded.bytes.size()*1000000.0/med/1048576.0)<<'\n'; }
}
int main(){try{std::cout<<"sample,count,bytes,mode,iterations_per_batch,median_us_batch_mean,p95_us_batch_mean,ops_per_sec,MiB_per_sec\n";run("size_single",1,false,1000);run("size_batch",100,false,100);run("compact_stroke",128,true,100);run("compact_stroke",2048,true,10);run("compact_stroke",16384,true,2);std::cerr<<"sink="<<sink<<'\n';}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}return 0;}
