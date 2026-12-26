#include "platform.hpp"
#include <iostream>
#include <array>
#include <vector>

// Exercise the actual bridge in a dummy-audio SDL window. Never use speakers.
static void replay_input() {
    using bw::require;
    const auto id=bw_open(1,320,180,19);
    require(id!=0,"rewind window failed");
    try {
        require(std::string(SDL_GetCurrentAudioDriver())=="dummy","expected silent driver");
        BwInput state{};
        BwStatus status{};
        require(!bw_poll(id,&state),"initial poll");
        const uint64_t bit=1ull<<SDL_SCANCODE_W;
        SDL_Event press{};
        press.type=SDL_KEYDOWN;
        press.key.keysym.scancode=SDL_SCANCODE_W;
        require(SDL_PushEvent(&press)==1 && !bw_poll(id,&state) && (state.held.keys[0]&bit),"no key");
        SDL_Event motion{};
        motion.type=SDL_MOUSEMOTION;
        motion.motion.xrel=13;
        require(SDL_PushEvent(&motion)==1,"no motion");
        const std::vector<float> block(96000);
        require(!bw_queue(id,block.data(),block.size()) && !bw_status(id,&status) && status.queued_frames>0,
                "nothing queued");
        require(bw_rewind(id)!=0 && !bw_status(id,&status) && status.queued_frames>0,
                "unsealed rewind changed queue");
        require(!bw_seal_assets(id) && !bw_rewind(id) && !bw_status(id,&status) && !status.queued_frames,
                "queued frames survived rewind");
        require(!bw_poll(id,&state) && !state.dx &&
                !((state.held.keys[0]|state.pressed.keys[0]|state.released.keys[0])&bit),
                "motion or key survived rewind");
        require(SDL_PushEvent(&press)==1 && !bw_poll(id,&state) && (state.pressed.keys[0]&bit),"key recovery");
        require(!bw_close(id),"close rewind window");
    } catch(...) {
        bw_close(id);
        throw;
    }
    std::cout<<"rewind input + queued audio passed\n";
}

int main() {
    try {
        replay_input();
        for(int i=0;i<2;++i) {
            bw::Platform p;
            p.start(320,180,16);
            std::cout<<p.description<<"\n";
        }
        bw::Platform p;
        p.start(320,180,19);
        bw::require(std::string(SDL_GetCurrentAudioDriver())=="dummy","expected silent driver");
        std::cout<<p.description<<"\n";
        BwInput a;
        p.poll(a);
        SDL_Event event{};
        event.type=SDL_KEYDOWN;
        event.key.keysym.scancode=SDL_SCANCODE_W;
        SDL_PushEvent(&event);
        event.type=SDL_KEYUP;
        SDL_PushEvent(&event);
        p.poll(a);
        const uint64_t bit=1ull<<SDL_SCANCODE_W;
        bw::require((a.pressed.keys[0]&bit) && (a.released.keys[0]&bit) && !(a.held.keys[0]&bit),"poll edges");
        event.type=SDL_KEYDOWN;
        SDL_PushEvent(&event);
        event={};
        event.type=SDL_WINDOWEVENT;
        event.window.event=SDL_WINDOWEVENT_FOCUS_LOST;
        SDL_PushEvent(&event);
        event.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;
        SDL_PushEvent(&event);
        p.poll(a);
        bw::require(a.focus_lost && a.focused && !(a.held.keys[0]&bit) && !(a.pressed.keys[0]&bit),"poll focus");
        event={};
        event.type=SDL_MOUSEMOTION;
        event.motion.xrel=-4;
        event.motion.yrel=7;
        SDL_PushEvent(&event);
        event={};
        event.type=SDL_MOUSEBUTTONDOWN;
        event.button.button=SDL_BUTTON_RIGHT;
        SDL_PushEvent(&event);
        p.poll(a);
        bw::require(a.dx==-4 && a.dy==7 && a.pressed.mouse==4 && a.held.mouse==4,"mouse conventions");
        auto connect=[] {
            int pad=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,6,15,0);
            bw::require(pad>=0 && SDL_IsGameController(pad),"virtual controller unavailable");
            return pad;
        };
        const auto pad=connect();
        p.poll(a);
        event={};
        event.type=SDL_CONTROLLERBUTTONDOWN;
        event.cbutton.which=SDL_JoystickGetDeviceInstanceID(pad);
        event.cbutton.button=SDL_CONTROLLER_BUTTON_A;
        SDL_PushEvent(&event);
        p.poll(a);
        bw::require(a.pressed.pad==1 && a.held.pad==1,"first gamepad press");
        const auto second=connect();
        p.poll(a);
        bw::require(a.held.pad==1 && !a.released.pad,"second gamepad interrupted first");
        bw::require(SDL_JoystickDetachVirtual(second)==0,"remove second gamepad");
        p.poll(a);
        bw::require(a.held.pad==1 && !a.released.pad,"disconnect interrupted first");
        bw::require(SDL_JoystickDetachVirtual(pad)==0,"remove first gamepad");
        p.poll(a);
        bw::require(a.released.pad==1 && !a.held.pad,"unplugged gamepad still held");
        // First event that wakes the wait must survive and be consumed exactly once.
        p.poll(a);
        event={};
        event.type=SDL_KEYDOWN;
        event.key.keysym.scancode=SDL_SCANCODE_W;
        SDL_PushEvent(&event);
        p.poll(a,500);
        bw::require(a.pressed.keys[0]&bit,"wait swallowed its first event");
        p.poll(a);
        bw::require(!(a.pressed.keys[0]&bit),"duplicated press");
        event={};
        event.type=SDL_MOUSEMOTION;
        event.motion.xrel=11;
        SDL_PushEvent(&event);
        event.motion.xrel=-4;
        SDL_PushEvent(&event);
        p.poll(a,150);
        bw::require(a.dx==7,"first or second relative event lost or duplicated");
        // System events can arrive while waiting. Require one genuinely quiet wait.
        bool quiet=false;
        for(int attempt=0;attempt<8 && !quiet;++attempt) {
            uint64_t begin=p.status().now_ns;
            p.poll(a,20);
            quiet=p.status().now_ns-begin>=10000000;
        }
        bw::require(quiet,"all input waits returned immediately");
        bool refused=false;
        try { p.poll(a,1001); } catch(const std::runtime_error&) { refused=true; }
        bw::require(refused,"unbounded event wait");
        const auto status=p.status();
        std::array<float,3200> samples{};
        p.queue(samples);
        p.reset();
        bw::require(p.status().now_ns>=status.now_ns && !p.status().queued_frames,"clock or queue reset");
        std::cout<<"input + audio passed\n";
    }catch(const std::exception& ex){
        std::cerr<<ex.what()<<"\n";
        return 1;
    }
}
