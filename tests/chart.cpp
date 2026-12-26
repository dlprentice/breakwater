// Read the actual PNGs through the same system library required for the device.
#include <png.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
constexpr int chart[4][3]={{231,173,121},{59,217,196},{219,85,95},{104,123,231}};
constexpr double tint[3]={.048,.154,.19};

int colour(int code, double factor) {
    const double c=code/255., linear=std::pow((c+.055)/1.055,2.4)*factor;
    const double enc=linear<=.0031308 ? 12.92*linear : 1.055*std::pow(linear,1./2.4)-.055;
    return int(std::round(255.*enc));
}

void check(const char* path, bool original, bool turn) {
    png_image image{};
    image.version=PNG_IMAGE_VERSION;
    if(!png_image_begin_read_from_file(&image,path)) throw std::runtime_error("missing image");
    if(image.width!=800 || image.height!=200) {
        png_image_free(&image);
        throw std::runtime_error("unexpected output size");
    }
    image.format=PNG_FORMAT_RGB;
    std::vector<png_byte> rgb(PNG_IMAGE_SIZE(image));
    bool ok=png_image_finish_read(&image,nullptr,rgb.data(),0,nullptr)!=0;
    png_image_free(&image);
    if(!ok) throw std::runtime_error("cannot decode image");
    for(int patch=0;patch<4;patch++) {
        for(int quadrant=0;quadrant<4;quadrant++) {
            const int dx=(quadrant%2)*80-40, dy=(quadrant/2)*80-40;
            const int x=turn && patch==0 ? 90+dy : 100+200*patch+dx;
            const int y=turn && patch==0 ? 82-dx : 100+dy;
            for(int i=0;i<3;++i) {
                const double factor=(patch==1 || patch==2?tint[i]:1.)*
                    (!original && (patch==0 || patch==2)?tint[i]:1.);
                const int actual=rgb[(y*800+x)*3+i], expected=colour(chart[quadrant][i],factor);
                if(std::abs(actual-expected)>2) {
                    std::cerr<<path<<" x="<<x<<" y="<<y<<" channel="<<i<<" wanted "<<expected
                             <<" got "<<actual<<'\n';
                    throw std::runtime_error("check texture, UV orientation, tint and pivot");
                }
            }
        }
    }
    std::cout<<path<<" matched all 16 regions\n";
}
}

int main() {
    try {
        check("original.png",true,false);
        check("control.png",false,false);
        check("turn.png",false,true);
        std::cout<<"PASS rendered texture, UV, tint and local pivot\n";
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
