// A sky is a direction field. It never supplies scene depth, IDs or shadows.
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
using Pixel=std::array<unsigned char,4>;
using Image=std::vector<Pixel>;
constexpr int width=209,height=135,mw=256,mh=128;
constexpr float pi=3.14159265359f;

void check(int code) {
    if(!code) return;
    uint8_t text[2048]{};
    auto n=bw_message(text,sizeof(text));
    throw std::runtime_error(std::string(reinterpret_cast<char*>(text),n));
}

Image image() {
    Image out(width*height);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,out.data());
    require(glGetError()==GL_NO_ERROR,"readback failed");
    return out;
}
Pixel centre(const Image& p) { return p.at((width*height)/2); }
void similar(Pixel got,Pixel expected,const char* what,int margin=2) {
    for(int i=0;i<3;++i) if(std::abs(int(got[i])-expected[i])>margin) {
        std::cerr<<what<<" channel "<<i<<" got "<<int(got[i])<<" expected "<<int(expected[i])<<"\n";
        throw std::runtime_error(what);
    }
}
void channels(Pixel v,int mask) {
    // The display shoulder includes 6% luminance, including on pure green.
    double c=mask==7 ? 11.*.88:.88;
    double mapped=(c*(2.51*c+.03))/(c*(2.43*c+.59)+.14);
    double y=((mask&1)?.2126:0.)+((mask&2)?.7152:0.)+((mask&4)?.0722:0.);
    for(int i=0;i<3;++i) {
        double t=std::clamp(mapped*((mask & (1<<i) ? .94:0.)+.06*y),0.,1.);
        double s=t<.0031308 ? 12.92*t:1.055*std::pow(t,1./2.4)-.055;
        if(std::abs(s*255.-v[i])>2.0) {
            std::cerr<<"mask "<<mask<<" channel "<<i<<" expected "<<s*255.<<" got "<<int(v[i])<<"\n";
            throw std::runtime_error("unexpected sky colour");
        }
    }
}
std::vector<BwVec3> chart() {
    std::vector<BwVec3> pixels;
    for(int row=0;row<mh;++row) for(int x=0;x<mw;++x) {
        BwVec3 colour{};
        if(row<mh/6) colour={1,0,1};
        else if(row>=mh-mh/6) colour={0,1,1};
        else if(x<mw/8 || x>=7*mw/8) colour={0,0,1};
        else if(x<3*mw/8) colour={1,1,0};
        else if(x<5*mw/8) colour={1,0,0};
        else colour={0,1,0};
        pixels.push_back(colour);
    }
    return pixels;
}
BwHit pick(uint64_t d) {
    BwHit hit{};
    check(bw_pick(d,width/2,height/2,&hit));
    return hit;
}
bool same(BwHit a,BwHit b) {
    return a.instance==b.instance && a.depth==b.depth && a.material==b.material &&
           a.normal.x==b.normal.x && a.normal.y==b.normal.y && a.normal.z==b.normal.z;
}
void quad(uint64_t d,bool horizontal,bool black=false) {
    BwVertex vertices[4]{};
    for(int i=0;i<4;++i) {
        float x=i&1 ? 1.f:-1.f, y=i&2 ? 1.f:-1.f;
        auto p=horizontal ? BwVec3{14*x,0,-14-14*y}:BwVec3{x,y,-3};
        auto n=horizontal ? BwVec3{0,1,0}:BwVec3{0,0,1};
        vertices[i]={p,n,0,0,{1,0,0},1,{1,1,1},1};
    }
    uint32_t ix[]={0,1,2,2,1,3};
    BwSurface s{{.83f,.83f,.83f},.086f,{},1,0,0};
    if(black) { s.color={}; s.roughness=1.f; }
    check(bw_mesh(d,horizontal?2:1,vertices,4,ix,6,&s));
}
void test(uint64_t d) {
    BwView v{{{0,0,0},{0,0,-1},{0,1,0},.87f,.025f,45.f},
             {0,0,-1},{},{.032f,.07f,.14f},1,0,0,12,0,{},{}};
    BwSkyView default_view{0,1,1,0};
    const auto forward=v.camera;
    auto draw=[&]() {
        check(bw_draw(d,&v,nullptr,0));
        return image();
    };
    auto orient=[&](float yaw,float gain=1.f,float disc=1.f,float mix=0.f) {
        BwSkyView options{yaw,gain,disc,mix};
        check(bw_sky_view(d,&options));
    };
    v.sunlight={1,1,1};
    auto ordinary_sun=draw();
    v.sunlight={};
    auto none=draw();
    require(bw_sky_view(d,&default_view)!=0,"sky settings without an image");
    auto pixels=chart();
    auto upload=[&] { check(bw_sky_image(d,mw,mh,pixels.data(),pixels.size())); };
    auto alternate=[&] { check(bw_sky_next(d,mw,mh,pixels.data(),pixels.size())); };
    require(bw_sky_next(d,mw,mh,pixels.data(),pixels.size())!=0,"secondary without a primary");
    upload();
    BwHit stale{};
    require(bw_pick(d,0,0,&stale)!=0,"stale pick after upload");
    auto front=draw();
    channels(centre(front),1);
    require(pick(d).instance==0 && pick(d).depth==0,"sky wrote depth");
    v.fog=3.f;
    require(draw()==front,"fog obscures sky");
    v.fog=0;
    for(auto [look,bits]:std::array<std::pair<BwVec3,int>,5>{{
        {{1,0,0},2},{{-1,0,0},3},{{0,0,1},4},{{0,1,0},5},{{0,-1,0},6}}}) {
        v.camera.target=look;
        v.camera.up=look.y==0 ? BwVec3{0,1,0}:BwVec3{0,0,1};
        auto pixels2=draw();
        channels(centre(pixels2),bits);
        if(bits==4) {
            for(int x=-5;x<=5;x++) channels(pixels2.at((width*height)/2+x),4);
        }
    }
    v.camera=forward;
    orient(2*pi);
    similar(centre(draw()),centre(front),"chart rotation wrap");
    orient(pi*.5f);
    require(bw_pick(d,0,0,&stale)!=0,"stale pick after rotation");
    channels(centre(draw()),2);
    v.camera.target={-1,0,0};
    channels(centre(draw()),1);
    v.camera=forward;
    orient(0,.0f,0);
    channels(centre(draw()),0);
    v.sunlight={1,1,1};
    channels(centre(draw()),0);
    orient(0,0,1);
    channels(centre(draw()),7);
    v.sunlight={.032f,.032f,.032f};
    orient(0,0,.5f);
    auto dim=centre(draw());
    require(dim[0]>40 && dim[0]<220,"fractional disc test saturated");
    orient(0,0,1);
    v.sunlight={.016f,.016f,.016f};
    similar(centre(draw()),dim,"fractional disc");
    v.sunlight={};
    orient(0);
    require(draw()==front,"settings did not restore");
    // Wrap must interpolate the final and first columns, even when their colours differ.
    // The polar row can contain a discontinuity. Facing straight up or down must be
    // independent of yaw and inherit the row mean instead of an arbitrary meridian.
    auto solid=[&](BwVec3 c) {
        std::fill(pixels.begin(),pixels.end(),c);
        upload();
    };
    solid({.5f,0,.5f});
    auto midpoint=centre(draw());
    for(int y=0;y<mh;++y) for(int x=0;x<mw;++x)
        pixels[y*mw+x]=(x<mw/2) ? BwVec3{1,0,0} : BwVec3{0,0,1};
    upload();
    v.camera.target={0,0,1};
    similar(centre(draw()),midpoint,"seam interpolation");
    for(float s:{1.f,-1.f}) for(float angle:{0.f,.41f,pi,1.5f*pi,2*pi}) {
        v.camera.up={0,0,1};
        orient(angle);
        for(float tilt:{0.f,.0003f,-.0003f}) {
            v.camera.target={tilt,s,0};
            similar(centre(draw()),midpoint,"pole rotation",4);
        }
    }
    v.camera=forward;
    solid({4,0,0});
    orient(2*pi,.25f);
    similar(centre(draw()),centre(front),"HDR energy");
    solid({1,0,0});
    auto only=draw();
    BwSkyView blend{0,1,0,.5f};
    require(bw_sky_view(d,&blend)!=0,"mix without second panorama");
    std::fill(pixels.begin(),pixels.end(),BwVec3{0,0,1});
    require(bw_sky_next(d,mw/2,mh/2,pixels.data(),pixels.size()/4)!=0,"second size mismatch");
    alternate();
    require(bw_pick(d,0,0,&stale)!=0,"stale after second image");
    require(draw()==only,"installing a second map changed the first image");
    orient(0,1,0,.5f);
    similar(centre(draw()),midpoint,"linear blend");
    orient(0,1,0,1);
    channels(centre(draw()),4);
    check(bw_sky_next(d,0,0,nullptr,0));
    require(bw_sky_view(d,&blend)!=0 && draw()==only,"second map not cleared");
    pixels=chart();
    upload();
    require(draw()==front,"chart restore");
    // Rejected updates leave the last successful panorama and frame usable.
    require(bw_sky_image(d,mw,mh,pixels.data(),2)!=0 &&
            bw_sky_image(d,mw,mh,nullptr,pixels.size())!=0 &&
            bw_sky_image(d,32,32,pixels.data(),1024)!=0 &&
            bw_sky_image(d,8192,4096,nullptr,0)!=0,"bad sky extent accepted");
    for(float bad:{-.5f,60001.f,std::numeric_limits<float>::quiet_NaN()}) {
        const auto previous=pixels.back();
        pixels.back().y=bad;
        require(bw_sky_image(d,mw,mh,pixels.data(),pixels.size())!=0,"bad radiance accepted");
        pixels.back()=previous;
    }
    BwSkyView wrong{0,1,2,0};
    require(bw_sky_view(d,&wrong)!=0 && bw_sky_view(d,nullptr)!=0,"bad sky view accepted");
    auto nan=std::numeric_limits<float>::quiet_NaN();
    for(auto bad:std::array<BwSkyView,9>{{{nan,1,0,0},{0,nan,0,0},{0,1,0,nan},{0,1,nan,0},{0,1,-.1f,0},
                        {0,1,0,-.1f},{0,65,0,0},{0,-1,0,0},{1001,1,0,0}}})
        require(bw_sky_view(d,&bad)!=0,"bad view parameter");
    std::fill(pixels.begin(),pixels.end(),BwVec3{0,1,0});
    glEnable(GL_INVALID_ENUM);
    require(bw_sky_image(d,mw,mh,pixels.data(),pixels.size())!=0,"injected upload error ignored");
    require(!pick(d).instance && draw()==front,"failed upload changed the frame");
    quad(d,false);
    quad(d,true);
    BwInstance plate{77,1,{{},{0,0,0,1},{},1},{1,1,1},1,0};
    auto opaque=[&]() {
        check(bw_draw(d,&v,&plate,1));
        return image();
    };
    check(bw_sky_image(d,0,0,nullptr,0));
    opaque();
    auto default_plate=pick(d);
    pixels=chart();
    upload();
    auto steel=centre(opaque());
    require(steel[2]>steel[0]+95,"missing environment reflection");
    auto old=pick(d);
    orient(pi);
    steel=centre(opaque());
    require(steel[0]>steel[2]+95,"reflection did not rotate");
    require(old.instance==77 && same(old,pick(d)) && same(default_plate,old),"sky changed plate pick");
    std::fill(pixels.begin(),pixels.end(),BwVec3{0,1,0});
    alternate();
    orient(0,1,1,.5f);
    opaque();
    require(same(pick(d),old),"blend changed plate pick");
    v.style=16;
    auto albedo=opaque();
    orient(0);
    require(opaque()==albedo,"environment reached albedo view");
    v.style=0;
    BwInstance sea{78,2,{{},{0,0,0,1},{},1},{1,1,1},1,0};
    BwWater water{78,0,0,0,0,{.001f,.001f,.001f},0};
    auto wet=[&]() {
        check(bw_draw_water(d,&v,&sea,1,&water));
        return image();
    };
    v.camera.eye={0,1,0};
    v.camera.target={0,0,-6};
    check(bw_sky_image(d,0,0,nullptr,0));
    wet();
    auto default_surface=pick(d);
    pixels=chart();
    upload();
    auto red=centre(wet());
    auto surface=pick(d);
    orient(pi);
    auto blue=centre(wet());
    require(red[0]>red[2]+70 && blue[2]>blue[0]+70,"water direction was stale");
    require(surface.instance==78 && same(pick(d),surface) && same(default_surface,surface),"sky changed water pick");
    // With disc enabled a reflected solar highlight should be visible on
    // bare water. A real plate in the reflected ray removes the sky and glint.
    v.sun_direction={0,1,-6};
    v.sunlight={.7f,.7f,.7f};
    orient(0,1,0);
    auto no_glint=centre(wet());
    orient(0);
    auto glint=centre(wet());
    require(glint[1]>no_glint[1]+75,"missing solar glint");
    water.body={};
    orient(0,0,.5f);
    v.sunlight={.126f,.126f,.126f};
    auto half_glint=centre(wet());
    require(half_glint[0]>35 && half_glint[0]<220,"fractional glint test saturated");
    orient(0,0,1);
    v.sunlight={.063f,.063f,.063f};
    similar(centre(wet()),half_glint,"fractional glint");
    orient(0);
    v.sunlight={.7f,.7f,.7f};
    plate.pose.position={0,.84f,-8.f};
    auto behind=[&]() {
        BwInstance items[2]{sea,plate};
        check(bw_draw_water(d,&v,items,2,&water));
        auto shown=centre(image()); // pick switches readback to the full-resolution G-buffer
        auto physical=pick(d);
        require(same(physical,surface),"virtual pick");
        return shown;
    };
    auto covered=behind();
    require(covered[2]>covered[0]+50,"missing plate in mirror");
    orient(0,1,0);
    similar(behind(),covered,"sun visible through reflection blocker",4);
    v.sunlight={};
    orient(0,1,0);
    std::fill(pixels.begin(),pixels.end(),BwVec3{0,1,0});
    alternate();
    orient(0,1,0,1);
    auto green=centre(wet());
    require(green[1]>green[0]+70 && green[1]>green[2]+70,"blend did not reach mirror");
    auto green_plate=behind();
    require(green_plate[1]>green_plate[0]+50 && green_plate[1]>green_plate[2]+50,
            "second map missing on reflected steel");
    orient(0,1,0,.5f);
    auto mixed_plate=behind();
    // Reject a real replacement attempt. Preserve both maps, yaw and blend.
    std::fill(pixels.begin(),pixels.end(),BwVec3{1,1,1});
    glEnable(GL_INVALID_ENUM);
    require(bw_sky_next(d,mw,mh,pixels.data(),pixels.size())!=0,"second upload error ignored");
    require(pick(d).instance==78 && behind()==mixed_plate,"failed second upload changed reflection");
    v.camera=forward;
    orient(pi,1,0,.5f);
    auto sealed=draw();
    require(centre(sealed)[1]>130 && centre(sealed)[2]>130,"unexpected sealed colour");
    check(bw_seal_assets(d));
    check(bw_sky_image(d,0,0,nullptr,0));
    require(none==draw(),"sky clear changed ordinary scene");
    v.sun_direction={0,0,-1};
    v.sunlight={1,1,1};
    require(ordinary_sun==draw(),"sky clear left solar disc disabled");
    v.sunlight={};
    std::fill(pixels.begin(),pixels.end(),BwVec3{0,1,0});
    upload();
    channels(centre(draw()),2);
    require(bw_sky_view(d,&blend)!=0,"replacement retained prior second sky");
    check(bw_rewind(d));
    require(sealed==draw(),"rewind lost sky");
    check(bw_clear(d));
    require(none==draw(),"reset retained sky");
    check(bw_seal_assets(d));
    upload();
    check(bw_rewind(d));
    require(none==draw(),"late sky survived empty seal");
    std::cout<<"sky directions, seam, reflections, cover, rejection, rewind and reset passed\n";
}

Pixel neutral(double value) {
    const double c=.88*value;
    const double t=std::clamp(c*(2.51*c+.03)/(c*(2.43*c+.59)+.14),0.,1.);
    const double s=t<.0031308 ? 12.92*t:1.055*std::pow(t,1./2.4)-.055;
    auto k=static_cast<unsigned char>(std::lround(255.*s));
    return {k,k,k,255};
}
// Numerical midpoint quadrature for a straight segment, independent of
// the analytic height integral and its small-slope approximation in GLSL.
Pixel mist(double y,double density,const BwHaze& profile,double length=0.) {
    if(length==0.) length=std::hypot(y,3.);
    const double span=std::max(0.,length-profile.start_distance);
    double sum=0.;
    for(int i=0;i<4096;++i) {
        double h=y*span*(i+.5)/(4096.*length);
        sum+=std::exp(-profile.falloff*std::max(0.,h-profile.base_height));
    }
    return neutral(profile.color.x*(1.-std::exp(-density*span*sum/4096.)));
}

void atmosphere(uint64_t d,bool raw) {
    check(bw_clear(d));
    quad(d,false,true);
    quad(d,true);
    BwView v{{{0,0,0},{0,0,-3},{0,1,0},.87f,.025f,45.f},
             {0,0,-1},{},{.032f,.07f,.14f},1,0,.24f,12,0,{},{}};
    const auto front=v.camera;
    BwInstance wall{77,1,{{},{0,0,0,1},{},1},{1,1,1},1,0};
    BwInstance sea{78,2,{{},{0,0,0,1},{},1},{1,1,1},1,0};
    BwWater water{78,0,0,0,0,{.001f,.001f,.001f},0};
    auto direct=[&]() {
        check(bw_draw(d,&v,&wall,1));
        auto c=centre(image());
        require(pick(d).instance==77,"wall missing");
        return c;
    };
    BwHaze profile{{.63f,.63f,.63f},0.f,0.f,0.f,.25f,1};
    for(float y:{0.f,.005f,2.f,-3.f,7.f}) {
        v.camera.eye.y=y;
        for(float base:{-1.f,0.f,1.f}) for(float start:{0.f,1.25f,12.f}) {
            profile.base_height=base;
            profile.start_distance=start;
            check(bw_haze(d,&profile));
            similar(direct(),mist(y,v.fog,profile),"integrated haze",3);
        }
    }
    // At constant height, choose extinction for 94% attenuation at 889 m.
    // A near marker stays clear while two far ones must remain distinct.
    v.camera=front;
    v.camera.far_z=1200.f;
    profile.start_distance=14.f;
    profile.base_height=0.f;
    v.fog=-std::log(.06f)/875.f;
    check(bw_haze(d,&profile));
    int earlier=0;
    for(float distance:{12.f,105.f,184.f,889.f}) {
        wall.pose.scale=distance/3.f;
        auto observed=direct();
        similar(observed,mist(0,v.fog,profile,distance),"distance marker",3);
        if(distance>12.f) require(observed[0]>earlier+10,"compressed haze markers");
        earlier=observed[0];
    }
    wall.pose.scale=1;
    v.fog=.24f;
    v.camera=front;
    profile.base_height=0.f;
    profile.start_distance=2.f;
    profile.falloff=0.f;
    check(bw_haze(d,&profile));
    auto retained=direct();
    similar(retained,mist(0,v.fog,profile),"constant density");
    auto old=pick(d);
    auto nan=std::numeric_limits<float>::quiet_NaN();
    for(int i=0;i<6;++i) {
        auto wrong=profile;
        if(i==0) wrong.start_distance=-1;
        if(i==1) wrong.falloff=nan;
        if(i==2) wrong.color.z=-.001f;
        if(i==3) wrong.sun_glow=nan;
        if(i==4) wrong.enabled=2;
        if(i==5) wrong.base_height=nan;
        require(bw_haze(d,&wrong)!=0 && same(pick(d),old) && direct()==retained,"bad haze accepted");
    }
    require(bw_haze(d,nullptr)!=0,"null haze");
    profile.sun_glow=.25f;
    profile.color={};
    v.sunlight={1,1,1};
    check(bw_haze(d,&profile));
    auto sunward=direct();
    v.sun_direction={1,0,0};
    auto away=direct();
    require(sunward[0]>away[0]+40,"directional scatter ignored");
    v.sunlight={};
    v.sun_direction={0,0,-1};
    profile.sun_glow=0.f;
    profile.color={.63f,.63f,.63f};
    check(bw_haze(d,&profile));
    check(bw_seal_assets(d));
    profile.enabled=0;
    check(bw_haze(d,&profile));
    BwHit hit{};
    require(bw_pick(d,0,0,&hit)!=0 && direct()!=retained,"clearing haze was stale");
    check(bw_rewind(d));
    require(direct()==retained,"haze changed across rewind");
    check(bw_haze(d,&profile));
    // A bright cloud should be visible over the water and in open water
    // reflections. The same pattern must not be projected on opaque walls,
    // either in the main view or along the reflected path.
    for(unsigned custom:{0u,1u}) {
        profile.enabled=custom;
        profile.falloff=.25f;
        check(bw_haze(d,&profile));
        Pixel covered[2],bare[2],surface[2],mirror[2];
        for(int i=0;i<2;++i) {
            auto pixels=chart();
            if(i) for(auto& x:pixels) std::swap(x.x,x.z);
            check(bw_sky_image(d,mw,mh,pixels.data(),pixels.size()));
            v.camera=front;
            wall.pose.position={};
            v.fog=.17f;
            covered[i]=direct();
            check(bw_draw(d,&v,nullptr,0));
            bare[i]=centre(image());
            v.camera.eye={0,1,0};
            v.camera.target={0,0,-6};
            v.fog=.084f;
            check(bw_draw_water(d,&v,&sea,1,&water));
            surface[i]=centre(image());
            wall.pose.position={0,.84f,-8.f};
            BwInstance objects[]{sea,wall};
            check(bw_draw_water(d,&v,objects,2,&water));
            mirror[i]=centre(image());
            require(pick(d).instance==78,"mirror test hit the wrong surface");
        }
        require(bare[0][0]>bare[1][0]+90 && surface[0][0]>surface[1][0]+35,
                "empty sky did not change with source");
        require(covered[0]==covered[1],"cloud pattern passed through wall");
        require(mirror[0]==mirror[1],"cloud pattern passed through reflected wall");
    }
    // The receiver lies beyond the prescribed clear near zone, but the
    // water does not. Its reflection can gain light only along the second leg.
    BwInstance objects[]{sea,wall};
    water.body={};
    v.fog=.22f;
    profile.falloff=0.f;
    auto f=.022+.978*std::pow(1.-1./std::sqrt(37.),5.);
    auto path=11.*std::sqrt(37.)/6.;
    for(float cutoff:{7.5f,9.4f,12.f}) {
        profile.start_distance=cutoff;
        check(bw_haze(d,&profile));
        check(bw_draw_water(d,&v,objects,2,&water));
        auto expected=profile;
        expected.color.x*=f;
        similar(centre(image()),mist(0,v.fog,expected,path),"air after the water",4);
    }
    // For this flat wall the undisplaced ray always hits z=-11, so we
    // know the projection distance from the central water point z=-6.
    // Trace a displaced ray against the plane using its picked normal.
    // The short interval between axial and true length should admit fog
    // only under the actual slanted path. Avoid edge filtering and SSAA.
    if(raw) {
        const auto wide_wall=BwInstance{77,1,{{0,3,13},{0,0,0,1},{},8},{1,1,1},1,0};
        BwInstance sloped[]{sea,wide_wall};
        water.slope=.36f;
        water.speed=1;
        v.fog=.72f;
        profile.falloff=0;
        profile.color={1,1,1};
        profile.start_distance=22;
        check(bw_haze(d,&profile));
        int tested=0;
        int sprite_tests=0;
        const double leg=std::sqrt(37.);
        for(int i=0;i<160 && (tested<4 || sprite_tests<4);++i) {
            v.time_seconds=.067f*i;
            check(bw_draw_water(d,&v,sloped,2,&water));
            auto dark=centre(image());
            auto hit=pick(d);
            require(hit.instance==78,"sloped ray did not see water");
            auto n=hit.normal;
            double bounce=2.*(n.y+6.*n.z)/(n.x*n.x+n.y*n.y+n.z*n.z);
            double x=5./6.*(bounce*n.x);
            double y=1.+5./6.*(bounce*n.y-1.);
            double z=-6.+5./6.*(bounce*n.z-6.);
            if(z>-8.) continue;
            x*=-11./z;
            y=y*(-11./z)-1.;
            double actual=std::sqrt(25.+x*x+y*y);
            double axial=(30.+y)/leg;
            if(std::abs(x)>5. || y<.8 || y>3.8 || actual-axial<.32 || dark[0]>5) continue;
            profile.start_distance=float(leg+.5*(axial+actual));
            check(bw_haze(d,&profile));
            check(bw_draw_water(d,&v,sloped,2,&water));
            auto lit=centre(image());
            auto expected=profile;
            double cosine=(n.y+6.*n.z)/(leg*std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z));
            expected.color.x=float(.022+.978*std::pow(1.-std::clamp(cosine,0.,1.),5.));
            auto target=mist(0,v.fog,expected,leg+actual);
            require(target[0]>18,"weak sloped haze control");
            similar(lit,target,"sloped haze segment",6);
            ++tested;
            // A black puff in front of the wall. A slanted reflection
            // travels farther than the direct path from the reflected eye.
            // Place the haze onset between the two. Retain the wall so
            // its depth continues to control the displacement.
            const double px=.94*x,py=.94*(y+1.)-1.,pz=-.94*11.;
            const double straight=std::hypot(px,py+1.,pz);
            const double displaced=leg+std::hypot(px,py,pz+6.);
            if(displaced-straight>=.20 && sprite_tests<4) {
                profile.color={3,3,3};
                expected.color.x*=3.f;
                profile.start_distance=.5*(displaced+straight);
                expected.start_distance=profile.start_distance;
                auto proof=mist(0,v.fog,expected,displaced);
                if(proof[0]>15) {
                    check(bw_haze(d,&profile));
                    BwParticle sprite{{float(px),float(py),float(pz)},.46f,.46f,0,{1,1,1},1,0,.06f,0,0};
                    check(bw_particles(d,&sprite,1));
                    float density=v.fog;
                    v.fog=0;
                    check(bw_draw_water(d,&v,sloped,2,&water));
                    auto bright=centre(image());
                    require(bright[0]>proof[0]+12,"no smoke witness over the mirror");
                    v.fog=density;
                    sprite.color={};
                    check(bw_particles(d,&sprite,1));
                    check(bw_draw_water(d,&v,sloped,2,&water));
                    auto observed=centre(image());
                    std::cout<<"smoke "<<i<<" path "<<straight<<" -> "<<displaced<<" colour "
                             <<int(observed[0])<<" expected "<<int(proof[0])<<"\n";
                    similar(observed,proof,"sloped smoke haze",6);
                    // A white additive spark behind dark haze isolates
                    // transmission from the scattered light above.
                    profile.color={};
                    check(bw_haze(d,&profile));
                    sprite.color={1,1,1};
                    sprite.alpha=0;
                    check(bw_particles(d,&sprite,1));
                    v.fog=3.2f;
                    check(bw_draw_water(d,&v,sloped,2,&water));
                    auto spark=centre(image());
                    auto trans=neutral(expected.color.x/3.*std::exp(-v.fog*(displaced-profile.start_distance)));
                    require(bright[0]>trans[0]+10,"weak reflected spark control");
                    similar(spark,trans,"sloped spark transmission",6);
                    v.fog=density;
                    ++sprite_tests;
                    check(bw_particles(d,nullptr,0));
                }
            }
            profile.color={1,1,1};
            profile.start_distance=22;
            check(bw_haze(d,&profile));
        }
        require(tested>=4 && sprite_tests==4,"missing oblique path controls");
        std::cout<<"oblique wall and smoke segments passed\n";
    }
    std::cout<<"height, clear distance, rejection, rewind, direct and reflected occlusion passed\n";
}
// Check fresh state after closing with both retained and replacement maps.
Pixel lifetime(uint64_t d,bool populate) {
    check(bw_clear(d));
    quad(d,false,true);
    BwView v{{{0,.1f,0},{0,0,-3},{0,1,0},.87f,.025f,45.f},
             {0,0,-1},{},{.16f,.37f,.53f},1,0,.28f,12,0,{},{}};
    BwInstance wall{77,1,{{},{0,0,0,1},{},1},{1,1,1},1,0};
    check(bw_draw(d,&v,&wall,1));
    Pixel baseline=centre(image());
    if(populate) {
        BwHaze fog{{.8f,0.f,.05f},0.f,0.f,0.f,.2f,1};
        check(bw_haze(d,&fog));
        auto pixels=chart();
        for(int i=0;i<2;++i) {
            check(bw_sky_image(d,mw,mh,pixels.data(),pixels.size()));
            for(auto& c:pixels) std::swap(c.x,c.y);
            check(bw_sky_next(d,mw,mh,pixels.data(),pixels.size()));
            BwSkyView state{.4f,.5f,.25f,.75f};
            check(bw_sky_view(d,&state));
            if(i==0) check(bw_seal_assets(d));
        }
        check(bw_draw(d,&v,&wall,1));
        require(baseline!=centre(image()),"lifetime haze had no effect");
    }
    return baseline;
}
}
int main(int argc,char** argv) {
    bool cpu=argc==2 && std::string_view(argv[1])=="--software";
    for(auto extra:{0u,32u,64u}) {
        auto d=bw_open(1,width,height,(cpu?16u:4u)|extra);
        try {
            check(!d);
            atmosphere(d,extra==0);
            check(bw_clear(d));
            test(d);
            auto baseline=lifetime(d,true);
            check(bw_close(d));
            d=bw_open(1,width,height,(cpu?16u:4u)|extra);
            check(!d);
            require(lifetime(d,false)==baseline,"weather retained across close");
            check(bw_close(d));
        } catch(const std::exception& error) {
            std::cerr<<error.what()<<" extra="<<extra<<"\n";
            if(d) bw_close(d);
            return 1;
        }
    }
    return 0;
}
