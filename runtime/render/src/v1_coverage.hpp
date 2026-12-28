#pragma once
#include "canvas/render/frame_plan.hpp"
#include "canvas/render/render_cache.hpp"
#include "canvas/resources/resource_budget_manager.hpp"
#include "include/core/SkData.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageGenerator.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkSurface.h"
#include "include/core/SkPixmap.h"
#include <algorithm>
#include <array>
#include <optional>
#include <vector>
#include <cstring>
#include <map>
#include <unordered_map>

namespace canvas::render::internal {

// A V1 round tile is opaque grayscale. Keep only its occupied rows, but
// preserve the original tile origin for the material sampler. Rebasing
// a tight subimage changes linear sampling at antialiased edges.
class V1CoverageImage final : public SkImageGenerator {
 public:
    V1CoverageImage(int w, int h, int top, sk_sp<SkData> rows)
        : SkImageGenerator(SkImageInfo::Make(w, h, kGray_8_SkColorType, kOpaque_SkAlphaType)),
          top_(top), rows_(std::move(rows)) {}
 private:
    bool onGetPixels(const SkImageInfo& info, void* dst, std::size_t stride, const Options&) override {
        if (info != getInfo()) return false;
        const auto width = std::size_t(info.width());
        const int end = top_ + int(rows_->size() / width);
        for (int y = 0; y < info.height(); ++y) {
            auto* row = static_cast<std::uint8_t*>(dst) + y * stride;
            if (y >= top_ && y < end) std::memcpy(row, rows_->bytes() + (y - top_) * width, width);
            else std::memset(row, 0, width);
        }
        return true;
    }
    int top_;
    sk_sp<SkData> rows_;
};

class V1CoverageCache;
class V1Coverage final {
 public:
    sk_sp<SkImage> lookup(int x, int y, int w, int h) const;
    sk_sp<SkImage> remember(int x, int y, SkSurface& surface);
    sk_sp<SkImage> packed(GrRecordingContext*,int x,int y,int w,int h,int& lane);
    sk_sp<SkImage> previewSample(SkSurface&,bool&);
    bool staging() const {return staging_;}
    const auto& knots() const {return knots_;}
 private:
    friend class V1CoverageCache;
    bool staging_ = false;
    // A retained prefix is usable tile by tile, but cannot establish the
    // raster path for an entire masked stroke on undo/redo.
    bool partial_ = false;
    struct Pack {
        resources::ResourceLease lease;
        sk_sp<SkImage> image;
        GrRecordingContext* context;
    };
    struct Tile {
        resources::ResourceLease lease;
        sk_sp<SkImage> image;
        std::size_t charge;
        sk_sp<SkData> rows{};
        int top=0;
        std::shared_ptr<Pack> pack{};
        int lane=0;
    };
    V1CoverageCache* owner_ = nullptr;
    resources::ResourceLease metadata_;
    SkMatrix matrix_;
    foundation::InkBrushConfig config_;
    std::vector<foundation::InkKnot> knots_;
    std::map<std::array<int, 4>, Tile> tiles_;
    std::size_t bytes_ = 0, packedBytes_ = 0;
};

// One render owner. Exact source comparison is independent of the erase
// history. Packs contain pre-material coverage only, never a mask or layer.
class V1CoverageCache final {
 public:
    // Staging tiles are CPU-only and never sampled by the preview GPU.
    // Re-admit under the destination budget before moving immutable images.
    void importPreview(V1Coverage& dst,V1CoverageCache& staging,std::uint64_t seed) {
        auto i=staging.strokes_.find(foundation::ObjectId::fromUint64(seed));
        if(i==staging.strokes_.end())return;
        auto& src=i->second;
        if(!src.staging_ || src.matrix_!=dst.matrix_ || src.config_!=dst.config_ || src.knots_!=dst.knots_)return;
        for(auto& [key,tile]:src.tiles_){
            if(dst.tiles_.contains(key))continue;
            auto charge=tile.charge;
            auto token=reserve(charge);
            if (!token) { dst.partial_ = true; break; }
            tile.lease=std::move(*token);
            dst.tiles_.emplace(key,std::move(tile));
            dst.bytes_+=charge;
            bytes_+=charge;
        }
        staging.bytes_-=src.bytes_;
        staging.strokes_.erase(i);
    }
    void clear() noexcept { strokes_.clear(); bytes_ = packedBytes_ = 0; }
    template<class Groups> void prune(const Groups& groups) {
        for (auto it=strokes_.begin(); it!=strokes_.end();) {
            if (groups.find(it->first)) {++it; continue;}
            packedBytes_ -= it->second.packedBytes_;
            bytes_ -= it->second.bytes_;
            it = strokes_.erase(it);
        }
    }
    V1Coverage* stage(std::uint64_t seed,const foundation::InkBrushConfig& config,
                      std::vector<foundation::InkKnot> knots,const SkMatrix& matrix,
                      const RenderCacheOptions& options,const std::shared_ptr<resources::ResourceBudgetManager>& budget){
        // A chunk starts at its predecessor's last point. The committed V1
        // source collapses equal adjacent knots, including coincident pressure.
        knots.erase(std::unique(knots.begin(),knots.end()),knots.end());
        const auto id=foundation::ObjectId::fromUint64(seed);
        if(!strokes_.contains(id) && (strokes_.size()>=std::min<std::size_t>(64,options.maxEntries) ||
           (limit_ && bytes_>=limit_*7/8)))clear();
        auto* item=get(id,config,knots,matrix,options,budget,nullptr,true);
        if(item)item->staging_=true;
        return item;
    }
    // Unconsumed recent tiles may span several cooperative opportunities.
    // Never carry GPU resources into a staging cache or merge across budgets.
    bool contains(std::uint64_t seed) const {
        return strokes_.contains(foundation::ObjectId::fromUint64(seed));
    }
    void inherit(V1CoverageCache& previous) {
        if(previous.budget_!=budget_)return;
        for(auto it=previous.strokes_.begin();it!=previous.strokes_.end() && strokes_.size()<maxStaged_;){
            auto current=it++;
            auto& item=current->second;
            if(!item.staging_ || strokes_.contains(current->first) || item.bytes_>limit_-bytes_)continue;
            const auto bytes=item.bytes_;
            auto result=strokes_.insert(previous.strokes_.extract(current));
            result.position->second.owner_=this;
            bytes_+=bytes;
        }
    }
    bool empty() const noexcept { return strokes_.empty(); }
    V1Coverage* get(const ReferenceTraversalEntry& entry, const SkMatrix& matrix,
                    const RenderCacheOptions& options, const std::shared_ptr<resources::ResourceBudgetManager>& budget,
                    RenderCacheWork& work, bool admit) {
        if (!budget || !options.enabled || !options.maxEntries || !matrix.isFinite() ||
            entry.geometryChunked || (!admit && empty())) return nullptr;
        const auto* compact = std::get_if<CompactStrokeReferenceCommand>(&entry.command);
        if (!compact) return nullptr;
        const auto& stroke = compact->content.get().stroke;
        return get(entry.record.objectId,stroke.config,stroke.knots,matrix,options,budget,&work,admit);
    }
 private:
    V1Coverage* get(foundation::ObjectId id,const foundation::InkBrushConfig& config,
            const std::vector<foundation::InkKnot>& knots,const SkMatrix& matrix,
            const RenderCacheOptions& options,const std::shared_ptr<resources::ResourceBudgetManager>& budget,
            RenderCacheWork* work,bool admit) {
        if (!budget || !options.enabled || !options.maxEntries || !matrix.isFinite())return nullptr;
        if (config.algorithmVersion != 1 || config.family != foundation::InkFamily::kRound)
            return nullptr;
        if (budget_ != budget || bytes_ > std::min(options.maxBytes / 4, options.maxEntryBytes) ||
            strokes_.size() > options.maxEntries) clear();
        packedLimit_=std::min(options.roundTextureBytes,options.sharedMaxBytes/4);
        maxStaged_=std::min<std::size_t>(64,options.maxEntries);
        entryLimit_=options.maxEntryBytes;
        budget_ = budget;
        work_ = work;
        limit_ = std::min(options.maxBytes / 4, options.maxEntryBytes);

        auto old = strokes_.find(id);
        if (old != strokes_.end()) {
            auto& item = old->second;
            if (item.matrix_ == matrix && item.config_ == config && item.knots_ == knots)
                return admit || (!item.tiles_.empty() && !item.partial_)
                    ? &item : nullptr;
            packedBytes_ -= item.packedBytes_;
            bytes_ -= item.bytes_;
            strokes_.erase(old);
        }
        if (!admit || strokes_.size() >= options.maxEntries || knots.size() > limit_ / sizeof(foundation::InkKnot))
            return nullptr;
        const auto bytes = sizeof(V1Coverage) + 192 + knots.size() * sizeof(foundation::InkKnot)
            + config.materialResourceId.size() + config.materialResourceSha256.size();
        auto token = reserve(bytes);
        if (!token) return nullptr;
        V1Coverage newItem;
        newItem.owner_ = this;
        newItem.metadata_ = std::move(*token);
        newItem.matrix_ = matrix;
        newItem.config_ = config;
        newItem.knots_ = knots;
        newItem.bytes_ = bytes;
        auto& item = strokes_.emplace(id, std::move(newItem)).first->second;
        bytes_ += bytes;
        return &item;
    }
 private:
    friend class V1Coverage;
    std::optional<resources::ResourceLease> reserve(std::size_t bytes) {
        if (bytes > limit_ || bytes_ > limit_ - bytes) return {};
        // The canonical scratch and composite can already exceed the soft
        // ceiling. Like raster crops, this has a separate optional limit and
        // is charged to the shared hard cap. Never evict to make room for it.
        auto token = budget_->reserve(resources::ResourceClass::kRaster, bytes, true);
        if (!token) return {};
        return resources::ResourceLease(budget_, *token);
    }
    std::size_t bytes_ = 0, limit_ = 0, maxStaged_ = 0;
    std::size_t packedBytes_ = 0, packedLimit_ = 0, entryLimit_ = 0;
    std::shared_ptr<resources::ResourceBudgetManager> budget_;
    RenderCacheWork* work_ = nullptr;
    std::unordered_map<foundation::ObjectId, V1Coverage, foundation::ObjectIdHash> strokes_;
};

// Keep repeated preview joins, but supply only the scalar sampled by the
// round paint. This is a fresh image, never the staging image handed off.
inline sk_sp<SkImage> V1Coverage::previewSample(SkSurface& surface,bool& empty) {
    SkPixmap pix;
    if(!surface.peekPixels(&pix) || pix.colorType()!=kN32_SkColorType)return {};
    const int w=pix.width(),h=pix.height();
    // Inspect the final preview (including duplicate joins), never infer
    // empty support from the deduplicated canonical sample. Keep the same
    // power-of-two normalization and filter guard as remember().
    empty=false;
    static constexpr auto black=[]{
        std::array<std::uint32_t,256> row{};
        row.fill(0xff000000U);
        return row;
    }();
    if (w>int(black.size())) return {};
    int end=h;
    while(end>0 && !std::memcmp(black.data(),pix.addr32(0,end-1),std::size_t(w)*4))--end;
    if(!end){empty=true;return {};}
    int height=h;
    while(height%2==0 && height/2>=end+2)height/=2;
    const auto bytes=std::size_t(w)*height;
    auto token=owner_->budget_->reserve(resources::ResourceClass::kScratch,bytes+256,true);
    if(!token)return {};
    resources::ResourceLease lease(owner_->budget_,*token);
    if(!lease.markGpuUse())return {};
    auto data=SkData::MakeUninitialized(bytes);
    auto* dst=static_cast<std::uint8_t*>(data->writable_data());
    for(int row=0;row<height;++row){
        const auto* src=pix.addr32(0,row);
        for(int x=0;x<w;++x)*dst++=static_cast<std::uint8_t>(src[x]);
    }
    return SkImages::RasterFromData(SkImageInfo::Make(w,height,kGray_8_SkColorType,kOpaque_SkAlphaType),std::move(data),w);
}

// Store up to four equal-size scalar images in independent channels.
// The shader still uses the original matrix, linear clamp and tile clip.
// A spatial atlas changes interpolation even with integer offsets on GLES.
// This is called only for actual draws in the canonical recording context.
inline sk_sp<SkImage> V1Coverage::packed(GrRecordingContext* context,int x,int y,int w,int h,int& lane) {
    if(!owner_->packedLimit_ || !context || w!=256 || h!=256 || staging_)return {};
    auto pos=tiles_.find({x,y,w,h});
    if(pos==tiles_.end() || pos->second.image->width()!=w)return {};
    auto& first=pos->second;
    const bool resident=bool(first.pack);
    if(!resident){
        const int height=first.image->height();
        std::array<Tile*,4> group{};
        int n=0;
        for(auto it=pos;it!=tiles_.end()&&n<4;++it){
            auto& t=it->second;
            if(!t.pack && t.image->width()==w && t.image->height()==height && t.rows)group[n++]=&t;
        }
        // Two inputs would double the scalar payload. Leave short tails
        // on the existing single-channel path.
        if(n<3)return {};
        auto* direct=GrAsDirectContext(context);
        if(!direct)return {};
        const auto bytes=std::size_t(w)*height*4;
        const auto charge=bytes+512;
        if(charge>owner_->entryLimit_ || charge>owner_->packedLimit_ || owner_->packedBytes_>owner_->packedLimit_-charge)return {};
        auto token=owner_->budget_->reserve(resources::ResourceClass::kRaster,charge,true);
        if(!token)return {};
        resources::ResourceLease lease(owner_->budget_,*token);
        // Both allocations coexist during the upload. The manager retires
        // the leases against the submitting epoch, including on failure.
        auto scratch=owner_->budget_->reserve(resources::ResourceClass::kScratch,bytes,true);
        if(!scratch)return {};
        resources::ResourceLease temporary(owner_->budget_,*scratch);
        auto data=SkData::MakeUninitialized(bytes);
        auto* dest=static_cast<std::uint8_t*>(data->writable_data());
        for(int row=0;row<height;++row){
            const std::uint8_t* src[4]{};
            static constexpr std::uint8_t blank[256]{};
            for(int j=0;j<4;++j){
                auto* t=group[j];
                src[j]=t && row>=t->top && std::size_t(row-t->top)*w<t->rows->size()
                    ?t->rows->bytes()+(row-t->top)*w:blank;
            }
            for(int i=0;i<w;++i){
                *dest++=src[0][i];*dest++=src[1][i];*dest++=src[2][i];*dest++=src[3][i];
            }
        }
        auto info=SkImageInfo::Make(w,height,kRGBA_8888_SkColorType,kUnpremul_SkAlphaType);
        auto cpu=SkImages::RasterFromData(info,std::move(data),w*4);
        if(!cpu || !lease.markGpuUse())return {};
        auto texture=SkImages::TextureFromImage(direct,cpu);
        if(!texture || texture->textureSize()>bytes+512)return {};
        auto pack=std::make_shared<Pack>(Pack{std::move(lease),std::move(texture),context});
        if(owner_->work_){
            ++owner_->work_->roundTextureUploads;
            owner_->work_->roundTextureUploadBytes+=bytes;
        }
        packedBytes_+=charge;
        owner_->packedBytes_+=charge;
        for(int j=0;j<n;++j){group[j]->pack=pack;group[j]->lane=j;}
    }
    if(first.pack->context!=context || !first.pack->lease.markGpuUse())return {};
    if(resident && owner_->work_)++owner_->work_->roundTextureHits;
    lane=first.lane;
    return first.pack->image;
}

inline sk_sp<SkImage> V1Coverage::lookup(int x, int y, int w, int h) const {
    const auto it = tiles_.find({x,y,w,h});
    if (it == tiles_.end()) return {};
    (void)it->second.lease.markGpuUse();
    if(owner_->work_)++owner_->work_->roundCoverageHits;
    return it->second.image;
}

inline sk_sp<SkImage> V1Coverage::remember(int x, int y, SkSurface& surface) {
    SkPixmap pixels;
    if (!surface.peekPixels(&pixels) || pixels.colorType() != kN32_SkColorType) return {};
    const int w = pixels.width(), h = pixels.height();
    if(tiles_.contains({x,y,w,h}))return {};
    int top = 0, end = h;
    static constexpr auto black=[] {
        std::array<std::uint32_t,256> p{};
        p.fill(0xff000000U);
        return p;
    }();
    if (w > int(black.size())) return {};
    const auto blank = [&](int row) {
        const auto* p = pixels.addr32(0, row);
        return std::memcmp(p,black.data(),std::size_t(w)*sizeof(*p)) == 0;
    };
    while (top < end && blank(top)) ++top;
    while (end > top && blank(end-1)) --end;
    const auto size = std::size_t(w) * (end-top);
    const auto charge = size + sizeof(Tile) + sizeof(V1CoverageImage) + 512;
    auto lease = owner_->reserve(charge);
    if (!lease) { partial_ = true; return {}; }
    auto data = SkData::MakeUninitialized(size);
    auto* dest = static_cast<std::uint8_t*>(data->writable_data());
    for (int row=top; row<end; ++row) {
        const auto* p = pixels.addr32(0,row);
        for (int i=0; i<w; ++i) *dest++ = static_cast<std::uint8_t>(p[i]);
    }
    // Keep two black rows for bilinear filtering. Halving only even
    // extents preserves the normalized texture coordinate scale exactly.
    // An entirely black tile is constant for all sample positions.
    int uploadHeight=h;
    while (uploadHeight%2==0 && uploadHeight/2>=end+2) uploadHeight/=2;
    auto image = size ? SkImages::DeferredFromGenerator(std::make_unique<V1CoverageImage>(w,uploadHeight,top,data))
                      : SkImages::RasterFromData(SkImageInfo::Make(1,1,kGray_8_SkColorType,kOpaque_SkAlphaType),
                                                 SkData::MakeZeroInitialized(1),1);
    if (!image) return {};
    if(!staging_)(void)lease->markGpuUse();
    tiles_.emplace(std::array{x,y,w,h}, Tile{std::move(*lease), image,charge,std::move(data),top});
    bytes_ += charge;
    owner_->bytes_ += charge;
    if(owner_->work_)++owner_->work_->roundCoverageBuilds;
    return image;
}

} // namespace canvas::render::internal
