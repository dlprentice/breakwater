// Direct colour, physical visibility and two-view tests for the particle path.
#include "geometry.hpp"
#include <epoxy/gl.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <vector>

namespace {
using bw::require;
using Pixel=std::array<uint8_t,4>;
using Image=std::vector<Pixel>;
constexpr int w=321,h=181,x=w/2,y=h/2;
constexpr float fov=1.57079633f;

void check(int rc) {
    if(!rc) return;
    uint8_t message[2048]{};
    auto n=bw_message(message,sizeof(message));
    throw std::runtime_error(std::string(reinterpret_cast<char*>(message),n));
}

Image read() {
    Image out(w*h);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,out.data());
    require(glGetError()==GL_NO_ERROR,"image readback");
    return out;
}
Pixel sample(const Image& a,int dx=0,int dy=0) { return a.at((y+dy)*w+x+dx); }
BwHit at(uint64_t d,int dx=0,int dy=0) {
    BwHit p{};
    check(bw_pick(d,x+dx,y-dy,&p));
    return p;
}
bool same(BwHit a,BwHit b) {
    return a.instance==b.instance && a.material==b.material && a.depth==b.depth &&
           a.normal.x==b.normal.x && a.normal.y==b.normal.y && a.normal.z==b.normal.z;
}
// Independent transfer function at the centre, below the bloom threshold.
void expect(Pixel got,double red,double green,double blue,const char* label,int tolerance=3) {
    std::array<double,3> a{red,green,blue};
    for(auto& v:a) {
        v*=.88;
        v=(v*(2.51*v+.03))/(v*(2.43*v+.59)+.14);
    }
    double luma=.2126*a[0]+.7152*a[1]+.0722*a[2];
    for(int i=0;i<3;++i) {
        double v=std::clamp(.94*a[i]+.06*luma,0.,1.);
        double srgb=255.*(v<=.0031308?12.92*v:1.055*std::pow(v,1./2.4)-.055);
        if(std::abs(srgb-got[i])>tolerance) {
            std::cerr<<label<<" channel "<<i<<" wanted "<<srgb<<" got "<<int(got[i])<<"\n";
            throw std::runtime_error(label);
        }
    }
}
BwView view() {
    return {{{0,0,0},{0,0,-1},{0,1,0},fov,.03f,200},
            {0,.6f,-1},{},{},1,0,0,16,0,{},{}};
}
BwParticle puff(float z,BwVec3 color,float alpha,float size=1.f) {
    return {{0,0,z},size,size,0,color,alpha,0,.2f,0,0};
}
void send(uint64_t d,std::initializer_list<BwParticle> a) {
    check(bw_particles(d,a.begin(),a.size()));
}
void geometry(uint64_t d,uint64_t key,bool level=false,float strength=0,float half_width=1) {
    BwVertex points[4]{};
    for(int i=0;i<4;++i) {
        float u=i&1?1.f:-1.f,b=i&2?1.f:-1.f;
        auto p=level ? BwVec3{u*24,0,-24-b*24} : BwVec3{u*half_width,b,0};
        points[i]={p,level?BwVec3{0,1,0}:BwVec3{0,0,1},0,0,{1,0,0},1,{1,1,1},1};
    }
    uint32_t ix[]{0,1,2,2,1,3};
    BwSurface paint{{},1,{strength,strength,strength},1,0,0};
    check(bw_mesh(d,key,points,4,ix,6,&paint));
}
BwInstance item(uint64_t key,float z,float size) {
    return {70+key,key,{{0,0,z},{0,0,0,1},{},size},{1,1,1},1,0};
}
void dark(uint64_t d) {
    BwVec3 black[2]{};
    check(bw_sky_image(d,2,1,black,2));
}

void color(uint64_t d) {
    dark(d);
    auto v=view();
    auto draw=[&]() {
        check(bw_draw(d,&v,nullptr,0));
        return read();
    };
    auto base=draw();
    BwHit old=at(d);
    require(!old.instance && !old.depth,"no sky control");
    auto red=puff(-2,{.4f,0,0},.5f), blue=puff(-3,{0,0,.6f},.5f);
    auto spark=puff(-4,{0,.4f,0},0);
    glEnable(GL_INVALID_ENUM);
    require(bw_particles(d,&red,1)!=0 && same(old,at(d)) && draw()==base,
            "failed initial preparation lost previous frame");
    send(d,{red,blue,spark});
    BwHit miss{};
    require(bw_pick(d,x,y,&miss)!=0,"new batch did not invalidate stale pick");
    auto visible=draw();
    require(same(at(d),old),"particles own depth");
    expect(sample(visible),.4,.1,.3,"sorted smoke and additive");
    send(d,{spark,blue,red});
    require(visible==draw(),"order depends on unsorted submission");
    v.camera.eye={0,0,-6};
    v.camera.target={0,0,0};
    expect(sample(draw()),.2,.4,.6,"reversed camera order");
    v=view();
    require(visible==draw(),"second view changed first view");
    spark.position.z=-1.5f;
    send(d,{red,spark,blue});
    expect(sample(draw()),.4,.4,.3,"spark behind wrong layer");
    blue.position.z=-2;
    send(d,{red,blue});
    expect(sample(draw()),.2,0,.6,"tie order");
    send(d,{blue,red});
    expect(sample(draw()),.4,0,.3,"reverse tie order");
    auto working=draw();
    for(int i=0;i<9;i++) {
        auto p=red;
        auto nan=std::numeric_limits<float>::quiet_NaN();
        if(i==0) p.position.x=nan;
        if(i==1) p.half_height=0;
        if(i==2) p.rotation=nan;
        if(i==3) p.color.y=-.1;
        if(i==4) p.alpha=1.01f;
        if(i==5) p.feather=nan;
        if(i==6) p.softness=-.01f;
        if(i==7) p.turbulence=1.1f;
        if(i==8) p.phase=nan;
        BwParticle bad[]{spark,p};
        require(bw_particles(d,bad,2)!=0 && same(at(d),old) && draw()==working,
                "bad batch replaced working layer");
    }
    require(bw_particles(d,nullptr,1)!=0 && bw_particles(d,&red,8193)!=0,"bad particle span");
    // A rotated ellipse still has the same centre, with its long axis vertical.
    red.half_width=.72f;
    red.half_height=.08f;
    red.rotation=fov;
    send(d,{red});
    auto turn=draw();
    require(sample(turn,0,16)[0]>120 && sample(turn,16,0)[0]<8,"particle turn");
    red.rotation=0;
    red.half_height=.72f;
    red.phase=4.75f;
    red.turbulence=.86f;
    send(d,{red});
    auto texture=draw();
    require(texture==draw(),"phase depends on real time");
    red.phase+=.09f;
    send(d,{red});
    require(texture!=draw(),"phase has no effect");
    v.style=16;
    auto flat=draw();
    send(d,{});
    require(flat==draw(),"albedo contains particles");
    v.style=0;
    require(draw()==base,"residual layer");
    std::cout<<"order, ties, additive, rejected batch, rotation, variation and clear passed\n";
}

void cover(uint64_t d,unsigned mode) {
    geometry(d,1);
    auto v=view();
    auto wall=item(1,-2,1);
    auto draw=[&]() {
        check(bw_draw(d,&v,&wall,1));
        return read();
    };
    for(float distance:{2.f,28.f}) {
        wall.pose.position.z=-distance;
        wall.pose.scale=.45f*distance;
        send(d,{});
        auto plain=draw();
        auto old=at(d);
        require(old.instance==71,"wall control");
        auto back=puff(-distance-.1f,{.8f,.8f,.8f},1,distance*.2f);
        send(d,{back});
        require(plain==draw() && same(old,at(d)),"hidden particle leaked");
        back.softness=.5f;
        back.position.z=.25f-distance;
        send(d,{back});
        expect(sample(draw()),.4,.4,.4,"half metre softness");
        require(same(old,at(d)),"soft particle displaced physical pick");
        back.softness=0;
        send(d,{back});
        expect(sample(draw()),.8,.8,.8,"hard intersection");
        // The ray near 45 degrees travels farther than its axial gap.
        wall.pose.scale=distance*1.5f;
        back.position.x=distance-.25f;
        back.softness=.5f;
        send(d,{back});
        auto off=sample(draw(),90,0);
        require(off[0]>204 && off[0]<224,"off-axis gap ignored ray length");
    }
    // An actual moving occluder across the same pixel. For supersampling,
    // half the covered area remains visible. The nearest pick stays physical.
    auto behind=puff(-1.4f,{.6f,.6f,.6f},1);
    wall=item(1,-.4f,.16f);
    send(d,{behind});
    auto closed=draw();
    require(sample(closed)[0]<4 && at(d).instance==71,"near cover");
    wall.pose.position.x=.16f;
    auto edge=draw();
    if(mode==32) {
        expect(sample(edge),.3,.3,.3,"mixed edge");
        require(at(d).instance==71,"mixed edge physical depth");
    }
    wall.pose.position.x=.26f;
    expect(sample(draw()),.6,.6,.6,"reveal");
    require(at(d).instance==0,"sky changed to particle");
    wall.pose.position.x=0;
    require(closed==draw(),"return to covered view");
    // An opaque HUD vertex colour is composed after all world effects.
    BwOverlay overlay[]{{120,60,{0,1,0},1},{200,60,{0,1,0},1},{160,130,{0,1,0},1}};
    uint32_t ix[]{0,1,2};
    check(bw_overlay(d,overlay,3,ix,3));
    auto ui=sample(draw());
    require(ui[0]==0 && ui[1]==255 && ui[2]==0,"obscured HUD");
    send(d,{});
    require(ui==sample(draw()),"overlay changed with smoke");
    check(bw_overlay(d,nullptr,0,nullptr,0));
    std::cout<<"cover, physical depth, mixed samples, metric softness and overlay passed\n";
}

void water(uint64_t d,unsigned mode) {
    geometry(d,2,true);
    auto v=view();
    v.camera.eye={0,1,0};
    v.camera.target={0,0,-6};
    BwWater flat{72,0,0,0,0,{},0};
    auto sea=item(2,0,1);
    auto wall=item(1,-9,.43f);
    wall.pose.position.y=.5f;
    auto draw=[&](bool covered=false,bool cut=false) {
        BwInstance a[]{sea,wall};
        BwWaterCorner hole[]{{{-2,0,-9},0},{{2,0,-9},0},{{2,0,-4},0},{{-2,0,-4},0}};
        check(bw_draw_water_masked(d,&v,a,covered?2:1,&flat,hole,cut?4:0));
        return read();
    };
    send(d,{});
    auto empty=draw();
    auto hit=at(d);
    require(hit.instance==72,"missing water");
    if(mode==0) {
        // A disc smaller than the filter footprint must not cross
        // the waterline because the rasterizer expanded its support.
        auto point=puff(-6.009f,{48,0,0},0,.010f);
        point.position.y=-.011f;
        send(d,{point});
        auto far_side=sample(draw())[0];
        point.position.z=-5.991f;
        send(d,{point});
        auto near_side=sample(draw())[0];
        auto in_hole=sample(draw(false,true))[0];
        require(in_hole>10 && at(d).instance!=72,"small spark lost in dry opening");
        point.position.z=-6.009f;
        point.position.y=.011f;
        send(d,{point});
        auto above=sample(draw())[0];
        std::cout<<"waterline spark "<<int(far_side)<<" / "<<int(near_side)<<" -> "<<int(above)<<", dry "<<int(in_hole)<<"\n";
        require(far_side==sample(empty)[0] && near_side==sample(empty)[0] && above>10,"small reflected point crossed water");
    }
    auto red=puff(-12,{.9f,0,0},1,.86f);
    red.position.y=1;
    send(d,{red});
    const double f=.022+.978*std::pow(1.-1./std::sqrt(37.),5.);
    auto shown=draw();
    expect(sample(shown),f*.9,0,0,"mirror");
    require(same(hit,at(d)),"reflection got a physical pick");
    auto hidden=draw(true);
    require(sample(hidden)[0]<6 && same(hit,at(d)),"mirror blocker");
    // Both looking through the water and observing a reflected particle
    // must consume the protected foreground distance exactly once.
    BwHaze fog{{},0.f,8.f,0.f,0.f,1};
    check(bw_haze(d,&fog));
    v.fog=.18f;
    expect(sample(draw()),f*.9*std::exp(-.18*(2.*std::sqrt(37.)-8.)),0,0,"reflection haze",6);
    v.fog=0;
    fog.enabled=0;
    check(bw_haze(d,&fog));
    wall.pose.position={0,-.4f,-8.4f};
    wall.pose.scale=.38f;
    auto sunken=puff(-7.8f,{0,.9f,0},1,.246f);
    sunken.position.y=-1.8f/6.f;
    send(d,{sunken});
    auto covered=draw(true);
    expect(sample(covered),0,0,0,"spray below water");
    require(at(d).instance==72,"submerged hit");
    auto dry=draw(true,true);
    expect(sample(dry),0,.9,0,"dry opening",5);
    auto floor=at(d);
    require(floor.instance==71,"missing dry floor");
    require(covered==draw(true),"dry mask stayed active");
    send(d,{});
    expect(sample(draw(true,true)),0,0,0,"stale dry spray");
    require(same(floor,at(d)) && draw()==empty,"changing batch changed floor");
    send(d,{red});
    require(draw()==shown,"second mirrored view");
    check(bw_seal_assets(d));
    check(bw_rewind(d));
    require(draw()==empty,"rewind retained particles");
    send(d,{red});
    require(draw()==shown,"after rewind");
    send(d,{});
    check(bw_draw(d,&v,nullptr,0));
    auto clean=read();
    send(d,{red});
    check(bw_draw(d,&v,nullptr,0));
    require(read()!=clean,"no visible reset witness");
    check(bw_clear(d));
    dark(d);
    check(bw_draw(d,&v,nullptr,0));
    require(read()==clean,"reset retained particles");
    std::cout<<"reflection, blocker, haze, dry opening, reflood, second view, rewind and reset passed\n";
}

// Move a narrow strip of metal close to the lens across a moving target
// during a zoom. The dust covers the target but never the strip. Verify
// pre-filter colour numerically only when the optional edge pass is off.
void crossing(uint64_t d,unsigned mode) {
    check(bw_clear(d)); // Also exercise the gradient path without sky or haze.
    geometry(d,4,false,.12f,.0175f);
    geometry(d,5,false,.3f);
    auto post=item(4,-.4f,.4f);
    auto target=item(5,-4,.37f);
    auto dust=puff(-3,{.21f,.045f,.014f},1.f,1.5f);
    dust.softness=.2f;
    auto v=view();
    int blocked=0,behind=0,open=0;
    for(int i=0;i<17;++i) {
        float pos=(i-8)/8.f;
        v.camera.vertical_fov=1.04f-.49f*(1.f-pos*pos);
        post.pose.position.x=.123f*pos;
        target.pose.position.x=-.54f*pos;
        BwInstance a[]{post,target};
        auto draw=[&]() {
            check(bw_draw(d,&v,a,2));
            return read();
        };
        send(d,{});
        auto base=draw();
        auto hit=at(d);
        // Keep the post under an independent screen-space probe.
        int px=std::lround(.5f*h*post.pose.position.x/(.4f*std::tan(.5f*v.camera.vertical_fov)));
        auto edge=at(d,px);
        require(edge.instance==74,"lost narrow occluder");
        send(d,{dust});
        auto shown=draw();
        require(same(hit,at(d)) && same(edge,at(d,px)),"dust changed picks");
        if(mode!=64) {
            require(sample(shown,px)==sample(base,px),"leak through moving strip");
            if(mode==0) {
                double scale=.5*h/(.4*std::tan(.5*v.camera.vertical_fov));
                for(int dx=-75;dx<=75;++dx)
                    if(std::abs(dx-post.pose.position.x*scale)<.007*scale-.01)
                        for(int dy=-26;dy<=26;++dy)
                            require(sample(shown,dx,dy)==sample(base,dx,dy),"narrow edge leak");
            }
        }
        if(hit.instance==74) ++blocked;
        else {
            expect(sample(shown),.21,.045,.014,"dust cover",5);
            if(hit.instance==75) ++behind;
            else if(hit.instance==0) ++open;
        }
        send(d,{});
        require(base==draw() && same(hit,at(d)),"failed moving reveal");
    }
    require(blocked>0 && behind>=4 && open>=2,"missing transition");
    check(bw_clear(d));
    dark(d);
    std::cout<<"17 lens and occluder poses passed, strip/target/sky "<<blocked<<"/"<<behind<<"/"<<open<<"\n";
}

void glow(uint64_t d) {
    geometry(d,3,false,44);
    auto v=view();
    auto lamp=item(3,-2.5f,.25f);
    auto draw=[&](bool on) {
        check(bw_draw(d,&v,&lamp,on?1:0));
        return read();
    };
    auto base=draw(false);
    auto lit=draw(true);
    auto far=puff(-1,{1,1,1},1);
    far.position.x=100;
    send(d,{far});
    auto offscreen=draw(true);
    int most=0,different=0;
    for(size_t i=0;i<lit.size();++i) {
        int delta=std::abs(int(lit[i][0])-int(offscreen[i][0]));
        most=std::max(most,delta);
        if(delta) ++different;
    }
    std::cout<<"offscreen lamp changed "<<different<<" peak "<<most<<"\n";
    require(offscreen==lit,"hidden particles changed lamp bloom");
    auto cover=puff(-1.5f,{},1,.31f);
    cover.feather=.1f;
    send(d,{cover});
    auto hidden=draw(true);
    require(sample(lit,21)[0]>sample(base,21)[0]+15,"no lamp halo control");
    require(sample(hidden)[0]<3 && sample(hidden,21)[0]<3,"covered bright lamp left bloom");
    auto glint=puff(-2.5f,{44,44,44},0,.25f);
    send(d,{glint});
    require(sample(draw(false),21)[0]>sample(base,21)[0]+10,"missing additive halo");
    send(d,{cover,glint});
    require(sample(draw(false),21)[0]<3,"covered glint left bloom");
    send(d,{});
    require(draw(true)==lit,"empty layer changed bloom");
    std::cout<<"lamp and glint halos passed\n";
}

void subpixel(uint64_t d) {
    auto v=view();
    float step=4.f/h;
    auto p=puff(-2,{.48f,.48f,.48f},0,.5f*step);
    auto image=[&](float feather,float alpha,float turbulence) {
        p.feather=feather;
        p.alpha=alpha;
        p.turbulence=turbulence;
        send(d,{p});
        check(bw_draw(d,&v,nullptr,0));
        return read();
    };
    auto match=[&](const Image& a,const Image& b) {
        int peak=0;
        for(int j=-3;j<=3;++j) for(int i=-3;i<=3;++i) {
            int x0=sample(a,i,j)[0],x1=sample(b,i,j)[0];
            peak=std::max(peak,x0);
            require(std::abs(x0-x1)<=2,"brightness jump during a fade");
        }
        require(peak>22,"subpixel spark vanished");
    };
    p.position.x=-.467f*step;
    p.position.y=.42f*step;
    match(image(.74999f,0,0),image(.75f,0,0));
    auto normal=image(.97f,0,0);
    match(normal,image(.97f,1e-5f,0));
    match(normal,image(.97f,0,1e-5f));
    auto tiny=image(0,0,0);
    require(sample(tiny)[0]>20,"hard point vanished");
    std::cout<<"subpixel opacity, turbulence and feather transitions passed\n";
}
}

int main(int argc,char** argv) {
    bool cpu=argc==2 && std::string_view(argv[1])=="--software";
    for(auto mode:{0u,32u,64u}) {
        auto d=bw_open(1,w,h,(cpu?16u:4u)|mode);
        try {
            check(!d);
            std::cout<<"grid mode "<<mode<<"\n";
            color(d);
            cover(d,mode);
            water(d,mode);
            crossing(d,mode);
            glow(d);
            subpixel(d);
            check(bw_close(d));
        } catch(const std::exception& e) {
            std::cerr<<e.what()<<" mode "<<mode<<"\n";
            if(d) bw_close(d);
            return 1;
        }
    }
}
