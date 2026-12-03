#include "canvas/ink/brush_session.hpp"
#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/ink/compact_geometry.hpp"
#include <iostream>
#include <cmath>
#include <stdexcept>
using namespace canvas;
void need(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
 auto package=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",3).package;
 auto& cfg=*package.compactConfig;cfg.algorithmVersion=4;cfg.signalVersion=3;cfg.endTaper=0;
 ink::BrushSession session(1,ink::resolveBrushState(package,42));need(session.begin(),"begin");
 ink::BrushPreviewDelta preview;double x=0;
 for(unsigned i=0;i<22;++i){if(i)x+=i<12?20:2;ink::BrushSample s{x,50,.5,true,i+1,std::uint64_t(i+1)*10'000'000,true,i==21};
  need(session.append({&s,1},{},preview)==ink::BrushSessionError::kNone,"append");}
 ink::BrushCommitIntent intent;need(session.seal(intent)==ink::BrushSessionError::kNone,"seal");
 // Independently frozen output of pinned PF TS on this raw trace; p quantization
 // is the only accepted error, never a call to the implementation under test.
 need(std::abs(double(intent.knots.front().pressure)/65535-.1320693188740918)<2./65535,"fat start: PF initial pressure missing");
 need(std::abs(double(intent.knots.back().pressure)/65535-.259588884841479)<.012,"terminal pressure recovery missing");
 need(ink::compactRadius(cfg,intent.knots.front().pressure)<3,"start cap too large");
 const auto preset=ink::BrushPackageCatalog{}.loadDefault("round-handdrawn",4);
 need(bool(preset)&&preset.package.compactConfig->endTaper==0&&preset.package.compactConfig->endCap,"default tip forced to zero");

 auto base=ink::CompactBrushConfig{};base.algorithmVersion=4;base.streamline=.13;base.smoothing=.61;
 base.pressureModel=foundation::InkPressureModel::kDistance;base.geometryConfig=cfg;
 std::vector<ink::TimedBrushSample> trace;
 for(unsigned i=0;i<300;++i)trace.push_back({i*2.,std::sin(i*.09)*15,.2+i%5*.1,true,i+1,std::uint64_t(i)*8'000'000,true,i==299});
 ink::CompactBrushSession whole(base),single(base),predicted(base);
 need(whole.append(trace,{}),"batch fixture");
 for(auto sample:trace){
   auto prediction=sample;prediction.sequence+=1000;prediction.x+=40;prediction.timestampNs+=30'000'000;
   need(single.append({&sample,1},{}),"single input");
   need(predicted.append({&sample,1},{&prediction,1}),"predicted input");
 }
 need(whole.knots()==single.knots(),"batching changes persisted signal");
 need(whole.knots()==predicted.knots(),"predicted tail persisted");
 const auto before=single.knots();auto up=trace.back();up.sequence++;up.timestampNs+=500'000'000;
 need(single.append({&up,1},{}),"stationary up");need(before==single.knots(),"stationary up changes cap");
 auto deviceConfig=base;deviceConfig.pressureSource=ink::BrushPressureSource::kDevice;
 ink::CompactBrushSession device(deviceConfig);need(device.append(trace,{}),"device fixture");
 need(device.knots().back().pressure==std::lround(trace.back().pressure*65535),"device pressure replaced");
 auto invalid=trace.front();invalid.pressureCapability=false;
 ink::CompactBrushSession rejected(deviceConfig);need(!rejected.append({&invalid,1},{})&&rejected.confirmedCount()==0,"missing capability accepted");
 // The explicit timed model must carry the pressure resolved at each raw
 // observation through startup normalization, rather than reset it to .5.
 auto timedConfig=base;timedConfig.pressureModel=foundation::InkPressureModel::kTimedSpeed;
 ink::CompactBrushSession timed(timedConfig);
 auto shortTrace=trace;shortTrace.resize(10);for(auto& q:shortTrace)q.x=q.sequence*20.;shortTrace.back().terminal=true;
 need(timed.append(shortTrace,{}),"timed fixture");
 need(timed.knots().back().pressure<.4*65535,"timed startup resets simulated pressure");
 need(std::abs(timed.latestPressure()-double(timed.knots().back().pressure)/65535)<1e-9,"latest pressure is stale");

 const std::vector<ink::TimedBrushSample> deviceShort{{10,10,.2,true,1,1,true},{80,10,.9,true,2,10'000'001,true,true}};
 ink::CompactBrushSession deviceTwo(deviceConfig);need(deviceTwo.append(deviceShort,{}),"two device points");
 need(deviceTwo.knots().back().pressure==std::lround(.9*65535),"two-point device pressure lost in normalization");
 auto tap=deviceShort.front();tap.terminal=true;
 ink::CompactBrushSession dot(deviceConfig);need(dot.append({&tap,1},{}),"tap");
 need(dot.knots().size()==1&&dot.knots().front().x==tap.x&&dot.knots().front().y==tap.y,"tap gains artificial diagonal");
 // Dense input must retain bounded preview work even before the cursor has
 // crossed the replaceable tail's distance horizon.
 ink::CompactBrushSession dense(base);
 for(unsigned i=0;i<4000;++i){ink::TimedBrushSample q{i*.01,50,0,false,i+1,std::uint64_t(i)*1'000'000};need(dense.append({&q,1},{}),"dense fixture");}
 need(dense.metrics().copiedKnots<4000ULL*512,"dense input causes unbounded tail copies");
 const auto wax=ink::BrushPackageCatalog{}.loadDefault("crayon-wax-v1",3);need(bool(wax),"wax preset");
 need(ink::brushPackageCanonicalDigest(wax.package)!=ink::brushPackageCanonicalDigest(ink::BrushPackageCatalog{}.loadDefault("crayon-wax-v1",2).package),"wax digest aliases old revision");
 auto waxConfig=base;waxConfig.algorithmVersion=5;waxConfig.geometryConfig=wax.package.compactConfig;
 ink::CompactBrushSession waxWhole(waxConfig),waxSingle(waxConfig),waxPredicted(waxConfig);
 need(waxWhole.append(trace,{}),"wax batch");
 for(auto sample:trace){auto prediction=sample;prediction.sequence+=1000;prediction.x+=40;prediction.timestampNs+=30'000'000;
   need(waxSingle.append({&sample,1},{})&&waxPredicted.append({&sample,1},{&prediction,1}),"wax append");}
 need(waxWhole.knots()==waxSingle.knots()&&waxWhole.knots()==waxPredicted.knots(),"wax prediction or batching changes commit");
 const auto fountain=ink::BrushPackageCatalog{}.loadDefault("fountain-pen-v1",2);
 need(bool(fountain),"rounded fountain pen revision missing");
 auto fountainPackage=fountain.package;
 fountainPackage.compactConfig->size=18;
 std::vector<ink::BrushSample> fold;
 const auto point=[&](double x,double y){const auto i=fold.size()+1;fold.push_back({x,y,.5,true,i,i*8'000'000ULL,true,false});};
 for(int y=10;y<90;y+=2)point(20,y);
 point(20,90);
 for(int i=1;i<=40;++i)point(20+i,90-2*i);
 for(int y=12;y<=90;y+=2)point(60,y);
 fold.back().terminal=true;
 ink::BrushSession fountainWhole(1,ink::resolveBrushState(fountainPackage,42));
 ink::BrushSession fountainSingle(1,ink::resolveBrushState(fountainPackage,42));
 need(fountainWhole.begin()&&fountainSingle.begin(),"fountain begin");
 need(fountainWhole.append(fold,{},preview)==ink::BrushSessionError::kNone,"fountain batch");
 for(const auto& sample:fold)need(fountainSingle.append({&sample,1},{},preview)==ink::BrushSessionError::kNone,"fountain live");
 ink::BrushCommitIntent folded,foldedSingle;
 need(fountainWhole.seal(folded)==ink::BrushSessionError::kNone&&
      fountainSingle.seal(foldedSingle)==ink::BrushSessionError::kNone&&folded.knots==foldedSingle.knots,"fountain batching changes curve");
 for(const auto& k:folded.knots){
   need(k.x>25||k.y<89,"bottom reversal keeps a sharp vertex");
   need(k.x<55||k.x>64||k.y>11,"top reversal keeps a sharp vertex");
 }
 need(folded.knots.back().x==60&&folded.knots.back().y==90,"fountain misses final endpoint");
 const auto revised=ink::BrushPackageCatalog{}.loadDefault("fountain-pen-v1",3);
 need(bool(revised),"fountain preset with a light crest missing");
 auto revisedPackage=revised.package;
 revisedPackage.compactConfig->size=18;
 ink::BrushSession revisedStroke(1,ink::resolveBrushState(revisedPackage,42));
 need(revisedStroke.begin()&&revisedStroke.append(fold,{},preview)==ink::BrushSessionError::kNone,"fountain crest input");
 ink::BrushCommitIntent revisedFold;
 need(revisedStroke.seal(revisedFold)==ink::BrushSessionError::kNone,"fountain crest commit");
 const auto crest=std::min_element(revisedFold.knots.begin(),revisedFold.knots.end(),[](const auto& a,const auto& b){
   const auto height=[](const auto& k){return k.x>=50?k.y:1e9;};
   return height(a)<height(b);
 });
 need(crest!=revisedFold.knots.end()&&crest->y<25&&crest->pressure<21000,"fountain loads ink before turning down");
 const auto descending=std::find_if(crest,revisedFold.knots.end(),[&](const auto& k){return k.y>=crest->y+5;});
 need(descending!=revisedFold.knots.end()&&descending->pressure<30000,"fountain thickens abruptly just below the crest");
 need(revisedFold.knots.back().pressure>49000,"fountain never recovers its downstroke weight");
 const auto covered=ink::BrushPackageCatalog{}.loadDefault("fountain-pen-v1",4);
 need(bool(covered),"fountain preset with covered upstroke missing");
 auto coveredPackage=covered.package;
 coveredPackage.compactConfig->size=18;
 ink::BrushSession coveredStroke(1,ink::resolveBrushState(coveredPackage,42));
 need(coveredStroke.begin()&&coveredStroke.append(fold,{},preview)==ink::BrushSessionError::kNone,"covered fountain input");
 ink::BrushCommitIntent coveredFold;
 need(coveredStroke.seal(coveredFold)==ink::BrushSessionError::kNone,"covered fountain commit");
 const auto coveredCrest=std::find_if(coveredFold.knots.begin(),coveredFold.knots.end(),[&](const auto& k){return k.x==crest->x&&k.y==crest->y;});
 need(coveredCrest!=coveredFold.knots.end()&&coveredCrest->pressure>49000,"descending nib does not cover the turn");
 const auto rising=std::find_if(coveredFold.knots.begin(),coveredCrest,[](const auto& k){return k.x>38&&k.x<45;});
 need(rising!=coveredCrest&&rising->pressure<20000,"fountain loses its thin upstroke before the turn");
 const auto soft=ink::BrushPackageCatalog{}.loadDefault("fountain-pen-v1",5);
 need(bool(soft),"fountain preset with softer reversals missing");
 auto softPackage=soft.package;
 softPackage.compactConfig->size=18;
 ink::BrushSession softStroke(1,ink::resolveBrushState(softPackage,42));
 need(softStroke.begin()&&softStroke.append(fold,{},preview)==ink::BrushSessionError::kNone,"soft fountain input");
 ink::BrushCommitIntent softFold;
 need(softStroke.seal(softFold)==ink::BrushSessionError::kNone,"soft fountain commit");
 const auto softCrest=std::find_if(softFold.knots.begin(),softFold.knots.end(),[&](const auto& k){return k.x==crest->x&&k.y==crest->y;});
 need(softCrest!=softFold.knots.end()&&softCrest->pressure>26000&&softCrest->pressure<43000,
      "tight fountain crest needs moderate width");
 need(softFold.knots.back().pressure>49000,"soft fountain turn weakens the steady downstroke");
 const auto joined=ink::BrushPackageCatalog{}.loadDefault("fountain-pen-v1",6);
 need(bool(joined),"fountain preset with a continuous crest missing");
 const auto& joinConfig=*joined.package.compactConfig;
 const foundation::InkKnot hardTurn[]{{38,80,10000},{60,18,40000},{58,42,56000},{58,90,56000}};
 const auto joinContour=ink::compileCompactContour(joinConfig,hardTurn);
 need(joinContour.caps.size()==2,"tight fountain crest adds a separate round cap");
 need(joinContour.patches.size()>=4,"continuous crest lost the ribbon between legs");
 ink::BrushSession joinedStroke(1,ink::resolveBrushState(joined.package,42));
 need(joinedStroke.begin()&&joinedStroke.append(fold,{},preview)==ink::BrushSessionError::kNone,"continuous fountain input");
 ink::BrushCommitIntent joinedFold;
 need(joinedStroke.seal(joinedFold)==ink::BrushSessionError::kNone&&joinedFold.knots.back().pressure>49000,
      "continuous crest loses the full-weight downstroke");
 for(const auto profile:{"chalk-compact-v1","watercolor-lite-v1"}){
   const auto package=ink::BrushPackageCatalog{}.loadDefault(profile,3);need(bool(package),"drywet preset");
   need(ink::brushPackageCanonicalDigest(package.package)!=ink::brushPackageCanonicalDigest(ink::BrushPackageCatalog{}.loadDefault(profile,2).package),"drywet digest aliases old revision");
   auto config=base;config.algorithmVersion=6;config.geometryConfig=package.package.compactConfig;
   ink::CompactBrushSession whole(config),single(config),predicted(config);need(whole.append(trace,{}),"drywet batch");
   for(auto sample:trace){auto prediction=sample;prediction.sequence+=1000;prediction.x+=40;prediction.timestampNs+=30'000'000;
     need(single.append({&sample,1},{})&&predicted.append({&sample,1},{&prediction,1}),"drywet append");}
   need(whole.knots()==single.knots()&&whole.knots()==predicted.knots(),"drywet prediction or batching changes commit");
 }
 std::cout<<"VectorQuality: PF endpoints, batches, prediction, release, device/timed pressure, tap, bounded dense input passed\n";
}
