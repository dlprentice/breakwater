#include "renderer.hpp"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace {
using bw::require;

struct Owner {
    uint64_t id=0;
    bw::Platform platform;
    bw::Renderer renderer; // Must drop all graphics resources before detaching the context.
};

constexpr uint32_t abi_version=1;
std::atomic<uint64_t> next_id{1};
std::atomic_flag device_claim=ATOMIC_FLAG_INIT;
thread_local std::unique_ptr<Owner> current;
thread_local char diagnostic[2048]{};

uint64_t copy(std::string_view value,uint8_t* out,size_t bytes) {
    size_t count=std::min(bytes,value.size());
    if(!out || !count) return 0;
    std::memcpy(out,value.data(),count);
    return count;
}

std::string text(const uint8_t* bytes,size_t count) {
    if(!count) return {};
    require(bytes && count<=4096 && !std::memchr(bytes,0,count),"invalid path or selector");
    return {reinterpret_cast<const char*>(bytes),count};
}

template<class T> std::span<const T> slice(const T* bytes,size_t count) {
    require(!count || bytes,"expected a non-null slice");
    return {bytes,count};
}

template<class F> int32_t guarded(F&& fn) noexcept {
    diagnostic[0]='\0';
    try {
        fn();
        return 0;
    } catch(const std::exception& error) {
        std::snprintf(diagnostic,sizeof(diagnostic),"%s",error.what());
    } catch(...) {
        std::snprintf(diagnostic,sizeof(diagnostic),"unexpected device failure");
    }
    return 20;
}

template<class F> int32_t call(uint64_t id,F&& fn) noexcept {
    return guarded([&] {
        require(current && current->id==id,"device closed or wrong owner thread");
        fn(*current);
    });
}
}

uint32_t bw_abi() { return abi_version; }
uint64_t bw_message(uint8_t* out,size_t count) { return copy(diagnostic,out,count); }
uint64_t bw_open(uint32_t abi,uint32_t width,uint32_t height,uint32_t flags) {
    auto status=guarded([&] {
        require(abi==abi_version,"native ABI mismatch");
        require(!current,"one live device per owner thread");
        require(width>0 && height>0 && width<=8192 && height<=8192 &&
                uint64_t(width)*height<=16777216,"invalid dimensions");
        require(!(flags&~127u) && (flags&20u)!=20u && (!(flags&8u) || (flags&1u)),"invalid device flags");
        require((flags&96u)!=96u,"choose one edge quality mode");
        const int scale=(flags&32u)?2:1;
        require(uint64_t(width)*height*scale*scale<=16777216,
                "supersampled target exceeds 16 million samples");
        require(!device_claim.test_and_set(),"one live device per process");
        struct Claim {
            bool committed=false;
            ~Claim() { if(!committed) device_claim.clear(); }
        } claim;
        auto candidate=std::make_unique<Owner>();
        candidate->platform.start(int(width),int(height),flags);
        candidate->renderer.start(int(width),int(height),scale,(flags&64u)!=0);
        candidate->id=next_id.fetch_add(1);
        current=std::move(candidate);
        claim.committed=true;
    });
    return !status?current->id:0;
}

uint64_t bw_info(uint64_t id,uint8_t *out,size_t count) {
    uint64_t n=0;
    call(id,[&](auto& owner) { n=copy(owner.platform.description,out,count); });
    return n;
}

int32_t bw_close(uint64_t id) {
    return call(id,[](auto&) { current.reset(); device_claim.clear(); });
}

int32_t bw_clear(uint64_t id) {
    return call(id,[](auto& owner) {
        owner.platform.reset();
        owner.renderer.reset();
    });
}

int32_t bw_seal_assets(uint64_t id) {
    return call(id,[](auto& owner) { owner.renderer.seal_assets(); });
}

int32_t bw_rewind(uint64_t id) {
    return call(id,[](auto& owner) {
        owner.renderer.rewind();
        owner.platform.reset();
    });
}

int32_t bw_glb(uint64_t id,uint64_t asset,const uint8_t* bytes,size_t n,const uint8_t* key,size_t size) {
    return call(id,[&](auto& owner) {
        owner.renderer.replace(asset,bw::load_glb(slice(bytes,n),text(key,size)));
    });
}

int32_t bw_mesh(uint64_t id,uint64_t asset,const BwVertex* vertices,size_t n,const uint32_t* indices,
                size_t count,const BwSurface* material) {
    return call(id,[&](auto& owner) {
        require(material,"expected material");
        owner.renderer.replace(asset,bw::mesh(slice(vertices,n),slice(indices,count),*material));
    });
}

int32_t bw_drop_asset(uint64_t id,uint64_t asset) {
    return call(id,[&](auto& owner) { owner.renderer.drop(asset); });
}

int32_t bw_status(uint64_t id,BwStatus* out) {
    return call(id,[&](auto& owner) {
        require(out,"expected status destination");
        *out=owner.platform.status();
    });
}

int32_t bw_overlay(uint64_t id,const BwOverlay* vertices,size_t n,const uint32_t* indices,size_t count) {
    return call(id,[&](auto& owner) { owner.renderer.overlay(slice(vertices,n),slice(indices,count)); });
}

int32_t bw_ripples(uint64_t id,const BwRipple* items,size_t count) {
    return call(id,[&](auto& owner) {
        require(count<=bw::ripple_limit,"expected at most 16 water rings");
        owner.renderer.ripples(slice(items,count));
    });
}

int32_t bw_particles(uint64_t id,const BwParticle* items,size_t count) {
    return call(id,[&](auto& owner) {
        require(count<=bw::particle_limit,"expected at most 8192 particles");
        owner.renderer.particles(slice(items,count));
    });
}

int32_t bw_lights(uint64_t id,const BwLamp* lights,size_t count) {
    return call(id,[&](auto& owner) {
        require(count<=16,"expected at most 16 lamps");
        owner.renderer.lights(slice(lights,count));
    });
}

int32_t bw_sky_image(uint64_t id,uint32_t width,uint32_t height,const BwVec3* pixels,size_t count) {
    return call(id,[&](auto& owner) {
        owner.renderer.sky_image(width,height,slice(pixels,count),false);
    });
}

int32_t bw_sky_next(uint64_t id,uint32_t width,uint32_t height,const BwVec3* pixels,size_t count) {
    return call(id,[&](auto& owner) {
        owner.renderer.sky_image(width,height,slice(pixels,count),true);
    });
}

int32_t bw_haze(uint64_t id,const BwHaze* haze) {
    return call(id,[&](auto& owner) {
        require(haze,"expected haze settings");
        owner.renderer.haze(*haze);
    });
}

int32_t bw_sky_view(uint64_t id,const BwSkyView* settings) {
    return call(id,[&](auto& owner) {
        require(settings,"expected sky settings");
        owner.renderer.sky_view(*settings);
    });
}

static int32_t draw(uint64_t id,const BwView* view,const BwInstance* items,size_t count,
                    bool reflect,const BwWater* water,const BwWaterCorner* dry=nullptr,size_t corners=0) {
    return call(id,[&](auto& owner) {
        owner.renderer.readback_ready(false);
        require(view,"expected view");
        require(!reflect || water,"expected a water description");
        require(corners<=bw::water_corner_limit,"expected at most 64 water corners");
        auto outlines=slice(dry,corners);
        auto instances=slice(items,count);
        owner.platform.begin_frame();
        try {
            auto buffer=owner.renderer.draw(*view,instances,water,outlines);
            owner.platform.present(buffer);
            owner.renderer.readback_ready(true);
        } catch(...) {
            owner.platform.cancel_frame();
            throw;
        }
    });
}

int32_t bw_draw(uint64_t id,const BwView* view,const BwInstance* items,size_t count) {
    return draw(id,view,items,count,false,nullptr);
}

int32_t bw_draw_water(uint64_t id,const BwView* view,const BwInstance* items,size_t count,const BwWater* water) {
    return draw(id,view,items,count,true,water);
}

int32_t bw_draw_water_masked(uint64_t id,const BwView* view,const BwInstance* items,size_t count,
                             const BwWater* water,const BwWaterCorner* dry,size_t corners) {
    return draw(id,view,items,count,true,water,dry,corners);
}

int32_t bw_capture(uint64_t id,const uint8_t* path,size_t n) {
    return call(id,[&](auto& owner) { owner.renderer.capture(text(path,n)); });
}

int32_t bw_pixels(uint64_t id,uint8_t* bytes,size_t count) {
    return call(id,[&](auto& owner) { owner.renderer.pixels(bytes,count); });
}

int32_t bw_pick(uint64_t id,uint32_t x,uint32_t y,BwHit* result) {
    return call(id,[&](auto& owner) {
        require(result,"expected readback");
        *result=owner.renderer.pick(x,y);
    });
}
int32_t bw_poll(uint64_t id,BwInput* sample) {
    return bw_wait(id,0,sample);
}
int32_t bw_wait(uint64_t id,uint32_t wait_ms,BwInput* sample) {
    return call(id,[&](auto& owner) {
        require(sample,"expected input sample");
        owner.platform.poll(*sample,wait_ms);
    });
}
int32_t bw_queue(uint64_t id,const float* samples,size_t count) {
    return call(id,[&](auto& owner) { owner.platform.queue(slice(samples,count)); });
}
