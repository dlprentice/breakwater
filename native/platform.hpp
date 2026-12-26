#pragma once
#include "geometry.hpp"
#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <SDL.h>
#include <string>

namespace bw {
struct Platform {
    Platform() = default;
    Platform(const Platform&) = delete;
    ~Platform();
    void start(int w,int h,uint32_t flags);
    void poll(BwInput&,uint32_t wait_ms=0);
    BwStatus status() const;
    void reset();
    void begin_frame();
    void cancel_frame() noexcept;
    void present(GLuint source);
    void queue(std::span<const float> samples);
    std::string description;
private:
    bool offscreen(EGLDisplay candidate,bool nvidia);
    void detach();
    void controller();
    EGLDisplay display=EGL_NO_DISPLAY;
    EGLContext context=EGL_NO_CONTEXT;
    EGLSurface surface=EGL_NO_SURFACE;
    SDL_Window* window=nullptr;
    SDL_GLContext gl=nullptr;
    uint32_t systems=0;
    SDL_GameController* pad=nullptr;
    SDL_JoystickID active_pad=-1;
    SDL_AudioDeviceID audio=0;
    BwButtons held{};
    bool focused=true, quit=false;
    // Bound work in flight even when EGL or an SDL backend ignores swap pacing.
    GLsync submitted[2]{};
    unsigned next_slot=0;
    bool tracking_failed=false;
    void track_frame() noexcept;
    int width=0, height=0;
};
}
