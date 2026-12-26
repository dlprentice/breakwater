#include "platform.hpp"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>
#include <cstdlib>

namespace bw {
namespace {
std::string description_of_gl() {
    auto get=[](GLenum key) {
        auto ptr=glGetString(key);
        return ptr?std::string(reinterpret_cast<const char*>(ptr)):"unknown";
    };
    return get(GL_VENDOR)+" / "+get(GL_RENDERER)+" / "+get(GL_VERSION);
}

void sdl(bool ok, const char* operation) {
    if(!ok) throw std::runtime_error(std::string("SDL ")+operation+": "+SDL_GetError());
}
}

void Platform::detach() {
    if(display==EGL_NO_DISPLAY) return;
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    if(context!=EGL_NO_CONTEXT) eglDestroyContext(display,context);
    if(surface!=EGL_NO_SURFACE) eglDestroySurface(display,surface);
    eglTerminate(display);
    context=EGL_NO_CONTEXT;
    surface=EGL_NO_SURFACE;
    display=EGL_NO_DISPLAY;
}

Platform::~Platform() {
    for(auto fence:submitted) if(fence) glDeleteSync(fence);
    if(audio) SDL_CloseAudioDevice(audio);
    if(pad) SDL_GameControllerClose(pad);
    if(gl) SDL_GL_DeleteContext(gl);
    if(window) SDL_DestroyWindow(window);
    if(systems) SDL_QuitSubSystem(systems);
    detach();
}

bool Platform::offscreen(EGLDisplay candidate,bool nvidia) {
    if(candidate==EGL_NO_DISPLAY || !eglInitialize(candidate,nullptr,nullptr)) return false;
    display=candidate;
    const char* vendor=eglQueryString(display,EGL_VENDOR);
    if(nvidia && (!vendor || std::string_view(vendor).find("NVIDIA")==std::string_view::npos)) {
        detach();
        return false;
    }
    const EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,
                          EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
    const EGLint pb[]={EGL_WIDTH,1,EGL_HEIGHT,1,EGL_NONE};
    const EGLint ctx[]={EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,5,
                        EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    EGLint count=0;
    EGLConfig cfg{};
    if(eglBindAPI(EGL_OPENGL_API) && eglChooseConfig(display,attrs,&cfg,1,&count) && count==1) {
        surface=eglCreatePbufferSurface(display,cfg,pb);
        context=eglCreateContext(display,cfg,EGL_NO_CONTEXT,ctx);
        if(context!=EGL_NO_CONTEXT && surface!=EGL_NO_SURFACE && eglMakeCurrent(display,surface,surface,context)) {
            description=description_of_gl();
            auto name=reinterpret_cast<const char*>(glGetString(GL_VENDOR));
            if(!nvidia || (name && std::strcmp(name,"NVIDIA Corporation")==0)) return true;
        }
    }
    detach();
    return false;
}

void Platform::controller() {
    if(pad && !SDL_GameControllerGetAttached(pad)) {
        SDL_GameControllerClose(pad);
        pad=nullptr;
    }
    if(!pad) {
        int count=SDL_NumJoysticks();
        for(int i=0;i<count && !pad;++i) if(SDL_IsGameController(i)) pad=SDL_GameControllerOpen(i);
    }
    active_pad=pad?SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)):-1;
}

void Platform::start(int w,int h,uint32_t flags) {
    width=w;
    height=h;
    const bool software=(flags&16)!=0;
    const bool nvidia=!software;
    if(software) {
        auto env=std::getenv("LIBGL_ALWAYS_SOFTWARE");
        require(env && std::strcmp(env,"1")==0,"software test needs LIBGL_ALWAYS_SOFTWARE=1");
        if(flags&2) {
            auto driver=std::getenv("SDL_AUDIODRIVER");
            require(driver && std::strcmp(driver,"dummy")==0,"software audio test needs SDL_AUDIODRIVER=dummy");
        }
    }
    if(flags&1) systems|=SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER;
    if(flags&2) systems|=SDL_INIT_AUDIO;
    if(systems) sdl(SDL_InitSubSystem(systems)==0,"initializing subsystems");
    if(flags&1) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,5);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
        window=SDL_CreateWindow("Breakwater",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,w,h,
                                SDL_WINDOW_OPENGL|SDL_WINDOW_ALLOW_HIGHDPI);
        sdl(window!=nullptr,"creating window");
        gl=SDL_GL_CreateContext(window);
        sdl(gl!=nullptr,"creating OpenGL 4.5 context");
        SDL_GL_SetSwapInterval(1);
        if(flags&8) sdl(SDL_SetRelativeMouseMode(SDL_TRUE)==0,"enabling RELATIVE_MOUSE (omit for simulated offscreen input)");
        description=description_of_gl();
        auto name=reinterpret_cast<const char*>(glGetString(GL_VENDOR));
        require(!nvidia || (name && std::strcmp(name,"NVIDIA Corporation")==0),"expected an NVIDIA window");
        controller();
    } else {
        auto query=reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(eglGetProcAddress("eglQueryDevicesEXT"));
        auto platform=reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
        EGLDeviceEXT devices[16];
        EGLint count=0;
        if(!software && query && platform && query(16,devices,&count)) {
            for(int i=0;i<count && context==EGL_NO_CONTEXT;++i) {
                offscreen(platform(EGL_PLATFORM_DEVICE_EXT,devices[i],nullptr),nvidia);
            }
        }
        if(context==EGL_NO_CONTEXT && platform && !nvidia)
            offscreen(platform(EGL_PLATFORM_SURFACELESS_MESA,nullptr,nullptr),false);
        if(context==EGL_NO_CONTEXT) throw std::runtime_error(
            std::string(nvidia?"NVIDIA EGL required":"OpenGL 4.5 EGL unavailable")+" (last: "+description+")");
    }
    require(epoxy_is_desktop_gl() && epoxy_gl_version()>=45,"requires desktop OpenGL 4.5");
    require(!software || description.find("llvmpipe")!=std::string::npos,"expected llvmpipe for software check");
    if(flags&2) {
        if(software) {
            auto driver=SDL_GetCurrentAudioDriver();
            require(driver && std::strcmp(driver,"dummy")==0,"unexpected audio device for software test");
        }
        SDL_AudioSpec requested{}, actual{};
        requested.freq=48000;
        requested.channels=2;
        requested.format=AUDIO_F32SYS;
        requested.samples=512;
        audio=SDL_OpenAudioDevice(nullptr,0,&requested,&actual,0);
        sdl(audio!=0,"opening stereo 48 kHz device");
        SDL_PauseAudioDevice(audio,0);
    }
}

BwStatus Platform::status() const {
    using namespace std::chrono;
    const auto now=duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
    uint32_t frames=audio?SDL_GetQueuedAudioSize(audio)/(2*sizeof(float)):0u;
    return {uint64_t(now),window?SDL_GL_GetSwapInterval():0,frames};
}

void Platform::begin_frame() {
    require(!tracking_failed,"GPU frame tracking failed, close and reopen the device");
    auto& fence=submitted[next_slot];
    if(!fence) return;
    const auto state=glClientWaitSync(fence,GL_SYNC_FLUSH_COMMANDS_BIT,5000000000ull);
    require(state!=GL_TIMEOUT_EXPIRED,"GPU frame did not complete within five seconds");
    require(state==GL_ALREADY_SIGNALED || state==GL_CONDITION_SATISFIED,"GPU frame wait failed");
    glDeleteSync(fence);
    fence=nullptr;
}

void Platform::track_frame() noexcept {
    auto& fence=submitted[next_slot];
    fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
    if(!fence) { tracking_failed=true; return; }
    next_slot^=1;
}

void Platform::cancel_frame() noexcept {
    // Keep partial work bounded on exceptional exits. Never present a failed frame.
    if(!tracking_failed) track_frame();
    glFlush();
}

void Platform::present(GLuint source) {
    if(window) {
        int w=0,h=0;
        SDL_GL_GetDrawableSize(window,&w,&h);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,source);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
        glBlitFramebuffer(0,0,width,height,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_LINEAR);
        require(glGetError()==GL_NO_ERROR,"window blit failed");
    }
    track_frame();
    require(!tracking_failed,"could not track GPU frame, close and reopen the device");
    if(window) SDL_GL_SwapWindow(window);
    else glFlush();
}

void Platform::queue(std::span<const float> samples) {
    require(audio,"open with AUDIO to queue device output");
    require(samples.size()<=96000 && samples.size()%2==0,"invalid audio block");
    require(SDL_GetQueuedAudioSize(audio)+samples.size_bytes()<=2*48000*2*sizeof(float),
            "more than two seconds of audio queued");
    for(float x:samples) require(std::isfinite(x),"non-finite audio");
    if(!samples.empty()) sdl(SDL_QueueAudio(audio,samples.data(),uint32_t(samples.size_bytes()))==0,"queueing stereo samples");
}

void Platform::reset() {
    if(audio) SDL_ClearQueuedAudio(audio);
    held={};
    if(window) {
        BwInput discarded{};
        poll(discarded);
        held={};
    }
}

void Platform::poll(BwInput& out,uint32_t wait_ms) {
    require(wait_ms<=1000,"input wait exceeds one second");
    require(window || !wait_ms,"input wait requires a window");
    out={};
    if(window) {
        SDL_Event e;
        auto update=[](auto& state,auto& down,auto& up,auto bit,bool pressed) {
            if(pressed) { down|=bit&~state; state|=bit; }
            else { up|=bit&state; state&=~bit; }
        };
        bool first=wait_ms && !quit && SDL_WaitEventTimeout(&e,int(wait_ms))==1;
        while(first || SDL_PollEvent(&e)) {
            first=false;
            if(e.type==SDL_QUIT) quit=true;
            if(e.type==SDL_WINDOWEVENT) {
                if(e.window.event==SDL_WINDOWEVENT_CLOSE) quit=true;
                if(e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED) focused=true;
                if(e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                    for(int i=0;i<8;++i) out.released.keys[i]|=held.keys[i];
                    out.released.mouse|=held.mouse;
                    out.released.pad|=held.pad;
                    out.pressed={};
                    held={};
                    out.wheel=out.dx=out.dy=0;
                    out.focus_lost=1;
                    focused=false;
                }
            }
            if(e.type==SDL_CONTROLLERDEVICEADDED || e.type==SDL_CONTROLLERDEVICEREMOVED) {
                const auto previous=active_pad;
                controller();
                if(previous!=active_pad) {
                    out.released.pad|=held.pad;
                    out.pressed.pad=0;
                    held.pad=0;
                }
            }
            if(!focused) continue;
            if((e.type==SDL_KEYDOWN || e.type==SDL_KEYUP) && !e.key.repeat) {
                unsigned k=e.key.keysym.scancode;
                if(k<512) update(held.keys[k/64],out.pressed.keys[k/64],out.released.keys[k/64],
                                 uint64_t(1)<<(k%64),e.type==SDL_KEYDOWN);
            }
            if((e.type==SDL_MOUSEBUTTONUP || e.type==SDL_MOUSEBUTTONDOWN) && e.button.button && e.button.button<=32)
                update(held.mouse,out.pressed.mouse,out.released.mouse,1u<<(e.button.button-1),e.type==SDL_MOUSEBUTTONDOWN);
            if(e.type==SDL_MOUSEMOTION) { out.dx+=e.motion.xrel; out.dy+=e.motion.yrel; }
            if(e.type==SDL_MOUSEWHEEL) out.wheel+=e.wheel.preciseY*(e.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?-1:1);
            if((e.type==SDL_CONTROLLERBUTTONUP || e.type==SDL_CONTROLLERBUTTONDOWN) && pad &&
                active_pad==e.cbutton.which && e.cbutton.button<32)
                update(held.pad,out.pressed.pad,out.released.pad,1u<<e.cbutton.button,e.type==SDL_CONTROLLERBUTTONDOWN);
        }
        int mx=0,my=0;
        SDL_GetMouseState(&mx,&my);
        out.x=mx;
        out.y=my;
        if(pad && focused) for(int i=0;i<6;++i)
            out.axes[i]=std::max(-1.f,SDL_GameControllerGetAxis(pad,SDL_GameControllerAxis(i))/32767.f);
    }
    out.held=held;
    out.quit=quit;
    out.focused=focused;
}
}
