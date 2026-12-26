// Isolate the display filter. Feed RGBA8 frames from the lower left, read back the same order.
#include "renderer.hpp"
#include "shaders.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>

namespace {
constexpr int size=160;
using Pixels=std::array<unsigned char,size*size*4>;

void run(bool stream) {
    bw::Resources storage;
    bw::Program program;
    program.build(shader::screen_vert,shader::edge_frag);
    program.use();
    glDisable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_DITHER);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glViewport(0,0,size,size);
    glBindVertexArray(storage.vao());
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,storage.texture());
    glTexStorage2D(GL_TEXTURE_2D,1,GL_SRGB8_ALPHA8,size,size);
    glBindFramebuffer(GL_FRAMEBUFFER,storage.framebuffer());
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,storage.textures.front(),0);
    bw::require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"test target incomplete");
    glBindTexture(GL_TEXTURE_2D,storage.texture());
    glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,size,size);
    for(auto key:{GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D,key,GL_NEAREST);
    for(auto key:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D,key,GL_CLAMP_TO_EDGE);
    Pixels frame{};
    auto draw=[&] {
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,size,size,GL_RGBA,GL_UNSIGNED_BYTE,frame.data());
        glDrawArrays(GL_TRIANGLES,0,3);
        glReadPixels(0,0,size,size,GL_RGBA,GL_UNSIGNED_BYTE,frame.data());
        bw::require(glGetError()==GL_NO_ERROR,"test draw failed");
    };
    if(!stream) {
        // Brighten a straight edge on both sides, including at the last row.
        for(int y0:{80,159}) {
            for(int y=0;y<size;++y) for(int x=0;x<size;++x) {
                int i=4*(size*y+x);
                frame[i]=frame[i+1]=frame[i+2]=25+100*(x>=80)+20*(y>=y0);
                frame[i+3]=255;
            }
            const auto input=frame;
            draw();
            for(size_t i=0;i<frame.size();++i)
                bw::require(std::abs(int(frame[i])-input[i])<=1,"filter bent a stationary edge");
        }
        // A saturated junction crosses narrow pickets. Brightening only
        // the background by one step must not abruptly switch spans.
        int worst=0,changed=0;
        for(int phase=0;phase<16;++phase) {
            Pixels first{};
            for(int step:{0,1}) {
                for(int y=0;y<size;++y) for(int x=0;x<size;++x) {
                    int i=4*(size*y+x);
                    float u=x+.5f-phase*.125f;
                    auto rgb=[&](int r,int g,int b) {
                        frame[i]=r; frame[i+1]=g; frame[i+2]=b; frame[i+3]=255;
                    };
                    rgb(25+step,37+step,36+step);
                    if(u-11.f*std::floor(u/11.f)<1.8f && y<32) rgb(224,185,128);
                    if(std::abs(y+.5f-15.f-(u-80.f)*.071f)<.5f) rgb(26,152,233);
                    if(std::abs(u-100.f)<3.f && y>=116) rgb(225,41,51);
                    if(u>76 && std::abs(y+.5f-135.f)<1.9f) rgb(21,203,190);
                }
                const auto input=frame;
                draw();
                if(!step) first=frame;
                for(size_t i=0;i<frame.size();++i) {
                    changed+=input[i]!=frame[i];
                    worst=std::max(worst,std::abs(int(frame[i])-first[i]));
                }
            }
        }
        std::cout<<"filter one-code peak "<<worst<<", changed channels "<<changed<<"\n";
        bw::require(changed>0 && worst<=5,"unstable or inactive edge filter");
        return;
    }
    size_t count=0;
    while(auto n=std::fread(frame.data(),1,frame.size(),stdin)) {
        bw::require(n==frame.size(),"partial input frame");
        draw();
        bw::require(std::fwrite(frame.data(),1,frame.size(),stdout)==frame.size(),"write failed");
        ++count;
    }
    bw::require(count && !std::ferror(stdin) && !std::fflush(stdout),"missing or incomplete stream");
}
}

int main(int argc,char** argv) {
    bool software=false,stream=false;
    for(int i=1;i<argc;++i) {
        if(!std::strcmp(argv[i],"--software")) software=true;
        else if(!std::strcmp(argv[i],"--stream")) stream=true;
        else return 2;
    }
    auto d=bw_open(1,size,size,software?16:4);
    if(!d) return 1;
    int status=0;
    try {
        uint8_t desc[512]{};
        auto n=bw_info(d,desc,sizeof(desc));
        std::cerr<<std::string((char*)desc,n)<<"\n";
        run(stream);
    } catch(const std::exception& ex) {
        std::cerr<<ex.what()<<"\n";
        status=1;
    }
    if(bw_close(d)) status=1;
    return status;
}
